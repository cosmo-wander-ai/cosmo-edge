#include "util/InferenceInputSize.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <limits>
#include <set>

#include "nlohmann/json.hpp"
#include "util/PathUtil.h"

namespace cosmo {
namespace {
    bool ReadSize(const nlohmann::json& value, InferenceInputSize& size) {
        if (!value.is_array() || value.size() != 2)
            return false;
        for (const auto& dim : value) {
            if (!dim.is_number_integer() || dim.get<int64_t>() <= 0 ||
                dim.get<int64_t>() > std::numeric_limits<int>::max())
                return false;
        }
        size = {value[1].get<int>(), value[0].get<int>()};
        return true;
    }

    bool ValidVariant(const nlohmann::json& variant, std::set<std::string>& files) {
        if (!variant.is_object() || !variant.contains("input_size") || !variant.contains("file_name") ||
            !variant["file_name"].is_string())
            return false;
        const auto& file = variant["file_name"].get_ref<const std::string&>();
        if (!path::IsSafePathComponent(file) || !files.insert(file).second)
            return false;
        if (variant.contains("output_shape")) {
            const auto& shape = variant["output_shape"];
            if (!shape.is_array() || shape.size() != 3 || shape[0] != 1)
                return false;
            for (const auto& dim : shape) {
                if (!dim.is_number_integer() || dim.get<int64_t>() <= 0 ||
                    dim.get<int64_t>() > std::numeric_limits<int>::max())
                    return false;
            }
        }
        if (variant.contains("confidence_threshold")) {
            const auto& threshold = variant["confidence_threshold"];
            if (!threshold.is_number() || !std::isfinite(threshold.get<double>()) || threshold < 0 ||
                threshold > 1)
                return false;
        }
        if (variant.contains("blend_mode") && variant["blend_mode"] != "linear" &&
            variant["blend_mode"] != "logit" && variant["blend_mode"] != "geometric")
            return false;
        if (variant.contains("blend_weights")) {
            const auto& weights = variant["blend_weights"];
            if (!weights.is_object() || weights.empty())
                return false;
            for (const auto& weight : weights) {
                if (!weight.is_number() || weight < 0 || weight > 1)
                    return false;
            }
        }
        return true;
    }
}  // namespace

bool InferenceInputSize::operator==(const InferenceInputSize& other) const {
    return width == other.width && height == other.height;
}

bool InferenceInputSize::operator!=(const InferenceInputSize& other) const {
    return !(*this == other);
}

std::string InferenceInputSize::ToString() const {
    return std::to_string(width) + "x" + std::to_string(height);
}

bool ParseInferenceInputSize(const std::string& value, InferenceInputSize& size) {
    const auto separator = value.find('x');
    if (separator == std::string::npos)
        return false;
    InferenceInputSize parsed;
    const auto* begin = value.data();
    const auto* end   = begin + value.size();
    const auto width  = std::from_chars(begin, begin + separator, parsed.width);
    const auto height = std::from_chars(begin + separator + 1, end, parsed.height);
    if (width.ec != std::errc{} || width.ptr != begin + separator || height.ec != std::errc{} ||
        height.ptr != end || parsed.width <= 0 || parsed.height <= 0 || parsed.ToString() != value)
        return false;
    size = parsed;
    return true;
}

bool SupportsInferenceInputSizes(std::string_view model_type) {
    return model_type == "yolo26_det" || model_type == "yolo26_person_attributes";
}

bool ReadInferenceInputSizes(const nlohmann::json& config, InferenceInputSizes& sizes, std::string& error) {
    sizes = {};
    error.clear();
    if (!config.contains("models") || !config["models"].is_array())
        return true;
    bool dynamic  = false;
    bool variants = false;
    for (const auto& model : config["models"]) {
        if (model.contains("params")) {
            dynamic |= model["params"].contains("input_sizes");
            variants |= model["params"].contains("input_variants");
        }
    }
    if (config["models"].empty())
        return true;
    const auto& model = config["models"][0];
    if (model.contains("params") && model["params"].is_object() && model["params"].contains("input_size"))
        ReadSize(model["params"]["input_size"], sizes.default_size);
    if (!dynamic && !variants)
        return true;
    const auto fail = [&error](const char* reason) {
        error = reason;
        return false;
    };
    if (dynamic && variants)
        return fail("input_sizes and input_variants are mutually exclusive");
    const auto type = config.find("model_type");
    if (type == config.end() || !type->is_string() ||
        !SupportsInferenceInputSizes(type->get_ref<const std::string&>()) || config["models"].size() != 1 ||
        (model.contains("max_batch") &&
         (!model["max_batch"].is_number_integer() || model["max_batch"] != 1)) ||
        !model.contains("inputs") || !model["inputs"].is_array() || model["inputs"].size() != 1 ||
        !model.contains("outputs") || !model["outputs"].is_array() || model["outputs"].size() != 1)
        return fail("Multiple sizes require a single-input, single-output YOLO26 detector with batch 1");
    const auto& params = model["params"];
    const auto& values = params[variants ? "input_variants" : "input_sizes"];
    if (variants && (!values.is_array() || values.size() != 4))
        return fail("input_variants must contain four fixed-size detectors");
    if (dynamic && (!values.is_array() || values.size() != 3))
        return fail("input_sizes must contain exactly three [height, width] pairs");
    std::set<std::string> files;
    for (const auto& value : values) {
        if (variants && !ValidVariant(value, files))
            return fail("Invalid input variant or duplicate weight file");
        if (variants && (value.contains("blend_mode") || value.contains("blend_weights")) &&
            (!config.contains("secondary_classifier") || !config["secondary_classifier"].is_object()))
            return fail("Variant score fusion requires secondary_classifier");
        InferenceInputSize size;
        // The compiled profile defines the external shape. A model can pad it internally.
        if (!ReadSize(variants ? value["input_size"] : value, size) ||
            static_cast<uint64_t>(size.width) * size.height * 3 > std::numeric_limits<int>::max() ||
            std::find(sizes.sizes.begin(), sizes.sizes.end(), size) != sizes.sizes.end())
            return fail("Detector sizes must be distinct positive image sizes within tensor capacity");
        sizes.sizes.push_back(size);
    }
    if (std::find(sizes.sizes.begin(), sizes.sizes.end(), sizes.default_size) == sizes.sizes.end())
        return fail("input_size must be one of the declared sizes");
    const auto expected = nlohmann::json::array({1, 3, sizes.default_size.height, sizes.default_size.width});
    if (!model["inputs"][0].contains("shape") || model["inputs"][0]["shape"] != expected)
        return fail("The configured input shape must match the default NCHW input size");
    return true;
}

bool SelectInferenceInputVariant(nlohmann::json& config, const std::optional<InferenceInputSize>& requested,
                                 std::string& filename, std::string& error) {
    filename.clear();
    InferenceInputSizes sizes;
    if (!ReadInferenceInputSizes(config, sizes, error))
        return false;
    if (sizes.sizes.empty() || !config["models"][0]["params"].contains("input_variants"))
        return true;
    InferenceInputSize selected;
    if (!ResolveInferenceInputSize(sizes, requested, selected, error))
        return false;
    auto& model         = config["models"][0];
    auto& params        = model["params"];
    const auto index    = std::find(sizes.sizes.begin(), sizes.sizes.end(), selected) - sizes.sizes.begin();
    const auto& variant = params["input_variants"][index];
    filename            = variant["file_name"].get<std::string>();
    model["file_name"]  = filename;
    model["inputs"][0]["shape"] = {1, 3, selected.height, selected.width};
    params["input_size"]        = variant["input_size"];
    if (variant.contains("confidence_threshold"))
        params["confidence_threshold"] = variant["confidence_threshold"];
    if (variant.contains("output_shape"))
        model["outputs"][0]["shape"] = variant["output_shape"];
    for (const auto* field : {"blend_mode", "blend_weights"}) {
        if (variant.contains(field))
            config["secondary_classifier"][field] = variant[field];
    }
    // A fixed file must never reach the backend as a dynamic shape profile.
    params.erase("input_variants");
    return true;
}

bool ResolveInferenceInputSize(const InferenceInputSizes& sizes,
                               const std::optional<InferenceInputSize>& requested,
                               InferenceInputSize& effective, std::string& error) {
    effective = requested.value_or(sizes.default_size);
    if (requested && (sizes.sizes.empty() ? effective != sizes.default_size
                                          : std::find(sizes.sizes.begin(), sizes.sizes.end(), effective) ==
                                                sizes.sizes.end())) {
        error = "The requested inference input size is not declared by the model";
        return false;
    }
    return true;
}

void to_json(nlohmann::json& json, const InferenceInputSize& size) {
    json = {{"width", size.width}, {"height", size.height}};
}

void from_json(const nlohmann::json& json, InferenceInputSize& size) {
    json.at("width").get_to(size.width);
    json.at("height").get_to(size.height);
}

}  // namespace cosmo
