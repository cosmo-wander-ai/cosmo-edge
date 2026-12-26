#pragma once

#ifdef COSMO_NN_USE_AXERA_BACKEND

#include <cstdint>
#include <memory>
#include <nlohmann/json.hpp>
#include <vector>

#include "infer/SecondaryClassifier.h"

namespace cosmo {
// Passed to the owner thread after selecting the inference profile and
// checking the configuration and both referenced models against the catalog.
struct AxeraCascadeModel {
    using Bytes = std::shared_ptr<const std::vector<std::uint8_t>>;
    nlohmann::json detector;
    nlohmann::json classifier;
    SecondaryClassifierConfig review;
    float coordinate_scale{1.f};
    float probability_step{};
    Bytes primary;
    Bytes secondary;
};
}  // namespace cosmo
#endif
