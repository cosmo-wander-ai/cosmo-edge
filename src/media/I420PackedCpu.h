#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(__aarch64__)
#include <arm_neon.h>
#endif

namespace cosmo::media::detail {

#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(__aarch64__)
inline int16x8_t Centered(uint8x8_t x, uint8_t center) {
    return vreinterpretq_s16_u16(vsubl_u8(x, vdup_n_u8(center)));
}
inline uint8x8_t BgrChannel(int32x4_t lo, int32x4_t hi) {
    return vqmovun_s16(vcombine_s16(vrshrn_n_s32(lo, 8), vrshrn_n_s32(hi, 8)));
}
template <bool Bgr>
inline void StorePixels(const uint8_t* y, int16x8_t u, int16x8_t v, uint8_t* dst) {
    auto c  = Centered(vld1_u8(y), 16);
    auto y0 = vmull_n_s16(vget_low_s16(c), 298);
    auto y1 = vmull_high_n_s16(c, 298);
    uint8x8x3_t packed;
    packed.val[Bgr ? 0 : 2] = BgrChannel(vmlal_n_s16(y0, vget_low_s16(u), 516), vmlal_high_n_s16(y1, u, 516));
    packed.val[1] = BgrChannel(vmlsl_n_s16(vmlsl_n_s16(y0, vget_low_s16(u), 100), vget_low_s16(v), 208),
                               vmlsl_high_n_s16(vmlsl_high_n_s16(y1, u, 100), v, 208));
    packed.val[Bgr ? 2 : 0] = BgrChannel(vmlal_n_s16(y0, vget_low_s16(v), 409), vmlal_high_n_s16(y1, v, 409));
    vst3_u8(dst, packed);
}
#endif

// Matches the existing CPU BT.601 limited-range integer conversion. The
// caller owns distinct, tightly packed I420 input and RGB/BGR output buffers.
template <bool Bgr>
inline bool I420ToPacked(const uint8_t* src, uint8_t* dst, int width, int height,
                         size_t available = std::numeric_limits<size_t>::max()) {
    if (!src || !dst || width <= 0 || height <= 0 || (width & 1) || (height & 1))
        return false;
    const size_t w = static_cast<size_t>(width), h = static_cast<size_t>(height);
    if (w > std::numeric_limits<size_t>::max() / h || w * h > std::numeric_limits<size_t>::max() / 3)
        return false;
    const size_t pixels = w * h;
    if (available < pixels + pixels / 2)
        return false;
    const uint8_t* const y = src;
    const uint8_t* const u = src + pixels;
    const uint8_t* const v = u + pixels / 4;
    const auto clip        = [](int x) { return static_cast<uint8_t>(std::clamp(x, 0, 255)); };
    for (size_t row = 0; row < h; row += 2) {
        size_t col = 0;
#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(__aarch64__)
        // Keep the two stores in a sequential row so large frames stream into memory.
        col = w - w % 16;
        for (size_t dy = 0; dy < 2; ++dy) {
            const auto row_offset = (row + dy) * w;
            for (size_t x = 0; x < col; x += 16) {
                const auto chroma = (row / 2) * (w / 2) + x / 2;
                const auto d      = Centered(vld1_u8(u + chroma), 128);
                const auto e      = Centered(vld1_u8(v + chroma), 128);
                const auto offset = row_offset + x;
                StorePixels<Bgr>(y + offset, vzip1q_s16(d, d), vzip1q_s16(e, e), dst + 3 * offset);
                StorePixels<Bgr>(y + offset + 8, vzip2q_s16(d, d), vzip2q_s16(e, e), dst + 3 * offset + 24);
            }
        }
#endif
        for (; col < w; col += 2) {
            const size_t chroma = (row / 2) * (w / 2) + col / 2;
            const int d         = static_cast<int>(u[chroma]) - 128;
            const int e         = static_cast<int>(v[chroma]) - 128;
            const int red       = 409 * e + 128;
            const int green     = -100 * d - 208 * e + 128;
            const int blue      = 516 * d + 128;
            for (size_t dy = 0; dy < 2; ++dy) {
                const size_t offset = (row + dy) * w + col;
                for (size_t dx = 0; dx < 2; ++dx) {
                    const int lum   = 298 * (static_cast<int>(y[offset + dx]) - 16);
                    const uint8_t r = clip((lum + red) >> 8);
                    const uint8_t g = clip((lum + green) >> 8);
                    const uint8_t b = clip((lum + blue) >> 8);
                    auto* pixel     = dst + 3 * (offset + dx);
                    pixel[0]        = Bgr ? b : r;
                    pixel[1]        = g;
                    pixel[2]        = Bgr ? r : b;
                }
            }
        }
    }
    return true;
}
}  // namespace cosmo::media::detail
