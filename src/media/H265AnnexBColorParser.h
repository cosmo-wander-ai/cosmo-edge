#pragma once

#include <array>
#include <cstdint>
#include <vector>

#include "media/VideoColorProvenance.h"

namespace cosmo::media {

// Single-layer HEVC Main, progressive 8-bit 4:2:0. Each input packet is
// one picture. The VDEC owner checks the first IDR and binds the parsed
// color and conformance window to the returned frame, including B pictures.
class H265AnnexBColorParser {
public:
    bool BeginGeneration(uint64_t generation);
    bool ParseAccessUnit(uint64_t generation, const uint8_t* data, size_t size, VideoColorEvidence& output);

private:
    bool ParseNal(unsigned type, const std::vector<uint8_t>& rbsp, bool first, bool& picture);
    uint64_t generation_{};
    bool fault_{};
    uint32_t vps_id_{}, sps_id_{}, pps_id_{};
    std::array<std::vector<uint8_t>, 3> parameters_;
    VideoColorEvidence color_;
};
}  // namespace cosmo::media
