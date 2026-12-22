#include "catch_amalgamated.hpp"
#include "nn/device/axera/axera_dino_contract.h"
#include "nn/device/axera/axera_dino_resize.h"

namespace dino = cosmo::nn::axera::dino;

TEST_CASE("AX DINO matches host input order and assigns scores and boxes by name", "[axera][dino]") {
    std::vector<std::string> inputs{"samples",         "position_ids",   "text_self_attention_masks",
                                    "input_ids",       "token_type_ids", "attention_mask",
                                    "text_token_mask", "proposals"};
    CHECK(dino::ValidNames(inputs, {"logits", "boxes"}));
    CHECK_FALSE(dino::ValidNames(inputs, {"boxes", "logits"}));
    std::swap(inputs[1], inputs[3]);
    CHECK_FALSE(dino::ValidNames(inputs, {"logits", "boxes"}));
}

TEST_CASE("AX DINO packs phrase masks with the original row stride and retains all terms", "[axera][dino]") {
    std::vector<float> mask(dino::kTokens * dino::kTokens);
    mask[0]                     = 1;
    mask[dino::kTokens + 2]     = 1;
    mask[2 * dino::kTokens + 1] = 1;
    std::array<uint8_t, 9> packed{};
    dino::PackMask(mask.data(), packed.data(), 3, 3);
    const std::array<uint8_t, 9> expected{1, 0, 0, 0, 0, 1, 0, 1, 0};
    CHECK(packed == expected);
    mask[31] = 1;
    CHECK(dino::FitsPrompt(mask.data(), 32));
    mask[32] = 1;
    CHECK_FALSE(dino::FitsPrompt(mask.data(), 32));
    CHECK(dino::FitsPrompt(mask.data(), 256));
    CHECK_FALSE(dino::FitsPrompt(mask.data(), 257));
}

TEST_CASE("AX DINO caches only a completely matching BERT request", "[axera][dino]") {
    std::array<std::int32_t, dino::kTokens> ids{}, positions{}, types{};
    std::vector<float> mask(dino::kTokens * dino::kTokens);
    dino::Inputs frame{nullptr,      positions.data(), nullptr, ids.data(),
                       types.data(), mask.data(),      nullptr, nullptr};
    dino::PromptKey cache;
    CHECK_FALSE(cache.Matches(frame));
    cache.Save(frame);
    int image = 1;
    frame[0]  = &image;
    CHECK(cache.Matches(frame));
    ids[1] = 4937;
    CHECK_FALSE(cache.Matches(frame));
    cache.Save(frame);
    positions[1] = 1;
    CHECK_FALSE(cache.Matches(frame));
    cache.Save(frame);
    types[1] = 1;
    CHECK_FALSE(cache.Matches(frame));
    cache.Save(frame);
    mask.back() = 1;
    CHECK_FALSE(cache.Matches(frame));
    cache.Save(frame);
    CHECK(cache.Matches(frame));
    cache.Invalidate();
    CHECK_FALSE(cache.Matches(frame));
}

#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(__aarch64__)
TEST_CASE("AX normalized bilinear sampling keeps RGB plane order and corners", "[axera][dino][preprocess]") {
    std::array<uint8_t, 12 * 2 * 3> pixels{};
    for (std::size_t i = 0; i < pixels.size(); ++i)
        pixels[i] = static_cast<uint8_t>(i);
    std::array<float, 16 * 3 * 3> dst{};
    float mean[] = {0, 0, 0}, scale[] = {1, 1, 1};
    REQUIRE(dino::ResizeNormalize(pixels.data(), 12, 2, dst.data(), 16, 3, true, mean, scale));
    CHECK(dst[0] == Catch::Approx(2.f / 255.f));
    CHECK(dst[47] == Catch::Approx(71.f / 255.f));
    CHECK(dst[95] == Catch::Approx(70.f / 255.f));
    CHECK(dst[143] == Catch::Approx(69.f / 255.f));
    CHECK_FALSE(dino::ResizeNormalize(pixels.data(), 12, 2, dst.data(), 7, 3, true, mean, scale));
}
#endif
