// AI area-based classifier action implementation.
// Classifies targets within configured detection areas.

#include "flow/classify/AiClassifierArea.h"

#include "flow/common/AlgDataRecord.h"
#include "service/detail/ServiceRegistry.h"
#include "service/system/IConfigReadService.h"
#include "util/Keys.h"
#include "util/Log.h"
#include "util/SafeParse.h"

namespace cosmo {

AiClassifierArea::AiClassifierArea(const std::string& taskId, ActionNode& action)
    : AiClassifierBase(AlgActionType::AlgActionAiClassifyArea, taskId, action, "AI-CLASSIFIER-AREA ",
                       "classify_" + action.flowActionId) {
    batch_count_ = 1;
    for (auto& el : action.configObject.params) {
        if (key::INPUT_AREA_TYPE == el.key.ToString()) {
            auto value = util::ParseInt(el.value);
            if (IsValidInputAreaType(value)) {
                params_.input_area_type = static_cast<MsgInputAreaType>(util::ParseInt(el.value));
                LOG_INFO("{}[{} {} {}] Set {} To {} ", log_tag_, GetTaskId(), GetName(), uuid, el.key,
                         el.value);
            } else {
                LOG_WARN("{}[{} {} {}] Set {} To {} Failed", log_tag_, GetTaskId(), GetName(), uuid, el.key,
                         el.value);
            }
        }
    }
    LOG_INFO("{}[{} {} {}] Init ", log_tag_, GetTaskId(), GetName(), uuid);
}

// Set areas - clears previous areas and applies a full replacement.
bool AiClassifierArea::SetArea(const std::string& /*channelId*/, const std::string& /*taskId*/,
                               std::vector<MsgTaskArea>& areas, std::vector<MsgTaskArea>& /*shieldedAreas*/) {
    std::lock_guard<std::shared_mutex> lock(mtx);
    task_areas_ = areas;
    return true;
}

std::vector<MsgTaskArea> AiClassifierArea::GetAssoAreas(std::vector<MsgTaskArea> areas) {
    std::vector<MsgTaskArea> asso_area = areas;
    for (auto& area : areas) {
        if (area.bHaveAssoArea) {
            auto asso_unit = GetAssoAreas(area.associatedAreas);
            asso_area.insert(asso_area.end(), asso_unit.begin(), asso_unit.end());
        }
    }
    return asso_area;
}

std::vector<MsgTaskArea> AiClassifierArea::GetAreas() {
    std::vector<MsgTaskArea> ret_areas;
    std::shared_lock<std::shared_mutex> lock(mtx);
    if (MsgInputAreaType::Main == params_.input_area_type) {
        ret_areas = task_areas_;
        return ret_areas;
    } else {
        for (auto& area : task_areas_) {
            if (area.bHaveAssoArea) {
                auto asso_area_unit = GetAssoAreas(area.associatedAreas);
                ret_areas.insert(ret_areas.end(), asso_area_unit.begin(), asso_area_unit.end());
            }
        }

        if (MsgInputAreaType::All == params_.input_area_type) {
            ret_areas.insert(ret_areas.end(), task_areas_.begin(), task_areas_.end());
        }
    }

    return ret_areas;
}

std::vector<AiDetectRstEl> AiClassifierArea::GenTargets() {
    std::vector<AiDetectRstEl> targets;
    auto areas = GetAreas();
    for (auto& area : areas) {
        AiDetectRstEl target;
        target.box.x      = static_cast<int>(width_ * area.pointBox.x);
        target.box.y      = static_cast<int>(height_ * area.pointBox.y);
        target.box.width  = static_cast<int>(width_ * area.pointBox.width);
        target.box.height = static_cast<int>(height_ * area.pointBox.height);

        TargetAreaUnit area_unit;
        area_unit.area_id   = area.areaId;
        area_unit.area_name = area.name;
        target.areaSign.areas.push_back(area_unit);

        targets.push_back(target);
    }

    return targets;
}

util::ErrorEnum AiClassifierArea::CheckFrame(const AlgData& data) {
    if (!data.chanDataDec.frame) {
        return util::ErrorEnum::FlowDataInvalid;
    }
    width_  = data.chanDataDec.frame->GetWidth();
    height_ = data.chanDataDec.frame->GetHeight();
    return util::ErrorEnum::Success;
}

void AiClassifierArea::HandFramesEx(std::vector<AlgDataPtr> alg_datas) {
    std::vector<VideoFramePtr> images;
    std::vector<AiDetectRstEl> targets;
    std::vector<DataDetTrackClassifyPtr> results;
    std::vector<AlgDataPtr> outputs;

    for (const auto& data : alg_datas) {
        auto output           = AlgDataCopy(data);
        output->dataType      = AlgDataType::TaskDataClassify;
        output->bHaveClassify = true;
        auto result           = InitClassificationResult(*data, *output);
        outputs.push_back(std::move(output));
        result->bHaveArea         = true;
        result->bHaveShieldedArea = false;
        for (auto& target : GenTargets()) {
            targets.push_back(std::move(target));
            images.push_back(data->chanDataDec.frame);
            results.push_back(result);
            if (images.size() == batch_count_) {
                FlushGeneratedTargets(images, targets, results);
            }
        }
    }

    FlushGeneratedTargets(images, targets, results);
    for (const auto& output : outputs) {
        RecordHistory(output);
        distributor->DistributorData(output);
    }
}

}  // namespace cosmo
