#pragma once

#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(__aarch64__)

#include <arm_neon.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace cosmo::nn::axera::dino {
// Four adjacent output pixels share two 16-byte source loads per row. Each
// table lookup gathers RRRR GGGG BBBB in the requested channel order.
struct ColumnGroup {
    int offset;
    uint8x16_t left, right;
    float32x4_t x;
};

template <int channel>
inline float32x4_t Extract(uint8x16_t data) {
    auto values = channel < 2 ? vmovl_u8(vget_low_u8(data)) : vmovl_high_u8(data);
    auto wide   = channel == 1 ? vmovl_high_u16(values) : vmovl_u16(vget_low_u16(values));
    return vcvtq_f32_u32(wide);
}

template <int channel>
inline float32x4_t Sample(uint8x16_t tl, uint8x16_t tr, uint8x16_t bl, uint8x16_t br, float32x4_t fx,
                          float32x4_t gx, float32x4_t fy, float32x4_t gy, float alpha, float beta) {
    // Preserve the rounding order of the scalar AArch64 bilinear path.
    auto p       = vmulq_f32(vmulq_f32(Extract<channel>(tr), fx), gy);
    p            = vfmaq_f32(p, vmulq_f32(Extract<channel>(tl), gx), gy);
    p            = vfmaq_f32(p, vmulq_f32(Extract<channel>(bl), gx), fy);
    p            = vfmaq_f32(p, vmulq_f32(Extract<channel>(br), fx), fy);
    auto rounded = vrndmq_f32(vaddq_f32(p, vdupq_n_f32(.5f)));
    return vfmaq_n_f32(vdupq_n_f32(beta), rounded, alpha);
}

// Return false before writing if a group spans more than 32 source bytes.
// Large downscales and narrow inputs use the portable implementation.
inline bool ResizeNormalize(const uint8_t* src, int width, int height, float* dst, int out_w, int out_h,
                            bool swap_rb, const float* mean, const float* scale) {
    if (width < 11 || height < 1 || out_w < 4 || out_h < 1 || out_w % 4 != 0)
        return false;
    const float ratio = static_cast<float>(width) / out_w;
    std::vector<ColumnGroup> groups(out_w / 4);
    for (int x = 0; x < out_w; x += 4) {
        auto& g          = groups[x / 4];
        uint8_t left[16] = {}, right[16] = {};
        float frac[4];
        for (int n = 0; n < 4; ++n) {
            const float sx = (x + n + .5f) * ratio - .5f;
            const int i    = static_cast<int>(std::floor(sx));
            const int a    = std::clamp(i, 0, width - 1);
            const int b    = std::min(a + 1, width - 1);
            frac[n]        = (i < 0 || i >= width - 1) ? 0 : sx - i;
            if (n == 0)
                g.offset = std::min(3 * a, width * 3 - 32);
            if (3 * b + 2 - g.offset >= 32)
                return false;
            for (int c = 0; c < 3; ++c) {
                int channel      = swap_rb ? 2 - c : c;
                left[4 * c + n]  = 3 * a + channel - g.offset;
                right[4 * c + n] = 3 * b + channel - g.offset;
            }
        }
        g.left  = vld1q_u8(left);
        g.right = vld1q_u8(right);
        g.x     = vld1q_f32(frac);
    }
    float a[3], b[3];
    for (int c = 0; c < 3; ++c) {
        a[c] = scale[c] * (1.f / 255.f);
        b[c] = -mean[c] * scale[c];
    }
    const float yr          = static_cast<float>(height) / out_h;
    const std::size_t plane = static_cast<std::size_t>(out_h) * out_w;
    for (int y = 0; y < out_h; ++y) {
        const float sy     = (y + .5f) * yr - .5f;
        const int k        = static_cast<int>(std::floor(sy));
        const int row      = std::clamp(k, 0, height - 1);
        auto fy            = vdupq_n_f32((k < 0 || k >= height - 1) ? 0 : sy - k);
        auto gy            = vsubq_f32(vdupq_n_f32(1), fy);
        const auto *top    = src + static_cast<std::size_t>(row) * width * 3,
                   *bottom = src + static_cast<std::size_t>(std::min(height - 1, row + 1)) * width * 3;
        for (const auto& g : groups) {
            uint8x16x2_t t = {vld1q_u8(top + g.offset), vld1q_u8(top + g.offset + 16)};
            uint8x16x2_t u = {vld1q_u8(bottom + g.offset), vld1q_u8(bottom + g.offset + 16)};
            auto tl = vqtbl2q_u8(t, g.left), tr = vqtbl2q_u8(t, g.right);
            auto bl = vqtbl2q_u8(u, g.left), br = vqtbl2q_u8(u, g.right);
            auto gx = vsubq_f32(vdupq_n_f32(1), g.x);
            vst1q_f32(dst, Sample<0>(tl, tr, bl, br, g.x, gx, fy, gy, a[0], b[0]));
            vst1q_f32(dst + plane, Sample<1>(tl, tr, bl, br, g.x, gx, fy, gy, a[1], b[1]));
            vst1q_f32(dst + 2 * plane, Sample<2>(tl, tr, bl, br, g.x, gx, fy, gy, a[2], b[2]));
            dst += 4;
        }
    }
    return true;
}
}  // namespace cosmo::nn::axera::dino
#endif
