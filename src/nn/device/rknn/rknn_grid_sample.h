#pragma once

#ifdef COSMO_NN_USE_RKNN_BACKEND
#include <cstddef>

#include "nn/core/status.h"
#include "rknn_api.h"

namespace cosmo::nn {

inline constexpr char kGroundingDinoRknnContract[] = "cosmo.rknn.grounding_dino.v1";

// ONNX GridSample for contiguous NCHW features and an [N,OH,OW,2] grid:
// bilinear interpolation, zero padding, align_corners=false.
void SampleDinoGrid(const float* features, const float* grid, float* output, int batch, int channels,
                    int height, int width, size_t points_per_image);
Status RegisterDinoGridSample(rknn_context context);

}  // namespace cosmo::nn
#endif
