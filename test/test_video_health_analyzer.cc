#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

#include "catch_amalgamated.hpp"
#include "flow/video/VideoHealthAnalyzer.h"

namespace {
using namespace cosmo::video_health;

constexpr int kWidth  = 128;
constexpr int kHeight = 64;

struct Picture {
    std::vector<uint8_t> bytes;
    int stride;

    explicit Picture(int fill = 100, int pad = 0)
        : bytes((kWidth + pad) * kHeight, static_cast<uint8_t>(fill)), stride(kWidth + pad) {}

    LumaFrame View(bool limited = false) const {
        return {bytes.data(), bytes.size(), kWidth, kHeight, static_cast<size_t>(stride), limited};
    }

    void Texture(int step, int contrast = 80) {
        for (int y = 0; y < kHeight; ++y) {
            for (int x = 0; x < kWidth; ++x) {
                bytes[y * stride + x] =
                    static_cast<uint8_t>(128 + ((x / step + y / step) % 2 ? contrast : -contrast));
            }
        }
    }
};

TEST_CASE("Picture faults require elapsed time and sufficient samples before confirmation",
          "[video-health]") {
    VideoHealthAnalyzer analyzer;
    Picture black(0), normal(100);
    CHECK(analyzer.Analyze(black.View(), 0).confirmed == Finding::kUnknown);
    CHECK(analyzer.Analyze(black.View(), 1000).confirmed == Finding::kUnknown);
    CHECK(analyzer.Analyze(black.View(), 2900).confirmed == Finding::kUnknown);
    CHECK(analyzer.Analyze(black.View(), 3000).confirmed == Finding::kBlack);
    CHECK(analyzer.Analyze(black.View(), 5000).confirmed == Finding::kBlack);
    CHECK(analyzer.Analyze(normal.View(), 6000).confirmed == Finding::kBlack);
    CHECK(analyzer.Analyze(normal.View(), 7000).confirmed == Finding::kNoFinding);
    CHECK(analyzer.Analyze(black.View(), 8000).confirmed == Finding::kNoFinding);
    CHECK(analyzer.Analyze(normal.View(), 9000).confirmed == Finding::kNoFinding);
}

TEST_CASE("Studio-range luma, padding and cropped stride do not corrupt statistics", "[video-health]") {
    VideoHealthAnalyzer analyzer;
    Picture picture(255, 31);
    for (int y = 0; y < kHeight; ++y) {
        std::fill_n(picture.bytes.begin() + y * picture.stride, kWidth, 16);
    }
    auto cropped = picture.View(true);
    cropped.bytes -= 31;
    const auto dark = analyzer.Analyze(cropped, 0);
    CHECK(dark.metrics.mean == 0);
    CHECK(dark.metrics.dark_fraction == 1);
    CHECK(dark.candidate == Finding::kBlack);
    CHECK(analyzer.Analyze(picture.View(), 1000).candidate == Finding::kUnderexposed);
    Picture white(235);
    CHECK(analyzer.Analyze(white.View(), 2000).candidate == Finding::kOverexposed);
    CHECK(analyzer.Analyze(white.View(true), 3000).candidate == Finding::kWhite);
    CHECK(analyzer.Analyze(white.View(true), 4000).metrics.mean == 255);
}

TEST_CASE("Missing, malformed and fully masked samples cannot clear an event", "[video-health]") {
    VideoHealthAnalyzer analyzer;
    Picture picture(0);
    auto bad = picture.View();
    bad.bytes -= 1;
    CHECK(analyzer.Analyze(bad, 0).candidate == Finding::kUnknown);
    bad        = picture.View();
    bad.stride = std::numeric_limits<size_t>::max();
    CHECK(analyzer.Analyze(bad, 1).candidate == Finding::kUnknown);
    bad.stride = 0;
    CHECK(analyzer.Analyze(bad, 2).candidate == Finding::kUnknown);
    CHECK(analyzer.Analyze({}, 3).candidate == Finding::kUnknown);
    VideoHealthAnalyzer masked({{0, 0, kWidth, kHeight}});
    CHECK(masked.Analyze(picture.View(), 0).candidate == Finding::kUnknown);
    CHECK(masked.Analyze(picture.View(), 1).candidate == Finding::kUnknown);
    VideoHealthAnalyzer outside({{kWidth, 0, 1, 4}});
    CHECK_FALSE(outside.SetReference(picture.View()));
    CHECK(outside.Analyze(picture.View(), 1).candidate == Finding::kUnknown);
}

TEST_CASE("Overlay exclusion affects both spatial and temporal evidence", "[video-health]") {
    Picture picture(0);
    VideoHealthAnalyzer masked({{0, 0, kWidth, 8}, {0, 2, kWidth, 2}});
    VideoHealthAnalyzer unmasked;
    for (int i = 0; i < 6; ++i) {
        std::fill_n(picture.bytes.begin(), kWidth * 8, i % 2 ? 200 : 20);
        auto a = masked.Analyze(picture.View(), i * 1000);
        auto b = unmasked.Analyze(picture.View(), i * 1000);
        CHECK(a.candidate == Finding::kBlack);
        CHECK(a.metrics.laplacian_variance == 0);
        CHECK(b.metrics.laplacian_variance > 0);
        if (i > 0) {
            REQUIRE(a.metrics.changed_fraction.has_value());
            CHECK(*a.metrics.changed_fraction == 0);
            REQUIRE(b.metrics.changed_fraction.has_value());
            CHECK(*b.metrics.changed_fraction > 0.1);
        }
    }
}

TEST_CASE("Sample gaps and timestamp resets break continuity even at low sampling rates", "[video-health]") {
    Picture picture;
    VideoHealthAnalyzer analyzer({}, Timing{3000, 4000, 12000});
    CHECK(analyzer.Analyze(picture.View(), 0).confirmed == Finding::kUnknown);
    CHECK(analyzer.Analyze(picture.View(), 10000).confirmed == Finding::kNoFinding);
    CHECK(analyzer.Analyze(picture.View(), 20000).confirmed == Finding::kSuspectedFreeze);
    CHECK(analyzer.Analyze(picture.View(), 33000).confirmed == Finding::kUnknown);
    CHECK(analyzer.Analyze(picture.View(), 33000).candidate == Finding::kUnknown);
    CHECK(analyzer.Analyze(picture.View(), 48000).confirmed == Finding::kUnknown);
    CHECK(analyzer.Analyze(picture.View(), 1000).candidate == Finding::kUnknown);
    CHECK(analyzer.Analyze(picture.View(), -1).candidate == Finding::kUnknown);
    CHECK(analyzer.Analyze(picture.View(), 0).confirmed == Finding::kUnknown);
}

TEST_CASE("Small cumulative motion should not be treated as a frozen scene", "[video-health]") {
    VideoHealthAnalyzer analyzer;
    for (int i = 0; i < 12; ++i) {
        Picture picture(100 + i);
        CHECK(analyzer.Analyze(picture.View(), i * 1000).candidate == Finding::kNoFinding);
    }
}

TEST_CASE("Texture-dependent findings require a usable per-stream reference", "[video-health]") {
    Picture reference, covered, smooth;
    reference.Texture(3);
    covered = reference;
    for (int y = 0; y < kHeight; ++y) {
        std::fill_n(covered.bytes.begin() + y * kWidth, kWidth / 2, 120);
    }
    VideoHealthAnalyzer a, b;
    REQUIRE(a.SetReference(reference.View()));
    CHECK_FALSE(b.SetReference(smooth.View()));
    const auto result = a.Analyze(covered.View(), 0);
    REQUIRE(result.metrics.lost_texture_fraction.has_value());
    CHECK(*result.metrics.lost_texture_fraction == 0.5);
    CHECK(result.candidate == Finding::kObstruction);
    const auto other = b.Analyze(covered.View(), 0);
    CHECK_FALSE(other.metrics.lost_texture_fraction.has_value());
    CHECK(other.candidate == Finding::kNoFinding);
    auto resized = covered.View();
    resized.width /= 2;
    CHECK_FALSE(a.Analyze(resized, 1000).metrics.lost_texture_fraction.has_value());
    REQUIRE(a.SetReference(reference.View()));
    a.Reset();
    CHECK_FALSE(a.Analyze(covered.View(), 2000).metrics.lost_texture_fraction.has_value());
}

TEST_CASE("Contrast changes retain detail and invalid references are not learned", "[video-health]") {
    VideoHealthAnalyzer analyzer;
    Picture picture;
    picture.Texture(3);
    REQUIRE(analyzer.SetReference(picture.View()));
    picture.Texture(3, 20);
    auto low = analyzer.Analyze(picture.View(), 0);
    REQUIRE(low.metrics.detail_ratio.has_value());
    CHECK(*low.metrics.detail_ratio > 0.90);
    CHECK(low.candidate == Finding::kNoFinding);
    Picture black(0);
    CHECK_FALSE(analyzer.SetReference(black.View()));
    CHECK_FALSE(analyzer.Analyze(picture.View(), 0).metrics.detail_ratio.has_value());
}

TEST_CASE("Strong loss of high frequencies can be reproduced without a video decoder", "[video-health]") {
    VideoHealthAnalyzer analyzer;
    Picture picture;
    picture.Texture(3);
    REQUIRE(analyzer.SetReference(picture.View()));
    // Low-frequency triangular ramp preserves variance while removing the fine checkerboard.
    for (int y = 0; y < kHeight; ++y) {
        for (int x = 0; x < kWidth; ++x) {
            picture.bytes[y * kWidth + x] = static_cast<uint8_t>(40 + 10 * std::min(x % 32, 32 - x % 32));
        }
    }
    auto low = analyzer.Analyze(picture.View(), 0);
    REQUIRE(low.metrics.detail_ratio.has_value());
    CHECK(*low.metrics.detail_ratio < 0.5);
    CHECK(low.candidate == Finding::kBlur);
}

TEST_CASE("Automatic texture reference needs three usable samples and survives gaps", "[video-health]") {
    VideoHealthAnalyzer analyzer({}, Timing{3000, 5500, 5000}, true);
    Picture sharp, flat(110), black(0);
    sharp.Texture(3);
    CHECK(analyzer.Analyze(flat.View(), 0).metrics.calibration_samples == 0);
    CHECK(analyzer.Analyze(sharp.View(), 2000).metrics.calibration_samples == 1);
    CHECK(analyzer.Analyze(black.View(), 4000).metrics.calibration_samples == 0);
    CHECK(analyzer.Analyze(sharp.View(), 6000).metrics.calibration_samples == 1);
    CHECK(analyzer.Analyze(sharp.View(), 8000).metrics.calibration_samples == 2);
    REQUIRE(analyzer.Analyze(sharp.View(), 10000).metrics.detail_ratio.has_value());
    Picture covered = sharp;
    std::fill_n(covered.bytes.begin(), kWidth * kHeight / 2, 110);
    CHECK(analyzer.Analyze(covered.View(), 18000).candidate == Finding::kObstruction);
    CHECK(analyzer.Analyze(covered.View(), 20000).confirmed == Finding::kUnknown);
    CHECK(analyzer.Analyze(covered.View(), 22000).confirmed == Finding::kObstruction);
    CHECK(analyzer.Analyze(sharp.View(), 24000).confirmed == Finding::kObstruction);
    CHECK(analyzer.Analyze(sharp.View(), 26000).confirmed == Finding::kNoFinding);
    Picture blurred;
    for (int i = 0; i < kWidth * kHeight; ++i)
        blurred.bytes[i] = static_cast<uint8_t>(40 + 10 * std::min(i % 32, 32 - i % 32));
    CHECK(analyzer.Analyze(blurred.View(), 28000).candidate == Finding::kBlur);
    CHECK(analyzer.Analyze(blurred.View(), 30000).confirmed == Finding::kNoFinding);
    CHECK(analyzer.Analyze(blurred.View(), 32000).confirmed == Finding::kBlur);
    analyzer.Reset();
    CHECK_FALSE(analyzer.Analyze(covered.View(), 34000).metrics.detail_ratio.has_value());
}

TEST_CASE("A six second fault can fall entirely between ten second samples", "[video-health]") {
    VideoHealthAnalyzer analyzer({}, Timing{3000, 4000, 12000});
    Picture normal, other(110), black(0);
    CHECK(analyzer.Analyze(normal.View(), 0).confirmed == Finding::kUnknown);
    // There are no observations during a hypothetical outage between 2 and 8 seconds.
    CHECK(analyzer.Analyze(other.View(), 10000).confirmed == Finding::kNoFinding);
    CHECK(analyzer.Analyze(black.View(), 20000).confirmed == Finding::kNoFinding);
    CHECK(analyzer.Analyze(black.View(), 30000).confirmed == Finding::kNoFinding);
    CHECK(analyzer.Analyze(black.View(), 40000).confirmed == Finding::kBlack);
    CHECK(analyzer.Analyze(normal.View(), 50000).confirmed == Finding::kBlack);
    CHECK(analyzer.Analyze(other.View(), 60000).confirmed == Finding::kNoFinding);
}
}  // namespace

TEST_CASE("A small unmasked clock is motion even on a stationary camera", "[video-health]") {
    using namespace cosmo::video_health;
    VideoHealthAnalyzer analyzer;
    std::vector<uint8_t> frame(320 * 180, 100);
    for (int i = 0; i < 6; ++i) {
        std::fill_n(frame.begin() + i * 6, 6, 180);
        const auto obs = analyzer.Analyze({frame.data(), frame.size(), 320, 180, 320}, i * 2000);
        CHECK(obs.candidate == Finding::kNoFinding);
    }
}

TEST_CASE("Freeze detection tolerates codec noise but rejects localized movement", "[video-health]") {
    using namespace cosmo::video_health;
    VideoHealthAnalyzer analyzer;
    Picture original;
    original.Texture(8, 50);
    CHECK(analyzer.Analyze(original.View(), 0).confirmed == Finding::kUnknown);
    for (int i = 1; i <= 2; ++i) {
        auto copy = original;
        for (size_t j = 0; j < copy.bytes.size(); ++j)
            copy.bytes[j] += (j % 10 == 0 ? 3 : 1) * (i == 1 ? 1 : -1);
        const auto result = analyzer.Analyze(copy.View(), 2000 * i);
        REQUIRE(result.metrics.changed_fraction);
        CHECK(*result.metrics.changed_fraction > 0.09);
        if (i == 2)
            CHECK(result.confirmed == Finding::kSuspectedFreeze);
    }
    for (int i = 3; i <= 5; ++i) {
        auto copy = original;
        std::fill_n(copy.bytes.begin() + i * 12, 12, 230);
        const auto result = analyzer.Analyze(copy.View(), 2000 * i);
        CHECK(result.candidate == Finding::kNoFinding);
        if (i > 3)
            CHECK(result.confirmed == Finding::kNoFinding);
    }
}
