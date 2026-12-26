// SecondaryClassifier — optional gated secondary classifier hook for detector models.

#pragma once

#include <array>
#include <nlohmann/json_fwd.hpp>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "infer/AiCommon.h"

namespace cosmo {

struct SecondaryClassifierConfig {
    bool enabled           = false;
    std::string target     = "secondary";  // "primary" (detection score) | "secondary" (attached scores)
    std::string blend_mode = "linear";     // "linear" | "geometric" | "logit"
    std::string config_path;
    std::string model_path;
    float min_score      = 0.0f;             // primary detection score gate
    float min_attr_score = 0.0f;             // secondary attribute score gate (target == "secondary")
    std::vector<std::string> target_labels;  // empty = match all labels
    float crop_scale = 1.0f;                 // center-preserving ROI scale (>= 1.0)
    std::array<float, 4> crop_margins{0.0f, 0.0f, 0.0f, 0.0f};  // [left, top, right, bottom] fractional
    float blend_min_score  = 0.0f;  // skip blending when stage-1 score < blend_min_score
    float min_output_score = 0.0f;  // target == "primary": drop boxes below this fused score
    std::unordered_map<std::string, float> blend_weights;
    // For attached scores, one eligible label in the closed interval requests a crop.
    // Omission preserves the lower-bound-only gate, including non-probability scores.
    std::optional<float> max_attr_score;
    // Opt in to continuous XYXY coordinates and nearest-even rounding for a context crop.
    std::optional<int> crop_min_side;
};

// Reads optional "secondary_classifier" configuration from a detector config.json.
// Returns std::nullopt with empty error_out when absent or disabled.
// Returns std::nullopt with non-empty error_out when malformed or referenced files are missing.
std::optional<SecondaryClassifierConfig> LoadSecondaryClassifierConfig(const std::string& detector_cfg_path,
                                                                       std::string& error_out);
std::optional<SecondaryClassifierConfig> ParseSecondaryClassifierConfig(const nlohmann::json& doc,
                                                                        const std::string& detector_cfg_path,
                                                                        std::string& error_out);

// Expands a detection ROI according to crop_scale and crop_margins, clamped to [0, img_w] x [0, img_h].
util::Box ExpandSecondaryCropBox(const util::Box& box, int img_w, int img_h,
                                 const SecondaryClassifierConfig& cfg);

// Prefer unrounded detector coordinates when the model specifies a minimum context side.
util::Box SecondaryClassifierCrop(const AiDetectRstEl& detection, int img_w, int img_h,
                                  const SecondaryClassifierConfig& cfg);

// Returns true when a detection satisfies the secondary classifier gating criteria.
bool ShouldRunSecondaryClassifier(const AiDetectRstEl& target, const SecondaryClassifierConfig& cfg);

// Blends stage-2 classifier probabilities into either the primary detection confidence (target == "primary")
// or attached scores in place. Only a fused primary score below min_output_score sets bFilter.
void FuseSecondaryClassifierScores(AiDetectRstEl& target, const std::vector<AiConfidence>& classifier_scores,
                                   const SecondaryClassifierConfig& cfg);

}  // namespace cosmo
