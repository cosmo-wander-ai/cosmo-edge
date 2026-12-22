#include "catch_amalgamated.hpp"
#include "infer/AxllmModel.h"

TEST_CASE("AXLLM uses a local model package and validates vision support", "[axera][vlm]") {
    using namespace cosmo;
    OpenAiVlmConfig config;
    nlohmann::json package = {{"model_type", "qwen3_5"},
                              {"model_name", "AXERA-TECH/Qwen3.5-2B"},
                              {"chip_type", "AX650N"},
                              {"base_url", "https://example.invalid"}};
    REQUIRE(axllm::ReadConfig(package, config));
    CHECK(config.model == "AXERA-TECH/Qwen3.5-2B");
    CHECK(config.base_url == "http://127.0.0.1:18891/v1");
    CHECK(config.disable_thinking);
    CHECK(config.Enabled());
    CHECK(config.api_key.empty());
    auto response = nlohmann::json::parse(
        R"({"data":[{"id":"different","capabilities":{"vision":true}},{"id":"AXERA-TECH/Qwen3.5-2B","capabilities":{"vision":false}}]})");
    CHECK_FALSE(axllm::ServesVision(response, config.model));
    response["data"][1]["capabilities"]["vision"] = true;
    CHECK(axllm::ServesVision(response, config.model));
    CHECK_FALSE(axllm::ServesVision({}, config.model));
    package["chip_type"] = "BM1688";
    CHECK_FALSE(axllm::ReadConfig(package, config));
    package["chip_type"]  = "AX650N";
    package["model_type"] = "dino";
    CHECK_FALSE(axllm::ReadConfig(package, config));
    package["model_type"] = "qwen3_5";
    package["model_name"] = "";
    CHECK_FALSE(axllm::ReadConfig(package, config));
}
