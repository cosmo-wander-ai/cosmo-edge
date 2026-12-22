#pragma once

#include <nlohmann/json.hpp>
#include <string>
#include <utility>

#include "infer/OpenAiVlmClient.h"

namespace cosmo::axllm {

// Local AXLLM packages are served by a loopback-only runner. User-configured
// remote providers continue to use the flow's OpenAI-compatible path.
inline bool ReadConfig(const nlohmann::json& package, OpenAiVlmConfig& result) {
    if (!package.is_object() || !package.contains("model_type") || package.at("model_type") != "qwen3_5" ||
        !package.contains("chip_type") || package.at("chip_type") != "AX650N" ||
        !package.contains("model_name") || !package.at("model_name").is_string() ||
        package.at("model_name").get_ref<const std::string&>().empty())
        return false;
    OpenAiVlmConfig config;
    // The registry selects a local model. Its internal transport speaks the
    // OpenAI-compatible protocol without consulting scene-supplied URLs.
    config.provider         = "openai_compatible";
    config.base_url         = "http://127.0.0.1:18891/v1";
    config.model            = package.at("model_name").get<std::string>();
    config.max_tokens       = 128;
    config.disable_thinking = true;
    // Preserve the scene's generation style, including deterministic reviews.
    config.temperature = -1.0f;
    config.top_p       = -1.0f;
    result             = std::move(config);
    return true;
}

inline bool ServesVision(const nlohmann::json& response, const std::string& model) {
    if (!response.contains("data") || !response.at("data").is_array())
        return false;
    for (const auto& entry : response.at("data")) {
        if (entry.contains("id") && entry.at("id") == model && entry.contains("capabilities") &&
            entry.at("capabilities").contains("vision") && entry.at("capabilities").at("vision") == true)
            return true;
    }
    return false;
}

}  // namespace cosmo::axllm
