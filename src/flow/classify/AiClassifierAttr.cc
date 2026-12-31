// AI attribute classifier action implementation.
// Performs attribute classification on detected targets via registered queues.

#include "flow/classify/AiClassifierAttr.h"

#include "util/Log.h"

namespace cosmo {

AiClassifierAttr::AiClassifierAttr(const std::string& taskId, ActionNode& action)
    : AiClassifierBase(AlgActionType::AlgActionAiClassifyAttr, taskId, action, "AI-CLASSIFIER-ATTR ",
                       "attribute_" + action.atomicCode) {
    batch_count_ = 2;
    LOG_INFO("{}[{} {} {}] Init ", log_tag_, GetTaskId(), GetName(), uuid);
}

void AiClassifierAttr::HandFramesEx(std::vector<AlgDataPtr> alg_datas) {
    auto batch    = PrepareTargetBatch(alg_datas);
    action_status = classifier_->Classify(batch.images, batch.targets);
    batch.MergeResults();
    for (const auto& result : batch.results) {
        if (classifier_->GetAttributeCategory(result->targets) != util::ErrorEnum::Success) {
            LOG_WARN("{}[{} {} {}] GetAttributeCategory Failed", log_tag_, GetTaskId(), GetName(), uuid);
        }
    }

    // Attribute classification also updates the original input slot.
    for (const auto& output : batch.outputs) {
        const auto result = output->GetTaskResult(AlgDataType::TaskDataClassify);
        if (output->dataType == AlgDataType::ChannelDataDetect) {
            output->chanDataDetect.detRet = result;
        } else if (output->dataType == AlgDataType::TaskDataLandmark) {
            output->SetTaskResult(AlgDataType::TaskDataLandmark, result);
        } else if (output->dataType != AlgDataType::TaskDataClassify) {
            output->SetTaskResult(AlgDataType::TaskDataTrack, result);
        }
        RecordHistory(output);
        distributor->DistributorData(output);
    }
}

}  // namespace cosmo
