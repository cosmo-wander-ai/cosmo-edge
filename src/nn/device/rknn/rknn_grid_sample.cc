#ifdef COSMO_NN_USE_RKNN_BACKEND
#include "nn/device/rknn/rknn_grid_sample.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <string_view>

#if __has_include(<rknn_custom_op.h>)
#include <rknn_custom_op.h>
#endif

namespace cosmo::nn {

void SampleDinoGrid(const float* features, const float* grid, float* output, int batch, int channels,
                    int height, int width, size_t points_per_image) {
    const size_t plane = static_cast<size_t>(height) * width;
    for (int n = 0; n < batch; ++n) {
        for (size_t p = 0; p < points_per_image; ++p) {
            const float* xy    = grid + 2 * (static_cast<size_t>(n) * points_per_image + p);
            const float x      = ((xy[0] + 1.0f) * width - 1.0f) * 0.5f;
            const float y      = ((xy[1] + 1.0f) * height - 1.0f) * 0.5f;
            const size_t first = static_cast<size_t>(n) * channels;
            if (!(x > -1 && x < width && y > -1 && y < height)) {
                for (int c = 0; c < channels; ++c)
                    output[(first + c) * points_per_image + p] = 0;
                continue;
            }
            const int x0 = static_cast<int>(std::floor(x)), y0 = static_cast<int>(std::floor(y));
            const float dx = x - x0, dy = y - y0;
            // Reuse spatial indices across all channels at a grid point.
            const auto index = [&](int row, int col) -> int64_t {
                return row >= 0 && row < height && col >= 0 && col < width
                           ? static_cast<int64_t>(row) * width + col
                           : -1;
            };
            const auto top_left     = index(y0, x0);
            const auto top_right    = index(y0, x0 + 1);
            const auto bottom_left  = index(y0 + 1, x0);
            const auto bottom_right = index(y0 + 1, x0 + 1);
            for (int c = 0; c < channels; ++c) {
                const float* pixels = features + (first + c) * plane;
                const auto at       = [&](int64_t offset) { return offset >= 0 ? pixels[offset] : 0.0f; };
                // Preserve the horizontal fused multiply-add rounding on ARM builds.
                const float top    = dx * at(top_right) + (1 - dx) * at(top_left);
                const float bottom = dx * at(bottom_right) + (1 - dx) * at(bottom_left);
                output[(first + c) * points_per_image + p] = (1 - dy) * top + dy * bottom;
            }
        }
    }
}

#if __has_include(<rknn_custom_op.h>)
namespace {
    bool MatchesString(rknn_custom_op_context* ctx, const char* key, std::string_view expected) {
        rknn_custom_op_attr attr{};
        rknn_custom_op_get_op_attr(ctx, key, &attr);
        if (!attr.data)
            return true;  // The ONNX defaults are bilinear and zeros.
        if (attr.dtype != RKNN_TENSOR_UINT8 && attr.dtype != RKNN_TENSOR_INT8)
            return false;
        std::string_view value(static_cast<const char*>(attr.data), attr.n_elems);
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"')
            value = value.substr(1, value.size() - 2);
        return value == expected;
    }

    int CheckMode(rknn_custom_op_context* ctx, rknn_custom_op_tensor*, uint32_t, rknn_custom_op_tensor*,
                  uint32_t) {
        if (!MatchesString(ctx, "mode", "bilinear") || !MatchesString(ctx, "padding_mode", "zeros"))
            return RKNN_ERR_PARAM_INVALID;
        rknn_custom_op_attr attr{};
        rknn_custom_op_get_op_attr(ctx, "align_corners", &attr);
        if (!attr.data)
            return RKNN_SUCC;
        if (attr.n_elems != 1)
            return RKNN_ERR_PARAM_INVALID;
        if (attr.dtype == RKNN_TENSOR_INT64 && *static_cast<const int64_t*>(attr.data) == 0)
            return RKNN_SUCC;
        if (attr.dtype == RKNN_TENSOR_INT32 && *static_cast<const int32_t*>(attr.data) == 0)
            return RKNN_SUCC;
        return RKNN_ERR_PARAM_INVALID;
    }

    // RKNN's compute callback exposes logical tensors; packed native buffers use a different callback.
    float* FloatData(const rknn_custom_op_tensor& tensor) {
        const auto& a   = tensor.attr;
        const auto& mem = tensor.mem;
        // The logical callback keeps ONNX axis order on contiguous, untagged reshape views.
        const bool planar = a.fmt == RKNN_TENSOR_NCHW || a.fmt == RKNN_TENSOR_UNDEFINED;
        if (a.n_dims != 4 || a.type != RKNN_TENSOR_FLOAT32 || !planar || !mem.virt_addr || mem.offset < 0 ||
            static_cast<uint32_t>(mem.offset) > mem.size || (a.w_stride && a.w_stride != a.dims[3]))
            return nullptr;
        size_t bytes = sizeof(float);
        for (int i = 0; i < 4; i++) {
            if (!a.dims[i] || a.dims[i] > static_cast<uint32_t>(std::numeric_limits<int>::max()) ||
                bytes > std::numeric_limits<uint32_t>::max() / a.dims[i])
                return nullptr;
            bytes *= a.dims[i];
        }
        if (bytes > a.size || bytes > mem.size - static_cast<uint32_t>(mem.offset))
            return nullptr;
        auto* data = static_cast<uint8_t*>(mem.virt_addr) + mem.offset;
        return reinterpret_cast<uintptr_t>(data) % alignof(float) == 0 ? reinterpret_cast<float*>(data)
                                                                       : nullptr;
    }

    int Compute(rknn_custom_op_context*, rknn_custom_op_tensor* inputs, uint32_t num_inputs,
                rknn_custom_op_tensor* outputs, uint32_t num_outputs) {
        if (!inputs || !outputs || num_inputs != 2 || num_outputs != 1)
            return RKNN_ERR_PARAM_INVALID;
        const auto* in   = FloatData(inputs[0]);
        const auto* grid = FloatData(inputs[1]);
        auto* out        = FloatData(outputs[0]);
        if (!in || !grid || !out)
            return RKNN_ERR_PARAM_INVALID;
        const auto* a = inputs[0].attr.dims;
        const auto* g = inputs[1].attr.dims;
        const auto* o = outputs[0].attr.dims;
        if (g[0] != a[0] || g[3] != 2 || o[0] != a[0] || o[1] != a[1] || o[2] != g[1] || o[3] != g[2])
            return RKNN_ERR_PARAM_INVALID;
        SampleDinoGrid(in, grid, out, a[0], a[1], a[2], a[3], static_cast<size_t>(g[1]) * g[2]);
        return RKNN_SUCC;
    }
}  // namespace
#endif

Status RegisterDinoGridSample(rknn_context context) {
#if __has_include(<rknn_custom_op.h>)
    static rknn_custom_op op = [] {
        rknn_custom_op descriptor{};
        descriptor.version = 1;
        descriptor.target  = RKNN_TARGET_TYPE_CPU;
        std::strcpy(descriptor.op_type, "GridSample");
        descriptor.init    = CheckMode;
        descriptor.compute = Compute;
        return descriptor;
    }();
    const int ret = rknn_register_custom_ops(context, &op, 1);
    if (ret != RKNN_SUCC)
        return Status(COSMO_NN_ERR_LOAD_MODEL, "Failed to register DINO GridSample: " + std::to_string(ret));
    return Status{COSMO_NN_OK};
#else
    (void)context;
    return Status(COSMO_NN_ERR_UNSUPPORT_NET,
                  "DINO GridSample requires the RKNN custom-op SDK header at build time");
#endif
}

}  // namespace cosmo::nn
#endif
