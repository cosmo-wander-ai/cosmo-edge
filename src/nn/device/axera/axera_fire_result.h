#pragma once

// Experimental metadata-only adapter for the hash-bound fire/smog graph.
// The caller must independently bind the model and same-frame native lease.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <limits>
#include <new>
#include <stdexcept>
#include <utility>
#include <vector>

#include "nn/device/axera/axera_fire_model_binding.h"
#include "nn/device/axera/axera_fire_video_contract.h"
#include "nn/device/axera/detections_v1.h"
#include "nn/utils/net_utils.h"
#include "nn/utils/yolo26_raw_postprocess.h"

namespace cosmo::nn::axera {

enum class FireResultError {
    None,
    InvalidGeometry,
    InvalidContract,
    InvalidPolicy,
    InvalidTensor,
    AllocationFailure
};

struct FireResult {
    FireResultError error{FireResultError::None};
    detections_v1::Error tensor_error{detections_v1::Error::None};
    std::vector<ObjectInfoV1> objects;
};

inline bool ValidFirePolicies(const std::array<fire_binding::ClassPolicy, 2>& policies, float confidence) {
    return policies[0].label == "fire" && policies[1].label == "smog" &&
           (policies[0].enabled || policies[1].enabled) &&
           std::all_of(policies.begin(), policies.end(), [&](const auto& policy) {
               return std::isfinite(policy.threshold) && policy.threshold >= confidence &&
                      policy.threshold <= 1.f;
           });
}

inline void AppendFireDetection(FireResult& result, float cx, float cy, float width, float height,
                                float score, int class_id, const fire_binding::ClassPolicy& policy,
                                FireResultGeometry geometry) {
    const auto input     = FireGeometry(geometry);
    const double scale_x = 1920. / input.content_width;
    const double scale_y = 1080. / input.content_height;
    ObjectInfoV1 object;
    object.x1 = static_cast<float>(std::clamp((cx - width * .5 - input.content_left) * scale_x, 0., 1920.));
    object.x2 = static_cast<float>(std::clamp((cx + width * .5 - input.content_left) * scale_x, 0., 1920.));
    object.y1 = static_cast<float>(std::clamp((cy - height * .5 - input.content_top) * scale_y, 0., 1080.));
    object.y2 = static_cast<float>(std::clamp((cy + height * .5 - input.content_top) * scale_y, 0., 1080.));
    if (!(object.x2 > object.x1 && object.y2 > object.y1))
        return;
    object.infos.push_back({score, class_id, policy.label});
    result.objects.push_back(std::move(object));
}

inline FireResult ConvertFireResult(const detections_v1::Contract& contract,
                                    const detections_v1::TensorView& tensor, int source_width,
                                    int source_height,
                                    const std::array<fire_binding::ClassPolicy, 2>& policies) {
    constexpr auto geometry = FireResultGeometry::kSquare736;
    auto fail = [](FireResultError error, detections_v1::Error tensor_error = detections_v1::Error::None) {
        return FireResult{error, tensor_error, {}};
    };
    if (source_width != 1920 || source_height != 1080)
        return fail(FireResultError::InvalidGeometry);
    if (contract.capacity != FireResultCapacity(geometry) || contract.class_count != 2 ||
        !FireMatchesNms(geometry, contract.confidence, contract.iou))
        return fail(FireResultError::InvalidContract);
    if (!ValidFirePolicies(policies, contract.confidence))
        return fail(FireResultError::InvalidPolicy);
    const auto parsed = detections_v1::Parse(contract, tensor);
    if (parsed.error != detections_v1::Error::None)
        return fail(FireResultError::InvalidTensor, parsed.error);

    try {
        FireResult result;
        result.objects.reserve(parsed.detections.size());
        for (const auto& detection : parsed.detections) {
            const auto& policy = policies[static_cast<std::size_t>(detection.class_id)];
            if (!policy.enabled || detection.score < policy.threshold)
                continue;
            AppendFireDetection(result, detection.cx, detection.cy, detection.width, detection.height,
                                detection.score, detection.class_id, policy, geometry);
        }
        return result;
    } catch (const std::bad_alloc&) {
        return fail(FireResultError::AllocationFailure);
    } catch (const std::length_error&) {
        return fail(FireResultError::AllocationFailure);
    }
}

inline FireResult ConvertFireRawResult(const detections_v1::Contract& contract,
                                       const detections_v1::TensorView& tensor, int source_width,
                                       int source_height,
                                       const std::array<fire_binding::ClassPolicy, 2>& policies,
                                       FireResultGeometry geometry) {
    const auto raw_candidates = FireGeometry(geometry).raw_candidates;
    auto fail = [](FireResultError error) { return FireResult{error, detections_v1::Error::None, {}}; };
    if (source_width != 1920 || source_height != 1080)
        return fail(FireResultError::InvalidGeometry);
    if (!raw_candidates || contract.capacity != FireResultCapacity(geometry) || contract.class_count != 2 ||
        !FireMatchesNms(geometry, contract.confidence, contract.iou))
        return fail(FireResultError::InvalidContract);
    if (!ValidFirePolicies(policies, contract.confidence))
        return fail(FireResultError::InvalidPolicy);
    if (!tensor.data || tensor.rank != 3 || !tensor.float32 || !tensor.packed ||
        tensor.dimensions != FireOutputShape(geometry) ||
        tensor.byte_length != 6 * raw_candidates * sizeof(float) ||
        reinterpret_cast<std::uintptr_t>(tensor.data) % alignof(float) != 0)
        return fail(FireResultError::InvalidTensor);

    std::array<float, 2> thresholds{};
    for (std::size_t i = 0; i < thresholds.size(); ++i)
        thresholds[i] = policies[i].enabled ? policies[i].threshold : std::numeric_limits<float>::infinity();
    try {
        const auto detections =
            DecodeYolo26RawHead(static_cast<const float*>(tensor.data), raw_candidates, 6,
                                contract.confidence, contract.iou, contract.capacity, thresholds.data());
        FireResult result;
        result.objects.reserve(detections.size());
        for (const auto& detection : detections) {
            AppendFireDetection(result, detection.cx, detection.cy, detection.width, detection.height,
                                detection.confidence, detection.class_id, policies[detection.class_id],
                                geometry);
        }
        return result;
    } catch (const std::bad_alloc&) {
        return fail(FireResultError::AllocationFailure);
    } catch (const std::length_error&) {
        return fail(FireResultError::AllocationFailure);
    }
}

}  // namespace cosmo::nn::axera
