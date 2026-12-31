// AI classifier action implementation.
// Consumes data via registered processing queues.

#include "flow/classify/AiClassifier.h"

#include "util/Log.h"

namespace cosmo {

AiClassifier::AiClassifier(const std::string& taskId, ActionNode& action)
    : AiClassifierBase(AlgActionType::AlgActionAiClassify, taskId, action, "AI-CLASSIFIER ",
                       "classify_" + action.atomicCode) {
    batch_count_ = 1;
    LOG_INFO("{}[{} {} {}] Init ", log_tag_, GetTaskId(), GetName(), uuid);
}

void AiClassifier::HandFramesEx(std::vector<AlgDataPtr> alg_datas) {
    auto batch    = PrepareTargetBatch(alg_datas);
    action_status = classifier_->ClassifyMultSub(batch.images, batch.targets, batch.multi_related, true,
                                                 batch.native_buffers);
    batch.MergeResults();

    for (const auto& output : batch.outputs) {
        RecordHistory(output);
        distributor->DistributorData(output);
    }
}

}  // namespace cosmo
