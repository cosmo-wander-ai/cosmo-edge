// AiDetectorUnify — Unified detector model wrapper.

#pragma once

#include <memory>
#include <optional>

#include "infer/AiClassifierUnify.h"
#include "infer/AiCommon.h"
#include "infer/AiComponment.h"
#include "infer/SecondaryClassifier.h"
#include "media/VideoFrame.h"
#include "nn/utils/default_component.h"
#ifdef COSMO_NN_USE_RKNN_BACKEND
#include "platform/RknnDetectorCores.h"
#endif

namespace cosmo {
class AiDetectorUnify {
public:
    AiDetectorUnify(const std::string& atomic_code, const std::string& json_path,
                    const std::string& model_path);
    ~AiDetectorUnify();

    util::ErrorEnum Init();
    util::ErrorEnum Init(std::optional<InferenceInputSize> input_size);
    util::ErrorEnum InitForVideo(std::optional<InferenceInputSize> input_size);

    util::ErrorEnum Detect(const std::vector<VideoFramePtr>& images, std::vector<AiConfidence> conf_thres,
                           std::vector<std::vector<AiDetectRstEl>>& results);
    util::ErrorEnum Detect(const std::vector<VideoFramePtr>& images,
                           const std::vector<media::NativeVideoBufferPtr>& native_buffers,
                           std::vector<AiConfidence> conf_thres,
                           std::vector<std::vector<AiDetectRstEl>>& results);

    std::vector<std::string> GetLabels() {
        return labels_;
    }

    util::ErrorEnum GetMaxBatchSize(size_t& value);

private:
    util::ErrorEnum Forward(const std::vector<VideoFramePtr>& images,
                            const std::vector<media::NativeVideoBufferPtr>& native_buffers,
                            std::vector<std::vector<AiDetectRstEl>>& results);

    size_t max_batch_size_        = 1;
    bool joint_person_attributes_ = false;
    std::string atomic_code_;
    std::string cfg_path_;
    std::string model_path_;
    std::vector<std::string> labels_;
    std::unique_ptr<cosmo::nn::DefaultComponent> detector_;
    std::optional<SecondaryClassifierConfig> secondary_cfg_;
    std::unique_ptr<AiClassifierUnify> secondary_classifier_;
#ifdef COSMO_NN_USE_RKNN_BACKEND
    std::unique_ptr<platform::RknnDetectorSlot> video_slot_;
#endif
};

using AiDetectorUnifyPtr = std::shared_ptr<AiDetectorUnify>;
}  // namespace cosmo
