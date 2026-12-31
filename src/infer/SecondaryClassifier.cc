// SecondaryClassifier — optional gated secondary classifier hook for detector models.

#include "infer/SecondaryClassifier.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <nlohmann/json.hpp>

#include "util/JsonFileUtil.h"

namespace cosmo {
namespace {

    namespace fs = std::filesystem;

    bool IsSafeRelativeFilename(const std::string& name) {
        if (name.empty()) {
            return false;
        }
        const fs::path p(name);
        if (p.is_absolute() || p.has_parent_path()) {
            return false;
        }
        const std::string filename = p.filename().string();
        return !filename.empty() && filename != "." && filename != "..";
    }

    bool ValidProbability(float value) {
        return std::isfinite(value) && value >= 0.0f && value <= 1.0f;
    }

    float BlendScore(float s1, float s2, float weight, const std::string& blend_mode) {
        if (blend_mode == "geometric") {
            const float c1 = std::clamp(s1, 1e-6f, 1.0f);
            const float c2 = std::clamp(s2, 1e-6f, 1.0f);
            return std::clamp(std::pow(c1, 1.0f - weight) * std::pow(c2, weight), 0.0f, 1.0f);
        }
        if (blend_mode == "logit") {
            const float c1          = std::clamp(s1, 1e-4f, 1.0f - 1e-4f);
            const float c2          = std::clamp(s2, 1e-4f, 1.0f - 1e-4f);
            const float l1          = std::log(c1 / (1.0f - c1));
            const float l2          = std::log(c2 / (1.0f - c2));
            const float fused_logit = std::clamp((1.0f - weight) * l1 + weight * l2, -20.0f, 20.0f);
            return std::clamp(1.0f / (1.0f + std::exp(-fused_logit)), 0.0f, 1.0f);
        }
        return std::clamp((1.0f - weight) * s1 + weight * s2, 0.0f, 1.0f);
    }

}  // namespace

std::optional<SecondaryClassifierConfig> LoadSecondaryClassifierConfig(const std::string& detector_cfg_path,
                                                                       std::string& error_out) {
    error_out.clear();
    nlohmann::json doc;
    if (util::JsonFileUtil::ReadJsonFile(detector_cfg_path, doc) != util::ErrorEnum::Success) {
        error_out = "Cannot read detector configuration";
        return std::nullopt;
    }
    return ParseSecondaryClassifierConfig(doc, detector_cfg_path, error_out);
}

std::optional<SecondaryClassifierConfig> ParseSecondaryClassifierConfig(const nlohmann::json& doc,
                                                                        const std::string& detector_cfg_path,
                                                                        std::string& error_out) {
    error_out.clear();
    const auto it = doc.find("secondary_classifier");
    if (it == doc.end() || it->is_null()) {
        return std::nullopt;
    }
    if (!it->is_object()) {
        error_out = "secondary_classifier must be a JSON object";
        return std::nullopt;
    }

    const auto& obj = *it;
    if (obj.contains("enabled")) {
        if (!obj["enabled"].is_boolean()) {
            error_out = "secondary_classifier.enabled must be a boolean";
            return std::nullopt;
        }
        if (!obj["enabled"].get<bool>()) {
            return std::nullopt;
        }
    }

    SecondaryClassifierConfig cfg;
    cfg.enabled = true;

    if ((obj.contains("config_file") && !obj["config_file"].is_string()) ||
        (obj.contains("model_file") && !obj["model_file"].is_string())) {
        error_out = "secondary_classifier config_file/model_file must be strings";
        return std::nullopt;
    }
    const std::string config_file = obj.value("config_file", std::string("secondary_config.cfg"));
    const std::string model_file  = obj.value("model_file", std::string("secondary.cenn"));
    if (!IsSafeRelativeFilename(config_file) || !IsSafeRelativeFilename(model_file)) {
        error_out = "secondary_classifier config_file/model_file must be single-segment filenames";
        return std::nullopt;
    }

    const fs::path base_dir = fs::path(detector_cfg_path).parent_path();
    const fs::path cfg_path = base_dir / config_file;
    const fs::path nn_path  = base_dir / model_file;
    std::error_code ec;
    if (!fs::is_regular_file(cfg_path, ec) || !fs::is_regular_file(nn_path, ec)) {
        error_out = "secondary_classifier files not found in model directory";
        return std::nullopt;
    }
    cfg.config_path = cfg_path.string();
    cfg.model_path  = nn_path.string();

    if (obj.contains("target")) {
        if (!obj["target"].is_string()) {
            error_out = "secondary_classifier.target must be a string";
            return std::nullopt;
        }
        cfg.target = obj["target"].get<std::string>();
        if (cfg.target != "primary" && cfg.target != "secondary") {
            error_out = "secondary_classifier.target must be 'primary' or 'secondary'";
            return std::nullopt;
        }
    }

    if (obj.contains("blend_mode")) {
        if (!obj["blend_mode"].is_string()) {
            error_out = "secondary_classifier.blend_mode must be a string";
            return std::nullopt;
        }
        cfg.blend_mode = obj["blend_mode"].get<std::string>();
        if (cfg.blend_mode != "linear" && cfg.blend_mode != "geometric" && cfg.blend_mode != "logit") {
            error_out = "secondary_classifier.blend_mode must be 'linear', 'geometric', or 'logit'";
            return std::nullopt;
        }
    }

    auto read_prob = [&](const char* key, float& out) -> bool {
        if (!obj.contains(key)) {
            return true;
        }
        if (!obj[key].is_number()) {
            error_out = std::string("secondary_classifier.") + key + " must be numeric";
            return false;
        }
        out = obj[key].get<float>();
        if (!ValidProbability(out)) {
            error_out = std::string("secondary_classifier.") + key + " must be in [0, 1]";
            return false;
        }
        return true;
    };

    if (!read_prob("min_score", cfg.min_score) || !read_prob("min_attr_score", cfg.min_attr_score) ||
        !read_prob("max_attr_score", cfg.max_attr_score) ||
        !read_prob("blend_min_score", cfg.blend_min_score) ||
        !read_prob("min_output_score", cfg.min_output_score)) {
        return std::nullopt;
    }

    if (cfg.min_attr_score > cfg.max_attr_score) {
        error_out = "secondary_classifier.min_attr_score must be <= max_attr_score";
        return std::nullopt;
    }

    if (obj.contains("attr_score_gates")) {
        if (!obj["attr_score_gates"].is_object()) {
            error_out = "secondary_classifier.attr_score_gates must be an object";
            return std::nullopt;
        }
        cfg.attr_score_gates.clear();
        for (const auto& [label, val] : obj["attr_score_gates"].items()) {
            if (!val.is_array() || val.size() != 2 || !val[0].is_number() || !val[1].is_number()) {
                error_out = "secondary_classifier.attr_score_gates values must be [lo, hi] numeric pairs";
                return std::nullopt;
            }
            const float lo = val[0].get<float>();
            const float hi = val[1].get<float>();
            if (!ValidProbability(lo) || !ValidProbability(hi) || lo > hi) {
                error_out = "secondary_classifier.attr_score_gates bounds must satisfy 0 <= lo <= hi <= 1";
                return std::nullopt;
            }
            cfg.attr_score_gates.emplace(label, std::array<float, 2>{lo, hi});
        }
    }

    if (obj.contains("crop_scale")) {
        if (!obj["crop_scale"].is_number()) {
            error_out = "secondary_classifier.crop_scale must be numeric";
            return std::nullopt;
        }
        cfg.crop_scale = obj["crop_scale"].get<float>();
        if (!std::isfinite(cfg.crop_scale) || cfg.crop_scale < 1.0f || cfg.crop_scale > 8.0f) {
            error_out = "secondary_classifier.crop_scale must be in [1.0, 8.0]";
            return std::nullopt;
        }
    }

    if (obj.contains("crop_margins")) {
        if (!obj["crop_margins"].is_array() || obj["crop_margins"].size() != 4) {
            error_out = "secondary_classifier.crop_margins must be a 4-element numeric array";
            return std::nullopt;
        }
        for (size_t k = 0; k < 4; ++k) {
            if (!obj["crop_margins"][k].is_number()) {
                error_out = "secondary_classifier.crop_margins elements must be numeric";
                return std::nullopt;
            }
            const float v = obj["crop_margins"][k].get<float>();
            if (!std::isfinite(v) || v < 0.0f || v > 4.0f) {
                error_out = "secondary_classifier.crop_margins elements must be in [0.0, 4.0]";
                return std::nullopt;
            }
            cfg.crop_margins[k] = v;
        }
    }

    if (obj.contains("target_labels")) {
        if (!obj["target_labels"].is_array()) {
            error_out = "secondary_classifier.target_labels must be an array";
            return std::nullopt;
        }
        cfg.target_labels.clear();
        for (const auto& entry : obj["target_labels"]) {
            if (!entry.is_string() || entry.get<std::string>().empty()) {
                error_out = "secondary_classifier.target_labels entries must be non-empty strings";
                return std::nullopt;
            }
            cfg.target_labels.push_back(entry.get<std::string>());
        }
    }

    if (obj.contains("blend_weights")) {
        if (!obj["blend_weights"].is_object()) {
            error_out = "secondary_classifier.blend_weights must be an object";
            return std::nullopt;
        }
        cfg.blend_weights.clear();
        for (const auto& [label, val] : obj["blend_weights"].items()) {
            if (!val.is_number()) {
                error_out = "secondary_classifier.blend_weights values must be numeric";
                return std::nullopt;
            }
            const float w = val.get<float>();
            if (!ValidProbability(w)) {
                error_out = "secondary_classifier.blend_weights values must be in [0, 1]";
                return std::nullopt;
            }
            cfg.blend_weights.emplace(label, w);
        }
    }

    return cfg;
}

util::Box ExpandSecondaryCropBox(const util::Box& box, int img_w, int img_h,
                                 const SecondaryClassifierConfig& cfg) {
    if (box.width <= 0 || box.height <= 0 || img_w <= 0 || img_h <= 0) {
        return box;
    }
    const float bw = static_cast<float>(box.width);
    const float bh = static_cast<float>(box.height);
    const float cx = static_cast<float>(box.x) + bw * 0.5f;
    const float cy = static_cast<float>(box.y) + bh * 0.5f;

    const float x1 = cx - bw * 0.5f * cfg.crop_scale - bw * cfg.crop_margins[0];
    const float y1 = cy - bh * 0.5f * cfg.crop_scale - bh * cfg.crop_margins[1];
    const float x2 = cx + bw * 0.5f * cfg.crop_scale + bw * cfg.crop_margins[2];
    const float y2 = cy + bh * 0.5f * cfg.crop_scale + bh * cfg.crop_margins[3];

    const int ix1 = std::clamp(static_cast<int>(std::floor(x1)), 0, img_w - 1);
    const int iy1 = std::clamp(static_cast<int>(std::floor(y1)), 0, img_h - 1);
    const int ix2 = std::clamp(static_cast<int>(std::ceil(x2)), ix1 + 1, img_w);
    const int iy2 = std::clamp(static_cast<int>(std::ceil(y2)), iy1 + 1, img_h);
    return util::Box(ix1, iy1, ix2 - ix1, iy2 - iy1);
}

bool ShouldRunSecondaryClassifier(const AiDetectRstEl& target, const SecondaryClassifierConfig& cfg) {
    if (!cfg.enabled) {
        return false;
    }
    if (!std::isfinite(target.confidence.confidence) || target.confidence.confidence < cfg.min_score) {
        return false;
    }
    if (cfg.target == "primary") {
        if (cfg.target_labels.empty()) {
            return true;
        }
        return std::find(cfg.target_labels.begin(), cfg.target_labels.end(), target.confidence.label) !=
               cfg.target_labels.end();
    }
    if (!target.hasJointPersonAttributes) {
        return false;
    }
    for (const auto& score : target.classifyRst) {
        if (score.source != AiAnnotationSource::Classification ||
            score.atomic_code != target.confidence.atomic_code || !std::isfinite(score.confidence)) {
            continue;
        }
        if (!cfg.target_labels.empty() && std::find(cfg.target_labels.begin(), cfg.target_labels.end(),
                                                    score.label) == cfg.target_labels.end()) {
            continue;
        }
        float lo = cfg.min_attr_score;
        float hi = cfg.max_attr_score;
        if (const auto gate_it = cfg.attr_score_gates.find(score.label);
            gate_it != cfg.attr_score_gates.end()) {
            lo = gate_it->second[0];
            hi = gate_it->second[1];
        }
        if (score.confidence >= lo && score.confidence <= hi) {
            return true;
        }
    }
    return false;
}

void FuseSecondaryClassifierScores(AiDetectRstEl& target, const std::vector<AiConfidence>& classifier_scores,
                                   const SecondaryClassifierConfig& cfg) {
    if (!cfg.enabled || classifier_scores.empty()) {
        return;
    }

    std::unordered_map<std::string, float> s2_map;
    s2_map.reserve(classifier_scores.size());
    for (const auto& score : classifier_scores) {
        if (ValidProbability(score.confidence)) {
            s2_map[score.label] = score.confidence;
        }
    }
    if (s2_map.empty()) {
        return;
    }

    if (cfg.target == "primary") {
        if (!ValidProbability(target.confidence.confidence) ||
            target.confidence.confidence < cfg.blend_min_score) {
            return;
        }
        const auto w_it = cfg.blend_weights.find(target.confidence.label);
        if (w_it == cfg.blend_weights.end() || w_it->second <= 0.0f) {
            return;
        }
        const auto s2_it = s2_map.find(target.confidence.label);
        if (s2_it == s2_map.end()) {
            return;
        }
        target.confidence.confidence =
            BlendScore(target.confidence.confidence, s2_it->second, w_it->second, cfg.blend_mode);
        if (target.confidence.confidence < cfg.min_output_score) {
            target.bFilter = true;
        }
        return;
    }

    if (!target.hasJointPersonAttributes) {
        return;
    }

    std::unordered_map<std::string, float> updated_scores;
    for (auto& score : target.classifyRst) {
        if (score.source != AiAnnotationSource::Classification ||
            score.atomic_code != target.confidence.atomic_code || !ValidProbability(score.confidence)) {
            continue;
        }
        if (score.confidence < cfg.blend_min_score) {
            continue;
        }
        const auto w_it = cfg.blend_weights.find(score.label);
        if (w_it == cfg.blend_weights.end() || w_it->second <= 0.0f) {
            continue;
        }
        const auto s2_it = s2_map.find(score.label);
        if (s2_it == s2_map.end()) {
            continue;
        }
        const float fused = BlendScore(score.confidence, s2_it->second, w_it->second, cfg.blend_mode);
        score.confidence  = fused;
        updated_scores[score.label] = fused;
    }

    if (updated_scores.empty()) {
        return;
    }

    for (auto& attr : target.attrRst) {
        if (attr.source != AiAnnotationSource::Classification ||
            attr.atomic_code != target.confidence.atomic_code) {
            continue;
        }
        const auto it = updated_scores.find(attr.label);
        if (it != updated_scores.end()) {
            attr.confidence = it->second;
        }
    }
}

}  // namespace cosmo
