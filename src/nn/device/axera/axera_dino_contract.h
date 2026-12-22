#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace cosmo::nn::axera::dino {

// These are the eight outputs of CpuDinoEncodeNode, independent of SDK input order.
struct Input {
    const char* name;
    std::vector<int> shape;
    bool integer{false};
};

inline constexpr int kTokens  = 256;
inline constexpr int kQueries = 900;
inline const std::array<Input, 8> kInputs{{{"samples", {1, 3, 800, 800}},
                                           {"position_ids", {1, kTokens}, true},
                                           {"text_self_attention_masks", {1, kTokens, kTokens}},
                                           {"input_ids", {1, kTokens}, true},
                                           {"token_type_ids", {1, kTokens}, true},
                                           {"attention_mask", {1, kTokens, kTokens}},
                                           {"text_token_mask", {1, kTokens}},
                                           {"proposals", {1, 13294, 4}}}};
using Inputs = std::array<const void*, 8>;

inline bool ValidNames(const std::vector<std::string>& names, const std::vector<std::string>& outputs) {
    return names.size() == kInputs.size() && outputs == std::vector<std::string>{"logits", "boxes"} &&
           std::equal(kInputs.begin(), kInputs.end(), names.begin(),
                      [](const Input& x, const std::string& name) { return x.name == name; });
}

// A compact compiled graph must reject a long prompt rather than silently dropping terms.
inline bool FitsPrompt(const float* mask, int limit) {
    return mask && limit > 2 && limit <= kTokens &&
           std::all_of(mask + limit, mask + kTokens, [](float x) { return x == 0.0f; });
}

inline void PackMask(const float* src, std::uint8_t* dst, int rows, int cols) {
    for (int row = 0; row < rows; ++row)
        for (int col = 0; col < cols; ++col)
            dst[row * cols + col] = src[row * kTokens + col] != 0.f;
}

// No image or result cache. Keep the precise BERT inputs, including the
// per-phrase attention mask, so a prompt change cannot reuse stale features.
class PromptKey {
public:
    bool Matches(const Inputs& x) const {
        return valid_ && std::memcmp(ids_.data(), x[3], sizeof(ids_)) == 0 &&
               std::memcmp(positions_.data(), x[1], sizeof(positions_)) == 0 &&
               std::memcmp(types_.data(), x[4], sizeof(types_)) == 0 &&
               std::memcmp(mask_.data(), x[5], sizeof(mask_)) == 0;
    }
    void Save(const Inputs& x) {
        std::memcpy(ids_.data(), x[3], sizeof(ids_));
        std::memcpy(positions_.data(), x[1], sizeof(positions_));
        std::memcpy(types_.data(), x[4], sizeof(types_));
        std::memcpy(mask_.data(), x[5], sizeof(mask_));
        valid_ = true;
    }
    void Invalidate() {
        valid_ = false;
    }

private:
    bool valid_{false};
    std::array<std::int32_t, kTokens> ids_{}, positions_{}, types_{};
    std::array<float, kTokens * kTokens> mask_{};
};

}  // namespace cosmo::nn::axera::dino
