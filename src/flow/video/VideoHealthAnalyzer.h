#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace cosmo::video_health {

// Borrowed host-side 8-bit Y plane. A cropped view may retain the original stride.
struct LumaFrame {
    const uint8_t* data{};
    size_t bytes{};
    int width{};
    int height{};
    size_t stride{};
    bool limited_range{};  // Expand studio swing [16, 235] before applying thresholds.
};

struct Exclusion {
    int x{};
    int y{};
    int width{};
    int height{};
};

enum class Finding {
    kUnknown,
    kNoFinding,
    kBlack,
    kWhite,
    kSuspectedFreeze,
    kUnderexposed,
    kOverexposed,
    kObstruction,
    kBlur
};

struct Metrics {
    double mean{};
    double dark_fraction{};
    double bright_fraction{};
    double flat_fraction{};
    double laplacian_variance{};
    double normalized_gradient{};
    int calibration_samples{};
    // Only populated with enough textured blocks in a calibrated or explicit reference.
    std::optional<double> lost_texture_fraction;
    std::optional<double> detail_ratio;
    std::optional<double> high_frequency_ratio;
    // Fraction changed from the anchor of the current still period, excluding masked pixels.
    std::optional<double> changed_fraction;
};

struct Observation {
    Finding candidate{Finding::kUnknown};
    Finding confirmed{Finding::kUnknown};
    Metrics metrics;
};

struct Timing {
    int64_t confirm_ms{3000};
    int64_t freeze_ms{4000};
    int64_t max_gap_ms{5000};
};

// One instance per channel/stream/ROI, called serially on sampled images.
// Times are monotonic milliseconds. Recreate for new masks or a different camera.
// Picture evidence only. Transport and decode progress must be checked independently.
class VideoHealthAnalyzer {
public:
    explicit VideoHealthAnalyzer(std::vector<Exclusion> exclusions = {}, Timing timing = {},
                                 bool auto_calibrate = false);

    // Set a known-good image. Dark, saturated and texture-poor references are rejected.
    [[nodiscard]] bool SetReference(const LumaFrame& frame);
    [[nodiscard]] Observation Analyze(const LumaFrame& frame, int64_t time_ms);
    void Reset();
    // A packet discontinuity invalidates timing, but not a fixed camera's baseline.
    void ResetHistory();

private:
    static constexpr size_t kColumns = 8;
    static constexpr size_t kRows    = 4;
    struct Tile {
        double deviation{};
        double gradient{};
        double high_frequency{};
        size_t pixels{};
    };
    using Tiles = std::array<Tile, kColumns * kRows>;

    bool Prepare(const LumaFrame& frame);
    Metrics Measure(Tiles& tiles) const;
    void CompareReference(const Tiles& tiles, Metrics& metrics) const;
    static bool Usable(const Tiles& tiles);
    void Calibrate(const Tiles& tiles, Finding candidate);
    void UpdateFinding(Finding candidate, int64_t time_ms);

    std::vector<Exclusion> exclusions_;
    Timing timing_;
    bool auto_calibrate_{};
    std::vector<Tiles> calibration_;
    int width_{};
    int height_{};
    bool limited_range_{};
    size_t valid_pixels_{};
    std::vector<uint8_t> valid_;
    std::vector<uint8_t> current_;
    std::vector<uint16_t> smooth_;
    std::vector<uint8_t> anchor_;
    std::optional<Tiles> reference_;
    int64_t last_time_ms_{-1};
    int64_t pending_since_ms_{};
    int64_t still_since_ms_{};
    Finding pending_{Finding::kUnknown};
    Finding confirmed_{Finding::kUnknown};
    int hits_{};
    int still_samples_{};
};

}  // namespace cosmo::video_health
