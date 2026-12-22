#include <array>
#include <vector>

#include "catch_amalgamated.hpp"
#include "nn/device/axera/axera_fire_result.h"

namespace {
using namespace cosmo::nn::axera;

const std::array<fire_binding::ClassPolicy, 2> kPolicies{{{"fire", .55f, true}, {"smog", .62f, true}}};
constexpr detections_v1::Contract kV1{64, .1f, .35f, 2};
constexpr detections_v1::Contract kV2{300, .001f, .70f, 2};
constexpr auto kOriginalRawGeometry = FireResultGeometry::kWide1280x736;
using LegacyOutput                  = std::array<float, 65 * 6>;

void SetCandidate(std::vector<float>& raw, std::size_t index, const std::array<float, 6>& candidate) {
    const auto candidates = raw.size() / candidate.size();
    for (std::size_t column = 0; column < candidate.size(); ++column)
        raw[column * candidates + index] = candidate[column];
}

TEST_CASE("AX native fire keeps geometry and NMS bound to the trusted video version", "[axera][fire]") {
    CHECK(FireVideoGeometry(kFireVideoV1) == FireResultGeometry::kSquare736);
    CHECK(FireVideoGeometry(kFireVideoV2) == FireResultGeometry::kWide1280x736);
    CHECK_FALSE(FireVideoGeometry("unknown"));

    const LegacyOutput legacy{1, 0, 0, 1, kV1.confidence, kV1.iou, 368, 368, 736, 414, .9f, 0};
    const detections_v1::TensorView view{legacy.data(), sizeof(legacy), {1, 65, 6}, 3, true, true};
    const auto result = ConvertFireResult(kV1, view, 1920, 1080, kPolicies);
    REQUIRE(result.error == FireResultError::None);
    REQUIRE(result.objects.size() == 1);
    CHECK(result.objects[0].x1 == 0.f);
    CHECK(result.objects[0].x2 == 1920.f);
    CHECK(result.objects[0].y1 == 0.f);
    CHECK(result.objects[0].y2 == 1080.f);
    CHECK(ConvertFireResult(kV2, view, 1920, 1080, kPolicies).error == FireResultError::InvalidContract);
    CHECK(ConvertFireRawResult(kV2, view, 1920, 1080, kPolicies, kOriginalRawGeometry).error ==
          FireResultError::InvalidTensor);
}

TEST_CASE("AX raw fire thresholds active labels before class-wise NMS", "[axera][fire]") {
    std::vector<float> raw(6 * kFireRawCandidates);
    SetCandidate(raw, 0, {640, 368, 40, 80, .90f, .82f});
    SetCandidate(raw, 1, {641, 368, 40, 80, .85f, .75f});  // Suppressed within each class.
    SetCandidate(raw, 2, {1260, 728, 80, 48, 0, .62f});    // Inclusive scene threshold.
    SetCandidate(raw, 3, {640, 4, 40, 4, .96f, 0});        // Fully within top padding.
    SetCandidate(raw, 4, {640, 70, 40, 20, 0, .60f});      // Below smoke scene threshold.
    const detections_v1::TensorView view{
        raw.data(), raw.size() * sizeof(float), {1, 6, kFireRawCandidates}, 3, true, true};
    CHECK(ConvertFireRawResult(kV1, view, 1920, 1080, kPolicies, kOriginalRawGeometry).error ==
          FireResultError::InvalidContract);
    const auto v2 = ConvertFireRawResult(kV2, view, 1920, 1080, kPolicies, kOriginalRawGeometry);
    REQUIRE(v2.error == FireResultError::None);
    REQUIRE(v2.objects.size() == 3);
    CHECK(v2.objects[0].x1 == 930.f);
    CHECK(v2.objects[0].x2 == 990.f);
    CHECK(v2.objects[0].y1 == 480.f);
    CHECK(v2.objects[0].y2 == 600.f);
    REQUIRE(v2.objects[0].infos.size() == 1);
    CHECK(v2.objects[0].infos[0].class_name == "fire");
    REQUIRE(v2.objects[1].infos.size() == 1);
    CHECK(v2.objects[1].infos[0].class_name == "smog");
    CHECK(v2.objects[1].x1 == v2.objects[0].x1);
    CHECK(v2.objects[1].y1 == v2.objects[0].y1);
    CHECK(v2.objects[2].x1 == 1830.f);
    CHECK(v2.objects[2].x2 == 1920.f);
    CHECK(v2.objects[2].y1 == 1044.f);
    CHECK(v2.objects[2].y2 == 1080.f);
    REQUIRE(v2.objects[2].infos.size() == 1);
    CHECK(v2.objects[2].infos[0].confidence == .62f);

    auto smoke_only       = kPolicies;
    smoke_only[0].enabled = false;
    const auto smoke      = ConvertFireRawResult(kV2, view, 1920, 1080, smoke_only, kOriginalRawGeometry);
    REQUIRE(smoke.error == FireResultError::None);
    REQUIRE(smoke.objects.size() == 2);
    CHECK(smoke.objects[0].infos[0].confidence == .82f);
}

TEST_CASE("AX raw fire retains the configured post-NMS limit", "[axera][fire]") {
    std::vector<float> raw(6 * kFireRawCandidates);
    for (std::size_t i = 0; i < 305; ++i)
        SetCandidate(raw, i, {2.f + 4.f * static_cast<float>(i), 30, 1, 1, .8f, 0});
    const detections_v1::TensorView view{
        raw.data(), raw.size() * sizeof(float), {1, 6, kFireRawCandidates}, 3, true, true};
    const auto result = ConvertFireRawResult(kV2, view, 1920, 1080, kPolicies, kOriginalRawGeometry);
    REQUIRE(result.error == FireResultError::None);
    CHECK(result.objects.size() == 300);
}

TEST_CASE("Reduced AX raw fire profiles verify tensor size and remove their own letterbox", "[axera][fire]") {
    const bool medium        = GENERATE(true, false);
    const auto semantic      = medium ? kFireVideoRaw800x540 : kFireVideoRaw640x448;
    const auto geometry      = medium ? FireResultGeometry::kWide800x540 : FireResultGeometry::kWide640x448;
    const auto other         = medium ? FireResultGeometry::kWide640x448 : FireResultGeometry::kWide800x540;
    const int width          = medium ? 800 : 640;
    const int input_height   = medium ? 540 : 448;
    const int content_height = medium ? 450 : 360;
    const int top            = medium ? 45 : 44;
    const std::size_t candidates = medium ? 8925 : 5880;

    REQUIRE(FireVideoGeometry(semantic) == geometry);
    CHECK(IsFireRawGeometry(geometry));
    const auto input = FireGeometry(geometry);
    CHECK(input.input_width == width);
    CHECK(input.input_height == input_height);
    CHECK(input.content_left == 0);
    CHECK(input.content_top == top);
    CHECK(input.content_width == width);
    CHECK(input.content_height == content_height);

    const std::array<std::size_t, 3> shape{1, 6, candidates};
    CHECK(FireOutputShape(geometry) == shape);
    std::vector<float> raw(6 * candidates);
    SetCandidate(raw, 0,
                 {width * .5f, top + content_height * .5f, width * .5f, content_height * .5f, .9f, 0});
    SetCandidate(raw, 1, {width * .5f, top * .5f, 12, top * .5f, .95f, 0});  // Entirely in padding.
    const detections_v1::TensorView view{raw.data(), raw.size() * sizeof(float), shape, 3, true, true};

    const auto result = ConvertFireRawResult(kV2, view, 1920, 1080, kPolicies, geometry);
    REQUIRE(result.error == FireResultError::None);
    REQUIRE(result.objects.size() == 1);
    CHECK(result.objects[0].x1 == 480.f);
    CHECK(result.objects[0].x2 == 1440.f);
    CHECK(result.objects[0].y1 == 270.f);
    CHECK(result.objects[0].y2 == 810.f);
    CHECK(ConvertFireRawResult(kV2, view, 1920, 1080, kPolicies, other).error ==
          FireResultError::InvalidTensor);
    CHECK(ConvertFireRawResult(kV2, view, 1280, 720, kPolicies, geometry).error ==
          FireResultError::InvalidGeometry);
}
}  // namespace
