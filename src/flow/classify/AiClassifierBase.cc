// AI classifier action base class implementation.

#include "flow/classify/AiClassifierBase.h"

#include "flow/common/AlgDataRecord.h"
#include "flow/common/FlowTaskUtil.h"
#include "service/detail/ServiceRegistry.h"
#include "service/model/IModelPathMapping.h"
#include "service/system/IConfigReadService.h"
#include "util/Log.h"
#include "util/UuidUtil.h"

namespace cosmo {

AiClassifierBase::AiClassifierBase(AlgActionType actionType, const std::string& taskId, ActionNode& action,
                                   const std::string& logTag, const std::string& overviewRecordKey)
    : AlgActionBase(actionType, action, "", taskId),
      log_tag_(logTag),
      alg_code_(action.atomicCode),
      overview_rec_inst_(taskId, overviewRecordKey) {
    action_status = util::ErrorEnum::ActionReady;
    uuid          = util::GenerateUUID();
}

AiClassifierBase::~AiClassifierBase() {
    LOG_INFO("{}[{} {} {}] Stop", log_tag_, GetTaskId(), GetName(), uuid);
    Stop();
    if (classifier_) {
        classifier_.reset();
        classifier_ = nullptr;
    }
    LOG_INFO("{}[{} {} {}] Delete", log_tag_, GetTaskId(), GetName(), uuid);
}

bool AiClassifierBase::AiSdkInit() {
    // Return early if SDK is already initialized.
    if (classifier_) {
        LOG_INFO("{}[{} {} {}] Sdk Have Init", log_tag_, GetTaskId(), GetName(), uuid);
        return true;
    }

    std::string cfg_path   = "";
    std::string model_path = "";
    auto cfg_ret = service::ServiceRegistry::Instance().Get<service::IModelPathMapping>().GetModelCfg(
        alg_code_, cfg_path, model_path);
    if (!cfg_ret) {
        LOG_WARN("{}Get Model Configure Failed. AlgCode:{} code:{}", log_tag_, alg_code_, cfg_ret);
        return false;
    }
    LOG_INFO("{}cfgPath:{}, modelPath:{}", log_tag_, cfg_path, model_path);
    classifier_ = std::make_shared<AiClassifierUnify>(alg_code_, cfg_path, model_path);
    auto ai_ret = classifier_->Init();
    if (util::ErrorEnum::Success != ai_ret) {
        classifier_.reset();
        classifier_   = nullptr;
        action_status = ai_ret;
        LOG_WARN("{}[{} {} {}] Sdk Init Failed code:{}", log_tag_, GetTaskId(), GetName(), uuid, ai_ret);
        return false;
    }
    action_status = util::ErrorEnum::AI_INST_CREATED;
    LOG_INFO("{}[{} {} {}] Init Sdk", log_tag_, GetTaskId(), GetName(), uuid);
    return true;
}

bool AiClassifierBase::CheckDataAvailable(const AlgDataPtr& data) {
    if (!data || !classifier_) {
        if (++invalid_frame_cnt % 100 == 0) {
            LOG_WARN("{}[{} {} {}] Filter {} Frames", log_tag_, GetTaskId(), GetName(), uuid,
                     invalid_frame_cnt);
        }
        if (!data) {
            action_status = util::ErrorEnum::FlowDataInvalid;
            return false;
        }
        action_status = util::ErrorEnum::AI_INST_NOTCREATED;
        if (!AiSdkInit()) {
            return false;
        }
    }
    const auto status = CheckFrame(*data);
    if (status == util::ErrorEnum::Success) {
        return true;
    }
    if (status == util::ErrorEnum::FlowDataInvalid && ++invalid_frame_cnt % 100 == 0) {
        LOG_WARN("{}[{} {} {}] Filter {} Frames dataType:{}", log_tag_, GetTaskId(), GetName(), uuid,
                 invalid_frame_cnt, data->dataType);
    }
    action_status = status;
    return false;
}

util::ErrorEnum AiClassifierBase::CheckFrame(const AlgData& data) {
    if (!data.chanDataDec.frame || !data.chanDataDec.frame->Active()) {
        return util::ErrorEnum::FrameDataInvalid;
    }

    switch (data.dataType) {
        case AlgDataType::ChannelDataDec:
        case AlgDataType::ChannelDataDetect:
        case AlgDataType::TaskDataTrack:
        case AlgDataType::TaskDataPersonFace:
        case AlgDataType::TaskDataClassify:
        case AlgDataType::TaskDataLandmark:
            return util::ErrorEnum::Success;
        default:
            return util::ErrorEnum::FlowDataInvalid;
    }
}

DataDetTrackClassifyPtr AiClassifierBase::InitClassificationResult(const AlgData& data,
                                                                   AlgData& output) const {
    auto result = std::make_shared<DataDetTrackClassify>();
    output.SetTaskResult(AlgDataType::TaskDataClassify, result);
    if (const auto& detection = data.chanDataDetect.detRet) {
        result->frameIndex        = detection->frameIndex;
        result->streamIndex       = detection->streamIndex;
        result->timestamp         = detection->timestamp;
        result->picWidth          = detection->picWidth;
        result->picHeight         = detection->picHeight;
        result->bHaveArea         = detection->bHaveArea;
        result->bHaveShieldedArea = detection->bHaveShieldedArea;
    } else if (data.chanDataDec.frame && action_type != AlgActionType::AlgActionAiClassifyGroup) {
        const auto& frame   = data.chanDataDec.frame;
        result->frameIndex  = frame->GetFrameIndex();
        result->streamIndex = frame->GetStreamIndex();
        result->timestamp   = frame->GetTimestamp();
        result->picWidth    = frame->GetWidth();
        result->picHeight   = frame->GetHeight();
    }
    return result;
}

namespace {
    DataDetTrackClassifyPtr ClassificationInput(const AlgData& data) {
        switch (data.dataType) {
            case AlgDataType::ChannelDataDetect:
                return data.chanDataDetect.detRet;
            case AlgDataType::TaskDataClassify:
            case AlgDataType::TaskDataLandmark:
                return data.GetTaskResult(data.dataType);
            default:
                return data.GetTaskResult(AlgDataType::TaskDataTrack);
        }
    }
}  // namespace

AiClassifierBase::TargetBatch AiClassifierBase::PrepareTargetBatch(const std::vector<AlgDataPtr>& frames) {
    TargetBatch batch;
    const bool has_upstream = FlowHasUpstreamTargetSource(action_alg, action_node.flowActionId);
    const bool attributes   = action_type == AlgActionType::AlgActionAiClassifyAttr;
    for (const auto& data : frames) {
        auto output = AlgDataCopy(data);
        if (!attributes) {
            output->dataType      = AlgDataType::TaskDataClassify;
            output->bHaveClassify = true;
        }
        auto result = InitClassificationResult(*data, *output);
        batch.outputs.push_back(std::move(output));

        const auto input = ClassificationInput(*data);
        if (input) {
            result->bHaveArea         = input->bHaveArea;
            result->bHaveShieldedArea = input->bHaveShieldedArea;
        } else if (has_upstream) {
            continue;
        }

        batch.multi_related = input && input->targetHaveMultRelated;
        std::vector<AiDetectRstEl> pending;
        if (!has_upstream && (!input || input->targets.empty())) {
            std::vector<MsgTaskArea> areas;
            {
                std::shared_lock<std::shared_mutex> lock(mtx);
                areas = task_area_.areas;
            }
            pending           = BuildAreaFallbackTargets(areas, result->picWidth, result->picHeight);
            result->bHaveArea = !pending.empty();
        } else if (input) {
            for (const auto& target : input->targets) {
                const bool outside = input->bHaveArea && (!target.areaSign.shielded_areas.empty() ||
                                                          target.areaSign.areas.empty());
                if (!target.bForceClassify && (target.bFilter || outside)) {
                    result->targets.push_back(target);
                } else {
                    pending.push_back(target);
                }
            }
        }

        if (pending.empty()) {
            continue;
        }
        batch.targets.push_back(std::move(pending));
        batch.images.push_back(data->chanDataDec.frame);
        if (!attributes) {
            batch.native_buffers.push_back(data->chanDataDec.native_buffer);
        }
        batch.results.push_back(std::move(result));
    }
    return batch;
}

void AiClassifierBase::TargetBatch::MergeResults() {
    for (size_t i = 0; i < targets.size(); ++i) {
        auto& output = results[i]->targets;
        output.insert(output.end(), targets[i].begin(), targets[i].end());
    }
}

void AiClassifierBase::FlushGeneratedTargets(std::vector<VideoFramePtr>& images,
                                             std::vector<AiDetectRstEl>& targets,
                                             std::vector<DataDetTrackClassifyPtr>& results) {
    if (images.empty()) {
        return;
    }
    action_status = classifier_->Classify(images, targets);
    for (size_t i = 0; i < targets.size(); ++i) {
        results[i]->targets.push_back(std::move(targets[i]));
    }
    images.clear();
    targets.clear();
    results.clear();
}

void AiClassifierBase::RecordHistory(AlgDataPtr dataPtr) {
    if (!dataPtr)
        return;
    auto classify_result = dataPtr->GetTaskResult(AlgDataType::TaskDataClassify);
    if (!classify_result)
        return;

    std::lock_guard<std::shared_mutex> lock(mtx);
    historys_.push_back(*classify_result);
    if (classify_result->timestamp - historys_.front().timestamp > media::kVideoInfoMaxDuration) {
        historys_.pop_front();
    }

    overview_rec_inst_.OverviewRecordFrame(classify_result);
}

MsgOverviewMem AiClassifierBase::GetOverviewInfo(const std::string& /*channelId*/,
                                                 const std::string& /*taskId*/, int64_t streamIndex,
                                                 int64_t from, int64_t to) {
    return overview_rec_inst_.GetOverviewInfo(streamIndex, from, to);
}

bool AiClassifierBase::SetArea(const std::string& /*channelId*/, const std::string& taskId,
                               std::vector<MsgTaskArea>& areas, std::vector<MsgTaskArea>& shieldedAreas) {
    std::lock_guard<std::shared_mutex> lock(mtx);
    for (auto& area : areas) {
        AreaToLocalBox(area);
    }
    task_area_.taskId        = taskId;
    task_area_.areas         = areas;
    task_area_.shieldedAreas = shieldedAreas;
    return true;
}

std::vector<DataDetTrackClassify> AiClassifierBase::GetHistory(const std::string& /*channelId*/,
                                                               const std::string& /*taskId*/, int64_t from,
                                                               int64_t ts, int64_t to) {
    std::vector<DataDetTrackClassify> rst;
    std::shared_lock<std::shared_mutex> lock(mtx);
    bool is_start = false;

    for (auto& history_el : historys_) {
        auto timestamp_diff = (ts == 0) ? 0 : abs(ts - history_el.timestamp);
        // Used for alert retrieval; the start frame (I-frame) may not exist exactly.
        if ((from <= history_el.frameIndex) && (timestamp_diff < media::kTimestampDiff)) {
            is_start = true;
        }
        if (is_start) {
            history_el.dataType = AlgDataType::TaskDataClassify;
            rst.push_back(history_el);
            if (to <= history_el.frameIndex)  // End frame may not exist exactly
            {
                break;
            }
        }
    }

    return rst;
}

void AiClassifierBase::SetProcQueSize() {
    size_t que_max_size  = 64;
    size_t que_size_base = 10;
    auto que_in_fps      = data_queue->GetInFps();
    if (que_in_fps <= 5.5f) {
        que_max_size = que_size_base * 2 * media::kQueueSizeCoefficient;
    } else if (que_in_fps <= 10.5f) {
        que_max_size = que_size_base * 5 * media::kQueueSizeCoefficient;
    } else {
        que_max_size = que_size_base * 10 * media::kQueueSizeCoefficient;
    }

    data_queue->SetMaxSize(que_max_size);
}

void AiClassifierBase::run() {
    while (running) {
        if (data_queue->RestSize() >= batch_count_) {
            auto input_fps_val = input_fps_calc.FpsWithFrame();
            handle_frame_cnt.store(input_fps_val.first, std::memory_order_relaxed);
            in_fps.store(input_fps_val.second, std::memory_order_relaxed);
            SetProcQueSize();

            std::vector<AlgDataPtr> alg_datas;
            for (size_t i = 0; i < batch_count_; i++) {
                auto dec_data = data_queue->Pop();
                if (CheckDataAvailable(dec_data)) {
                    alg_datas.push_back(dec_data);
                }
            }

            if (!alg_datas.empty()) {
                if (service::ServiceRegistry::Instance().Get<service::IConfigReadService>().GetActionSwitch(
                        GetActionId())) {
                    duration_stat.BeginSample();
                    HandFramesEx(alg_datas);
                    duration_stat.EndSample();
                }
            }

        } else {
            data_queue->WaitForData(10);
        }
    }

    LOG_INFO("{}[{} {} {}] THREAD [{}] Stop ", log_tag_, GetTaskId(), GetName(), uuid, Name());
}

}  // namespace cosmo
