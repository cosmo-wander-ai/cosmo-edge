// AI group-based classifier action implementation.
// Groups targets by area and classifies the composite bounding box.

#include "flow/classify/AiClassifierGroup.h"

#include "flow/common/AlgDataRecord.h"
#include "service/detail/ServiceRegistry.h"
#include "service/system/IConfigReadService.h"
#include "util/Keys.h"
#include "util/Log.h"
#include "util/SafeParse.h"
#include "util/UuidUtil.h"

namespace cosmo {

AiClassifierGroup::AiClassifierGroup(const std::string& taskId, ActionNode& action)
    : AiClassifierBase(AlgActionType::AlgActionAiClassifyGroup, taskId, action, "AI-CLASSIFIER-GROUP ",
                       "classify_" + action.flowActionId) {
    batch_count_ = 2;

    for (auto& el : action.configObject.params) {
        if (key::group::TYPE == el.key.ToString()) {
            auto value = util::ParseInt(el.value);
            if (ValidateClassifyGroupType(value)) {
                params_.group_type = static_cast<AlgClassifyGroupType>(value);
                LOG_INFO("{}[{} {} {}] Init {} Set To {}", log_tag_, GetTaskId(), GetName(), uuid, el.key,
                         el.value);
            }
        } else if (key::group::AREA_TARGET_COUNT == el.key.ToString()) {
            auto value = util::ParseInt(el.value);
            if (value >= 0) {
                params_.group_area_target_count = value;
                LOG_INFO("{}[{} {} {}] Init {} Set To {}", log_tag_, GetTaskId(), GetName(), uuid, el.key,
                         el.value);
            }
        }
    }
    LOG_INFO("{}[{} {} {}] Init ", log_tag_, GetTaskId(), GetName(), uuid);
}

void AiClassifierGroup::SetAssoAreas(std::vector<MsgTaskArea>& areas) {
    for (auto& area : areas) {
        GroupAreaData area_data;
        area_data.area_id   = area.areaId;
        area_data.area_name = area.name;
        SetAssoAreas(area.associatedAreas);
        group_area_datas_.push_back(area_data);
    }
}

// Set areas - clears previous areas and applies a full replacement.
bool AiClassifierGroup::SetArea(const std::string& /*channelId*/, const std::string& /*taskId*/,
                                std::vector<MsgTaskArea>& areas,
                                std::vector<MsgTaskArea>& /*shieldedAreas*/) {
    std::lock_guard<std::shared_mutex> lock(mtx);
    group_area_datas_.clear();
    for (auto& area : areas) {
        GroupAreaData area_data;
        area_data.area_id   = area.areaId;
        area_data.area_name = area.name;
        SetAssoAreas(area.associatedAreas);
        group_area_datas_.push_back(area_data);
    }
    return true;
}

bool AiClassifierGroup::GenGroupEl(AiGroupEl& el) {
    size_t group_area_target_count = static_cast<size_t>(params_.group_area_target_count);
    // Target count does not meet the requirement.
    if (el.srcTargets.size() != group_area_target_count) {
        el.genTarget.bFilter    = true;
        el.genTarget.filterDesc = "Filter By targetCount unequal with param";
        el.genTarget.filterType = AIFilterType::TargetCount;
        return false;
    }

    // Record grouped target track IDs.
    for (auto& src_target : el.srcTargets) {
        el.genTarget.groupTargets.push_back(src_target.trackId);
    }

    // Target count satisfies the requirement; compute bounding box.
    constexpr int kMinCoordSentinel = 99999999;
    int min_x                       = kMinCoordSentinel;
    int min_y                       = kMinCoordSentinel;
    int max_x                       = 0;
    int max_y                       = 0;
    // Find top-left and bottom-right corners.
    for (auto& target : el.srcTargets) {
        if (min_x > target.box.x) {
            min_x = target.box.x;
        }
        if (min_y > target.box.y) {
            min_y = target.box.y;
        }

        if (max_x < target.box.x + target.box.width) {
            max_x = target.box.x + target.box.width;
        }

        if (max_y < target.box.y + target.box.height) {
            max_y = target.box.y + target.box.height;
        }
    }

    if ((min_x < max_x) && (min_y < max_y)) {
        el.genTarget.box.x      = min_x;
        el.genTarget.box.y      = min_y;
        el.genTarget.box.width  = max_x - min_x;
        el.genTarget.box.height = max_y - min_y;
        return true;
    }
    return false;
}

std::vector<AiGroupEl> AiClassifierGroup::GenGroupEmements() {
    std::vector<AiGroupEl> group_targets;
    for (auto& area_data : group_area_datas_) {
        AiGroupEl el;
        // Check if current and previous targets differ.
        auto sorted_new = area_data.targets;
        auto sorted_old = area_data.last_targets;
        std::sort(sorted_new.begin(), sorted_new.end());
        std::sort(sorted_old.begin(), sorted_old.end());
        if (sorted_new != sorted_old) {
            // Targets changed; assign a new group ID.
            area_data.group_id        = group_id_++;
            area_data.group_id_string = util::GenerateUUID();
        }
        area_data.last_targets = area_data.targets;

        // Assign group ID and source targets.
        el.groupId               = area_data.group_id;
        el.groupIdInfo           = area_data.group_id_string;
        el.srcTargets            = area_data.real_targets;
        el.genTarget.trackId     = el.groupId;
        el.genTarget.trackIdInfo = el.groupIdInfo;

        // Set target area information.
        TargetAreaUnit area;
        area.area_id   = area_data.area_id;
        area.area_name = area_data.area_name;
        el.genTarget.areaSign.areas.push_back(area);
        // Generate the composite group target.
        if (GenGroupEl(el)) {
            group_targets.push_back(el);
        }
    }

    return group_targets;
}

// Populate group_area_datas_ with targets from each area.
void AiClassifierGroup::GenAreaSource(DataDetTrackClassifyPtr input) {
    std::shared_lock<std::shared_mutex> lock(mtx);
    for (auto& area_data : group_area_datas_) {
        // Clear targets for each area.
        area_data.targets.clear();
        area_data.real_targets.clear();

        for (auto& target : input->targets) {
            if (target.bFilter) {
                continue;
            }
            if (!target.areaSign.shielded_areas.empty()) {
                continue;
            }
            // Collect targets belonging to this area.
            if (areaIdInAreaUnits(target.areaSign.areas, area_data.area_id)) {
                area_data.targets.push_back(target.trackId);
                area_data.real_targets.push_back(target);
            }
        }
    }
}

util::ErrorEnum AiClassifierGroup::CheckFrame(const AlgData& data) {
    return data.dataType == AlgDataType::TaskDataTrack ? util::ErrorEnum::Success
                                                       : util::ErrorEnum::FlowDataInvalid;
}

void AiClassifierGroup::HandFramesEx(std::vector<AlgDataPtr> alg_datas) {
    std::vector<VideoFramePtr> images;
    std::vector<AiDetectRstEl> targets;
    std::vector<DataDetTrackClassifyPtr> results;
    std::vector<AlgDataPtr> outputs;

    for (const auto& data : alg_datas) {
        const auto input = data->GetTaskResult(AlgDataType::TaskDataTrack);
        if (!input) {
            action_status = util::ErrorEnum::FlowDataInvalid;
            continue;
        }
        auto output           = AlgDataCopy(data);
        output->dataType      = AlgDataType::TaskDataGroupClassify;
        output->bHaveClassify = true;
        auto result           = InitClassificationResult(*data, *output);
        outputs.push_back(std::move(output));
        result->bHaveArea         = input->bHaveArea;
        result->bHaveShieldedArea = input->bHaveShieldedArea;
        GenAreaSource(input);
        result->groupTargets = GenGroupEmements();
        for (const auto& group : result->groupTargets) {
            targets.push_back(group.genTarget);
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
