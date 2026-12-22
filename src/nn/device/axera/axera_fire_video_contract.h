#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string_view>

namespace cosmo::nn::axera {

enum class FireResultGeometry { kSquare736, kWide1280x736, kWide800x540, kWide640x448 };

struct FireGeometrySpec {
    int input_width;
    int input_height;
    int content_left;
    int content_top;
    int content_width;
    int content_height;
    std::size_t raw_candidates;
};

inline constexpr std::string_view kFireVideoV1 =
    "ax650-nv12-1080p-pitch2048-bt709-limited-fire-smog-bgr736-pad161-k64-nms-v1";
inline constexpr std::string_view kFireVideoV2 =
    "ax650-nv12-1080p-pitch2048-bt709-limited-fire-smog-rgb1280x736-pad8-raw19320-cpunms-v2";
inline constexpr std::string_view kFireVideoRaw800x540 =
    "ax650-nv12-1080p-pitch2048-bt709-limited-fire-smog-rgb800x540-pad45-raw8925-cpunms-v2";
inline constexpr std::string_view kFireVideoRaw640x448 =
    "ax650-nv12-1080p-pitch2048-bt709-limited-fire-smog-rgb640x448-pad44-raw5880-cpunms-v2";
inline constexpr std::size_t kFireRawCandidates = 19320;

inline constexpr FireGeometrySpec FireGeometry(FireResultGeometry geometry) {
    switch (geometry) {
        case FireResultGeometry::kSquare736:
            return {736, 736, 0, 161, 736, 414, 0};
        case FireResultGeometry::kWide1280x736:
            return {1280, 736, 0, 8, 1280, 720, kFireRawCandidates};
        case FireResultGeometry::kWide800x540:
            return {800, 540, 0, 45, 800, 450, 8925};
        case FireResultGeometry::kWide640x448:
            return {640, 448, 0, 44, 640, 360, 5880};
    }
    return {};
}

inline constexpr bool IsFireRawGeometry(FireResultGeometry geometry) {
    return FireGeometry(geometry).raw_candidates > 0;
}

inline constexpr std::optional<FireResultGeometry> FireVideoGeometry(std::string_view semantic) {
    if (semantic == kFireVideoV1)
        return FireResultGeometry::kSquare736;
    if (semantic == kFireVideoV2)
        return FireResultGeometry::kWide1280x736;
    if (semantic == kFireVideoRaw800x540)
        return FireResultGeometry::kWide800x540;
    if (semantic == kFireVideoRaw640x448)
        return FireResultGeometry::kWide640x448;
    return std::nullopt;
}

inline constexpr bool FireMatchesNms(FireResultGeometry geometry, float confidence, float iou) {
    if (IsFireRawGeometry(geometry))
        return confidence == .001f && iou == .70f;
    return geometry == FireResultGeometry::kSquare736 && confidence == .1f && iou == .35f;
}

inline constexpr std::size_t FireResultCapacity(FireResultGeometry geometry) {
    return IsFireRawGeometry(geometry) ? 300 : 64;
}

inline constexpr std::array<std::size_t, 3> FireOutputShape(FireResultGeometry geometry) {
    if (const auto raw_candidates = FireGeometry(geometry).raw_candidates; raw_candidates > 0)
        return {1, 6, raw_candidates};
    return {1, FireResultCapacity(geometry) + 1, 6};
}

}  // namespace cosmo::nn::axera
