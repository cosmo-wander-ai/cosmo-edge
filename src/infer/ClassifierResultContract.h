#pragma once

#include <algorithm>
#include <cstddef>
#include <vector>

#include "nn/utils/net_utils.h"

namespace cosmo {

// A fixed-batch model can return trailing rows even when fewer ROIs are
// supplied. Both ONNX Runtime and BMRT expose that full output shape.
inline bool ValidateClassifierResults(std::vector<std::vector<nn::ObjectInfoV1>>& outputs, size_t expected,
                                      size_t max_batch, nn::DeviceType device) {
    const bool allow_fixed_padding = device == nn::DEVICE_CPU || device == nn::DEVICE_SOPHON_TPU;
    const bool exact               = outputs.size() == expected;
    const bool padded = allow_fixed_padding && expected < max_batch && outputs.size() == max_batch;
    if ((!exact && !padded) ||
        !std::all_of(outputs.begin(), outputs.end(), [](const auto& output) { return output.size() == 1; }))
        return false;
    if (padded)
        outputs.resize(expected);
    return true;
}

}  // namespace cosmo
