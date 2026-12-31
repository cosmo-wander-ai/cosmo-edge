// TaskAlarmEventBuilder.cc — Alarm event construction and dispatch.
// Refactored from a single 208-line FillAlarmData() into focused helpers:
// ShouldFilterTargetAlarm() — per-target filtering within an area batch
// BuildBaseEventData()  — base event field population
// AttachAlarmMedia()    — recording + picture attachment
// FillEventProperty()   — property type dispatch
// DispatchAlarmEvent()  — WebSocket/HTTP/linkage push

#include <algorithm>
#include <filesystem>
#include <unordered_set>

#include "flow/alarm/AlarmBatch.h"
#include "flow/alarm/AlarmVisualState.h"
#include "flow/alarm/TaskAlarm.h"
#include "flow/alarm/TaskAlarmInternalTypes.h"
#include "service/ai/IVisualDecisionService.h"
#include "service/detail/ServiceRegistry.h"
#include "service/event/IAlarmRecordService.h"
#include "service/event/IEventNotifier.h"
#include "service/event/LayaReviewStore.h"
#include "service/infra/ILinkageService.h"
#include "service/system/IConfigReadService.h"
#include "util/JsonStructUtil.h"
#include "util/Log.h"
#include "util/PathUtil.h"
#include "util/TimeUtil.h"
#include "util/UuidUtil.h"

namespace chrono = std::chrono;

static constexpr const char* kTag = "TaskAlarm ";

namespace cosmo {

// Target-level filtering remains independent inside a batch.
bool TaskAlarm::ShouldFilterTargetAlarm(const AlgDataPtr& algData, const DataAlarmUnit& alarmUnit,
                                        AlarmIdData& idData, MsgRecAlarm& recAlarmData,
                                        bool withinTargetInterval, TaskAlarmSuppression* stagedSuppression) {
    if (!service::VisualRunsActive(alarm::VisualRuns(alarmUnit)))
        return true;
    auto recordFilter = [&] {
        if (!stagedSuppression)
            m_overviewRecInst.OverviewRecordFrame(recAlarmData);
    };
    // Per-target alarm count limit (only for tracked targets)
    if ((alarmUnit.trackId >= 0) && (m_param.targetAlarmCount > 0) &&
        (idData.alarmCount >= m_param.targetAlarmCount)) {
        idData.alarmCount += 1;
        recAlarmData.filterTargetAlarmCount = true;
        recordFilter();
        return true;
    }

    if (withinTargetInterval) {
        recAlarmData.filterTargetAlarmInterval = true;
        recordFilter();
        return true;
    }

    // Position-based suppression
    TaskAlarmSuppression* suppression = stagedSuppression ? stagedSuppression : this;
    if (!suppression->CheckReportAlarm(alarmUnit.box, m_param.restrainSwitch, m_param.overlapRate,
                                       m_param.restrainTime * 3600)) {
        recAlarmData.filterPosition = true;
        recordFilter();
        return true;
    }

    // Observation never returns or mutates an alarm decision.
    if (!IsTypedAlarmProvider() && !alarmUnit.bLlmPrejudged &&
        alarmUnit.reportType == OnEventsReportType::Trigger) {
        ObserveLayaShadow(alarmUnit, algData->chanDataDec.frame);
    }

    // LLM review (trigger-type events only)
    if (!IsTypedAlarmProvider() && m_param.enableLlmReview && !alarmUnit.bLlmPrejudged &&
        alarmUnit.reportType == OnEventsReportType::Trigger) {
        if (!LlmReviewAlarm(alarmUnit, algData->chanDataDec.frame)) {
            LOG_INFO("{}[{}] trackId:{} Alarm Filter By LLM Review", kTag, task_id, alarmUnit.trackId);
            recAlarmData.filterLlmReview = true;
            recordFilter();
            return true;
        }
    }

    return false;
}

// ---------------------------------------------------------------------------
// BuildBaseEventData — populate common event fields
// ---------------------------------------------------------------------------
CMsgOnEventsReq TaskAlarm::BuildBaseEventData(const AlgDataPtr& algData, const DataAlarmUnit& alarmUnit) {
    CMsgOnEventsReq eventData;

    eventData.messageId      = util::GenerateUUID();
    eventData.recordId       = alarmUnit.strTrackId;
    eventData.taskId         = m_param.taskId.empty() ? task_id : m_param.taskId;
    eventData.videoChannelId = m_param.videoChannelId.empty() ? GetChannel() : m_param.videoChannelId;
    eventData.channelName    = GetChannelName();
    eventData.areaId         = alarmUnit.areaId;
    eventData.algorithmId    = GetAlgId();
    eventData.algorithmCode  = GetAlgId();
    eventData.algorithmName  = GetAlgName();
    eventData.areaName       = alarmUnit.areaName;

    if (algData->chanDataDec.frame) {
        if (algData->chanDataDec.reportTimeStamp) {
            eventData.timestamp  = std::to_string(algData->chanDataDec.reportTimeStamp);
            eventData.itimestamp = algData->chanDataDec.reportTimeStamp;
        } else {
            eventData.timestamp  = std::to_string(algData->chanDataDec.frame->GetTimestamp());
            eventData.itimestamp = algData->chanDataDec.frame->GetTimestamp();
        }
    } else {
        eventData.timestamp  = std::to_string(util::GetMilliseconds());
        eventData.itimestamp = util::GetMilliseconds();
    }

    return eventData;
}

// ---------------------------------------------------------------------------
// AttachAlarmMedia — recording trigger + alarm picture
// ---------------------------------------------------------------------------
void TaskAlarm::AttachAlarmMedia(CMsgOnEventsReq& eventData, const AlgDataPtr& algData,
                                 DataAlarmUnit& alarmUnit) {
    if (!algData->chanDataDec.frame) {
        return;
    }

    if ((OnEventsPropertyType::None == m_propertyType) ||
        (OnEventsPropertyType::PersonCount == m_propertyType) ||
        ((OnEventsReportType::Trigger == alarmUnit.reportType) && (m_param.triggerEventRecordType)) ||
        ((OnEventsReportType::Realtime == alarmUnit.reportType) && (m_param.realtimeEventRecordType))) {
        auto jsonFile          = RecordVideoJson(eventData);
        int64_t frameSeq       = algData->chanDataDec.frame->GetFrameIndex();
        int64_t streamIndex    = algData->chanDataDec.frame->GetStreamIndex();
        int64_t frameTimestamp = algData->chanDataDec.frame->GetTimestamp();

        if (service::ServiceRegistry::Instance()
                .Get<service::IConfigReadService>()
                .GetAlarmVideoDuration()
                .bopen) {
            eventData.video =
                RecordMp4(alarmUnit.trackId, eventData.messageId, frameSeq, streamIndex, frameTimestamp,
                          eventData.videostructured, jsonFile, alarmUnit.retroDirect, eventData.overviewFile);
        }
    }

    // Attach alarm picture (skip for count-type alarms)
    if (!((OnEventsPropertyType::CountNumber == m_propertyType) ||
          (OnEventsPropertyType::People == m_propertyType) ||
          (OnEventsPropertyType::Car == m_propertyType))) {
        HandPicture(eventData, algData, alarmUnit);
    }
}

// ---------------------------------------------------------------------------
// FillEventProperty — dispatch property population by type
// ---------------------------------------------------------------------------
void TaskAlarm::FillEventProperty(CMsgOnEventsReq& eventData, AlgDataPtr& algData, DataAlarmUnit& alarmUnit,
                                  AlarmIdData& idData) {
    if (OnEventsPropertyType::Face == m_propertyType) {
        eventData.bHaveProperty = true;
        HandFace(eventData, algData, alarmUnit);
    } else if (OnEventsPropertyType::CountNumber == m_propertyType) {
        eventData.bHaveProperty        = true;
        eventData.property.type        = OnEventsPropertyType::CountNumber;
        eventData.property.countNumber = alarmUnit.boxs.size();
        if (alarmUnit.statusChange) {
            HandPicture(eventData, algData, alarmUnit);
        }
    } else if (OnEventsPropertyType::People == m_propertyType) {
        eventData.bHaveProperty               = true;
        eventData.property.type               = m_propertyType;
        eventData.property.people.enterNumber = alarmUnit.passFlowData.enterNumber;
        eventData.property.people.leaveNumber = alarmUnit.passFlowData.leaveNumber;
        eventData.property.people.leaveOrgNum = alarmUnit.passFlowData.leaveOrgNum;
        eventData.property.people.enterOrgNum = alarmUnit.passFlowData.enterOrgNum;
        eventData.property.people.time        = alarmUnit.passFlowData.time;
    } else if (OnEventsPropertyType::Car == m_propertyType) {
        eventData.bHaveProperty            = true;
        eventData.property.type            = m_propertyType;
        eventData.property.car.enterNumber = alarmUnit.passFlowData.enterNumber;
        eventData.property.car.leaveNumber = alarmUnit.passFlowData.leaveNumber;
        eventData.property.car.leaveOrgNum = alarmUnit.passFlowData.leaveOrgNum;
        eventData.property.car.enterOrgNum = alarmUnit.passFlowData.enterOrgNum;
        eventData.property.car.time        = alarmUnit.passFlowData.time;
    } else if (OnEventsPropertyType::PersonCount == m_propertyType) {
        eventData.bHaveProperty        = true;
        eventData.property.type        = m_propertyType;
        eventData.property.personCount = alarmUnit.boxs.size();
    } else if (OnEventsPropertyType::BodyFeature == m_propertyType) {
        eventData.bHaveProperty = true;
        HandBodyFeature(eventData, algData, alarmUnit, idData);
    } else if (OnEventsPropertyType::MachineMaterial == m_propertyType) {
        eventData.bHaveProperty = true;
        eventData.property.type = m_propertyType;
        if (IsValidFilterStatus(static_cast<int>(alarmUnit.filterStatus))) {
            eventData.property.machineMaterial.runningStatus =
                std::to_string(static_cast<int>(alarmUnit.filterStatus));
        }
        eventData.property.machineMaterial.groupId      = alarmUnit.matchInfo.group_id;
        eventData.property.machineMaterial.groupName    = alarmUnit.matchInfo.group_name;
        eventData.property.machineMaterial.matchId      = alarmUnit.matchInfo.match_id;
        eventData.property.machineMaterial.matchDegree  = alarmUnit.matchInfo.match_degree;
        eventData.property.machineMaterial.baseImageUrl = alarmUnit.matchInfo.base_image_url;
    } else if (OnEventsPropertyType::WorkClothesRecognition == m_propertyType) {
        eventData.bHaveProperty                                = true;
        eventData.property.type                                = m_propertyType;
        eventData.property.workClothesRecognition.groupId      = alarmUnit.matchInfo.group_id;
        eventData.property.workClothesRecognition.groupName    = alarmUnit.matchInfo.group_name;
        eventData.property.workClothesRecognition.matchId      = alarmUnit.matchInfo.match_id;
        eventData.property.workClothesRecognition.matchDegree  = alarmUnit.matchInfo.match_degree;
        eventData.property.workClothesRecognition.baseImageUrl = alarmUnit.matchInfo.base_image_url;
    } else if (OnEventsPropertyType::Vehicle == m_propertyType) {
        eventData.bHaveProperty = true;
        eventData.property.type = m_propertyType;

        for (auto attrRst : alarmUnit.attrRsts) {
            CMsgAiAttr attr;
            attr.atomicCode = attrRst.atomic_code;
            attr.label      = attrRst.label;
            attr.category   = attrRst.category;
            attr.confidence = attrRst.confidence;
            eventData.property.vehicle.attrs.push_back(attr);
        }

        eventData.property.vehicle.vehicleColor =
            std::to_string(static_cast<int>(GBVehicleColor(alarmUnit.attrRsts)));
        eventData.property.vehicle.vehicleClass = GBVehicleType(alarmUnit.attrRsts);
        eventData.property.vehicle.orientation =
            std::to_string(static_cast<int>(GBVehicleDirection(alarmUnit.attrRsts)));
        eventData.property.vehicle.plateSrc = alarmUnit.ocrString;
        size_t wordSize                     = 0;
        if (!ValidatePlate(alarmUnit.ocrString, eventData.property.vehicle.plate, wordSize)) {
            eventData.property.vehicle.plate = alarmUnit.ocrString;
        }

        HandBodyPicture(eventData, alarmUnit, idData);
        LOG_INFO("plateSrc:{} plate:{} plateSize:{} wordSize:{}", eventData.property.vehicle.plateSrc,
                 eventData.property.vehicle.plate, eventData.property.vehicle.plate.size(), wordSize);
    }

    if (VideoFrameValid(alarmUnit.baseFrame)) {
        eventData.bHaveProperty = true;
        eventData.property.type = OnEventsPropertyType::MachineMaterial;
    }
}

// ---------------------------------------------------------------------------
// DispatchAlarmEvent — push via WebSocket / HTTP / linkage
// ---------------------------------------------------------------------------
void TaskAlarm::DispatchAlarmEvent(CMsgOnEventsReq& eventData) {
    if (service::ServiceRegistry::Instance().Get<service::IConfigReadService>().IsNetworkModel()) {
        // Network model: direct push
        if (!((OnEventsPropertyType::CountNumber == m_propertyType) ||
              (OnEventsPropertyType::Car == m_propertyType) ||
              (OnEventsPropertyType::People == m_propertyType))) {
            service::ServiceRegistry::Instance().Get<cosmo::service::IEventNotifier>().WebSocketEventPush(
                eventData);
        }
        service::ServiceRegistry::Instance().Get<cosmo::service::IEventNotifier>().EventPush(eventData);
        return;
    }

    // Local model: resolve paths, push WebSocket, then HTTP with local paths
    std::string webFilePath   = cosmo::path::GetEventWebPath(eventData.itimestamp);
    std::string localFilePath = cosmo::path::GetEventPath(eventData.itimestamp);

    std::string fullPictureWebPath, fullPictureLocalPath;
    std::string detPictureWebPath, detPictureLocalPath;
    std::string origPictureWebPath, origPictureLocalPath;
    std::string videoWebPath, videoLocalPath;

    if (!eventData.fullPicture.empty()) {
        fullPictureWebPath   = (std::filesystem::path(webFilePath) / eventData.fullPicture).string();
        fullPictureLocalPath = (std::filesystem::path(localFilePath) / eventData.fullPicture).string();
    }
    if (!eventData.detectedPicture.empty()) {
        detPictureWebPath   = (std::filesystem::path(webFilePath) / eventData.detectedPicture).string();
        detPictureLocalPath = (std::filesystem::path(localFilePath) / eventData.detectedPicture).string();
    }
    if (!eventData.orignalPicture.empty()) {
        origPictureWebPath   = (std::filesystem::path(webFilePath) / eventData.orignalPicture).string();
        origPictureLocalPath = (std::filesystem::path(localFilePath) / eventData.orignalPicture).string();
    }
    if (!eventData.video.empty()) {
        videoWebPath   = (std::filesystem::path(webFilePath) / (eventData.messageId + "_video.mp4")).string();
        videoLocalPath = eventData.video;
    }

    // WebSocket push with web paths
    eventData.orignalPicture  = origPictureWebPath;
    eventData.detectedPicture = detPictureWebPath;
    eventData.fullPicture     = fullPictureWebPath;
    eventData.video           = videoWebPath;
    if (!((OnEventsPropertyType::CountNumber == m_propertyType) ||
          (OnEventsPropertyType::Car == m_propertyType) ||
          (OnEventsPropertyType::People == m_propertyType))) {
        service::ServiceRegistry::Instance().Get<cosmo::service::IEventNotifier>().WebSocketEventPush(
            eventData);
    }

    // Linkage trigger
    service::ServiceRegistry::Instance().Get<service::ILinkageService>().Alarm(GetChannel(), GetAlgId());

    // HTTP push with local paths
    eventData.orignalPicture  = origPictureLocalPath;
    eventData.detectedPicture = detPictureLocalPath;
    eventData.fullPicture     = fullPictureLocalPath;
    eventData.video           = videoLocalPath;
    if (OnEventsPropertyType::Face == m_propertyType) {
        if (!eventData.property.face.image.empty()) {
            eventData.property.face.image = eventData.detectedPicture;
        }
        eventData.property.recognition.LibImage =
            cosmo::path::GetBaseDir() + eventData.property.recognition.LibImage;
    }

    service::ServiceRegistry::Instance().Get<cosmo::service::IEventNotifier>().EventPush(eventData);
}

// ---------------------------------------------------------------------------
// FillAlarmData — orchestrator (was 208 lines, now ~50)
// ---------------------------------------------------------------------------
bool TaskAlarm::FillAlarmData(AlgDataPtr algData) {
    auto alarmData     = algData->taskDataAlarm.alarmData;
    const auto batches = alarm::BuildAlarmBatches(alarmData->alarms, m_propertyType, alarmData->multiAlarms);

    const auto makeRecAlarmData = [&](const DataAlarmUnit& alarmUnit) {
        MsgRecAlarm recAlarmData;
        recAlarmData.type        = m_propertyType;
        recAlarmData.targetCount = alarmUnit.boxs.size();
        if (algData->chanDataDec.frame) {
            recAlarmData.index       = algData->chanDataDec.frame->GetFrameIndex();
            recAlarmData.streamIndex = algData->chanDataDec.frame->GetStreamIndex();
            recAlarmData.timestamp   = algData->chanDataDec.frame->GetTimestamp();
        }
        recAlarmData.areaId  = alarmUnit.areaId;
        recAlarmData.trackId = alarmUnit.trackId;
        return recAlarmData;
    };

    for (const auto& batch : batches) {
        if (batch.empty()) {
            continue;
        }

        const auto now           = m_now();
        const auto& first        = alarmData->alarms[batch.front()];
        const auto visualRuns    = alarm::VisualRuns(first);
        const bool hasVisualRuns = !visualRuns.empty();
        if (!service::VisualRunsActive(visualRuns))
            continue;
        auto& areaData            = m_mapAreaIdStatus[first.areaId];
        const bool withinInterval = areaData.WithinInterval(now, m_param.alarmInterval);
        const bool trackedArea    = m_trackAreaTargets && m_param.alarmInterval > 0 &&
                                 alarmData->type == AlarmDataType::AlarmDataTypeTrack &&
                                 alarm::IsBatchable(first, m_propertyType, alarmData->multiAlarms);
        // TrackAdd also sees unreported candidates. Only committed targets in this
        // area are old, even when a track already raised an event in another area.
        const auto newInArea = [&](size_t index) {
            const auto& unit = alarmData->alarms[index];
            if (!trackedArea || unit.trackId < 0)
                return false;
            const auto& state = m_mapAlarmIdStatus.at(unit.trackId);
            return state.IsReused(unit.strTrackId) || !state.LastReportIn(unit.areaId);
        };
        const auto areaBlocks = [&](const alarm::AlarmBatchIndices& indices) {
            return withinInterval && std::none_of(indices.begin(), indices.end(), newInArea);
        };
        const auto recordAreaFilter = [&] {
            auto record                = makeRecAlarmData(first);
            record.filterAlarmInterval = true;
            record.targetCount         = 0;
            for (const auto index : batch)
                record.targetCount += alarmData->alarms[index].boxs.size();
            m_overviewRecInst.OverviewRecordFrame(record);
        };
        if (areaBlocks(batch)) {
            service::CommitVisualRuns(visualRuns, recordAreaFilter);
            continue;
        }

        // A new target may be rejected or a visual result may become stale.
        // In either case a provisional batch must not consume suppression state.
        const bool stageState                  = hasVisualRuns || withinInterval;
        TaskAlarmSuppression stagedSuppression = *this;
        std::map<unsigned, AlarmIdData> stagedTargets;
        std::vector<MsgRecAlarm> stagedFilters;
        auto targetState = [&](int trackId) -> AlarmIdData& {
            if (!stageState)
                return m_mapAlarmIdStatus[trackId];
            return stagedTargets.try_emplace(trackId, m_mapAlarmIdStatus[trackId]).first->second;
        };
        auto finishStaged = [&](bool published) {
            if (!stageState)
                return;
            if (published || !withinInterval) {
                static_cast<TaskAlarmSuppression&>(*this) = stagedSuppression;
                for (const auto& [id, state] : stagedTargets)
                    m_mapAlarmIdStatus[id] = state;
            }
            for (auto& filtered : stagedFilters)
                m_overviewRecInst.OverviewRecordFrame(filtered);
        };

        alarm::AlarmBatchIndices acceptedIndices;
        acceptedIndices.reserve(batch.size());
        for (const auto index : batch) {
            const auto& alarmUnit = alarmData->alarms[index];
            auto recAlarmData     = makeRecAlarmData(alarmUnit);
            auto& idData          = targetState(alarmUnit.trackId);
            if (trackedArea && alarmUnit.trackId >= 0 && idData.IsReused(alarmUnit.strTrackId)) {
                idData         = {};
                idData.trackId = alarmUnit.trackId;
            }
            // A new arrival brings eligible companions into the same early event.
            // For periodic events a different area's clock must not delay this one.
            const auto lastReport =
                trackedArea ? idData.LastReportIn(alarmUnit.areaId) : idData.lastAlarmTime;
            const bool withinTargetInterval =
                !withinInterval && alarmUnit.trackId >= 0 && lastReport && m_param.targetAlarmInterval > 0 &&
                now - *lastReport < chrono::seconds(m_param.targetAlarmInterval);
            if (!ShouldFilterTargetAlarm(algData, alarmUnit, idData, recAlarmData, withinTargetInterval,
                                         stageState ? &stagedSuppression : nullptr)) {
                acceptedIndices.push_back(index);
            } else if (stageState)
                stagedFilters.push_back(recAlarmData);
        }
        if (acceptedIndices.empty() || areaBlocks(acceptedIndices)) {
            if (stageState)
                service::CommitVisualRuns(visualRuns, [&] {
                    finishStaged(false);
                    if (!acceptedIndices.empty())
                        recordAreaFilter();
                });
            continue;
        }

        auto alarmUnit = alarm::MergeAlarmBatch(alarmData->alarms, acceptedIndices);

        const auto originalTargetCount = alarmUnit.targets.size();
        auto eventData                 = BuildBaseEventData(algData, alarmUnit);
        const auto keep     = ReviewVisualAlarmEvent(eventData, alarmUnit, algData->chanDataDec.frame);
        const bool retained = alarm::RetainVisualTargets(alarmUnit, keep);
        if (retained && alarmUnit.targets.size() < originalTargetCount) {
            // MergeAlarmBatch appends each primary followed by its subtargets.
            // Use the actual review decision even when track UUIDs are absent.
            size_t offset = 0;
            alarm::AlarmBatchIndices reviewed;
            for (const auto index : acceptedIndices) {
                const auto& original = alarmData->alarms[index];
                if (!original.targets.empty() && keep[offset])
                    reviewed.push_back(index);
                offset += original.targets.size();
            }
            acceptedIndices.swap(reviewed);
        }
        // A partial review retaining only old companions cannot reopen the area.
        if (!retained || areaBlocks(acceptedIndices)) {
            auto filtered = [&] {
                finishStaged(false);
                auto record                = makeRecAlarmData(alarmUnit);
                record.filterLlmReview     = !retained;
                record.filterAlarmInterval = retained;
                m_overviewRecInst.OverviewRecordFrame(record);
                for (const auto& lease : alarmUnit.visualAuditLeases)
                    if (lease)
                        lease->Seal("filtered");
            };
            if (!service::CommitVisualRuns(alarm::VisualRuns(alarmUnit), filtered))
                for (const auto& lease : alarmUnit.visualAuditLeases)
                    if (lease)
                        lease->Seal("cancelled");
            continue;
        }
        const bool layaEnabled = !IsTypedAlarmProvider() && GetAlgId() == "15" && !alarmUnit.bLlmPrejudged &&
                                 alarmUnit.reportType == OnEventsReportType::Trigger &&
                                 m_param.layaReviewMode != "disabled";
        if (layaEnabled && m_param.layaReviewMode == "review" &&
            !ReviewLayaEvent(eventData, alarmUnit, algData->chanDataDec.frame, true)) {
            LayaReviewStore::Instance().Publication(eventData.messageId, "filtered");
            continue;
        }

        // A retained target can replace the original representative after review.
        eventData.recordId = alarmUnit.strTrackId;
        // Build event
        eventData.targets = alarmUnit.targets;
        AttachAlarmMedia(eventData, algData, alarmUnit);
        auto& idData = targetState(alarmUnit.trackId);
        FillEventProperty(eventData, algData, alarmUnit, idData);
        if (!alarmUnit.vlmResults.empty()) {
            eventData.bHaveProperty       = true;
            eventData.property.vlmResults = alarmUnit.vlmResults;
        }
        if (!alarmUnit.visualJudgments.empty()) {
            eventData.bHaveProperty            = true;
            eventData.property.visualJudgments = alarmUnit.visualJudgments;
        }

        LOG_INFO("{}[{}] Alarm Push {}/{} trackId:{} Area:{} Type:{}", kTag, task_id, eventData.messageId,
                 eventData.recordId, idData.trackId, alarmUnit.areaId, m_propertyType);
        // Record and update pass-flow totals
        auto recAlarmData = makeRecAlarmData(alarmUnit);
        if (OnEventsPropertyType::People == m_propertyType) {
            recAlarmData.enterTotalCount = alarmUnit.passFlowData.enterTotalNum;
            recAlarmData.leaveTotalCount = alarmUnit.passFlowData.leaveTotalNum;
        } else if (OnEventsPropertyType::Car == m_propertyType) {
            recAlarmData.enterTotalCount = alarmUnit.passFlowData.enterTotalNum;
            recAlarmData.leaveTotalCount = alarmUnit.passFlowData.leaveTotalNum;
        }

        recAlarmData.alarm = true;
        auto dispatch      = [&] {
            if (OnEventsPropertyType::People == eventData.property.type)
                eventData.property.people.time = alarmUnit.passFlowData.timeSec;
            else if (OnEventsPropertyType::Car == eventData.property.type)
                eventData.property.car.time = alarmUnit.passFlowData.timeSec;
            eventData.category = GetAlgCategory();
            DispatchAlarmEvent(eventData);
        };
        bool eventStored = false;
        auto commitState = [&] {
            const auto reportedAt = trackedArea ? m_now() : now;
            std::unordered_set<int> updatedTrackIds;
            for (const auto index : acceptedIndices) {
                const auto& original = alarmData->alarms[index];
                const int trackId    = original.trackId;
                if (trackId < 0 || !updatedTrackIds.insert(trackId).second)
                    continue;
                auto& state = targetState(trackId);
                state.alarmCount += 1;
                state.lastAlarmTime = reportedAt;
                if (trackedArea) {
                    state.areasInfo[original.areaId].lastReport = reportedAt;
                    if (!original.strTrackId.empty())
                        state.trackUuid = original.strTrackId;
                }
            }
            finishStaged(true);
            areaData.lastAlarmTime = reportedAt;
            areaData.haveReport    = true;
            action_status          = util::ErrorEnum::Success;
            ++m_alarmCount;
            m_lastAlarmTime = reportedAt;
            m_overviewRecInst.OverviewRecordFrame(recAlarmData);
        };
        auto recordEvent = [&] {
            // Successful persistence and dispatch must carry the same audit
            // property. A failed write never publishes the provisional status.
            for (auto& record : eventData.property.visualJudgments)
                if (record.contains("audit"))
                    record["audit"]["alarm_record"] = "stored";
            const bool stored = EventRecord(eventData);
            if (!stored)
                for (auto& record : eventData.property.visualJudgments)
                    if (record.contains("audit"))
                        record["audit"]["alarm_record"] = "failed";
            return stored;
        };
        auto publish = [&] {
            commitState();
            eventStored = recordEvent();
            // Decision metadata is part of the actual alarm property JSON and
            // follows the alarm's existing retention, export and dispatch path.
            dispatch();
        };
        // Prepare media before taking the fence; no slow inference/cropping runs
        // inside it. An edit/stop cannot commit an event from the previous run.
        if (hasVisualRuns) {
            if (!service::CommitVisualRuns(alarm::VisualRuns(alarmUnit), publish)) {
                for (const auto& lease : alarmUnit.visualAuditLeases)
                    if (lease)
                        lease->Seal("cancelled");
                continue;
            }
        } else {
            commitState();
            eventStored = recordEvent();
        }
        if (!eventStored)
            for (const auto& lease : alarmUnit.visualAuditLeases)
                if (lease)
                    lease->Seal("alarm_store_failed");
        if (layaEnabled && m_param.layaReviewMode == "review")
            LayaReviewStore::Instance().Publication(eventData.messageId,
                                                    eventStored ? "published" : "alarm_store_failed");

        if (!hasVisualRuns)
            dispatch();
        if (layaEnabled && m_param.layaReviewMode == "observe") {
            ReviewLayaEvent(eventData, alarmUnit, algData->chanDataDec.frame, false, eventStored);
        }
    }
    return true;
}

bool TaskAlarm::EventRecord(CMsgOnEventsReq& eventData) {
    if ((OnEventsPropertyType::CountNumber == m_propertyType)) {
        return false;
    }
    AlarmRecordUnit alarmRecordUnit;
    alarmRecordUnit.id             = eventData.messageId;
    alarmRecordUnit.category       = GetAlgCategory();
    alarmRecordUnit.videoChannelId = eventData.videoChannelId;
    alarmRecordUnit.channelName    = eventData.channelName;
    alarmRecordUnit.timestamp      = eventData.itimestamp;
    alarmRecordUnit.algorithmId    = eventData.algorithmId;
    alarmRecordUnit.algorithmName  = eventData.algorithmName;
    alarmRecordUnit.areaId         = eventData.areaId;
    alarmRecordUnit.areaName       = eventData.areaName;
    alarmRecordUnit.trackId        = eventData.recordId;
    if (eventData.bHaveProperty) {
        if (OnEventsPropertyType::Face == eventData.property.type) {
            alarmRecordUnit.libPersionName   = eventData.property.recognition.matchName;
            alarmRecordUnit.libPersionNumber = eventData.property.recognition.personCode;
            alarmRecordUnit.libFacesID       = eventData.property.recognition.matchId;
        } else if (OnEventsPropertyType::Vehicle == eventData.property.type) {
            alarmRecordUnit.propStr          = eventData.property.vehicle.plate;
            alarmRecordUnit.propColor        = eventData.property.vehicle.vehicleColor;
            alarmRecordUnit.propRelatedColor = eventData.property.vehicle.plateColor;
            alarmRecordUnit.propType         = eventData.property.vehicle.vehicleClass;
            alarmRecordUnit.propDirection    = eventData.property.vehicle.orientation;
        }
    }
    if (!eventData.video.empty())
        alarmRecordUnit.videoFlag = EventRecordFlag::EventRecordVideoFlagHave;
    (void)util::EncodeJson(eventData.files, alarmRecordUnit.extraFiles);
    if (eventData.bHaveProperty) {
        if (OnEventsPropertyType::People == eventData.property.type) {
            uint64_t hour = atol(eventData.property.people.time.c_str());
            int enterNum  = eventData.property.people.enterOrgNum;
            int leaveNum  = eventData.property.people.leaveOrgNum;
            service::ServiceRegistry::Instance().Get<service::IAlarmRecordService>().InsertPassFlow(
                eventData.videoChannelId, eventData.algorithmId, hour, enterNum, leaveNum);
            return false;
        } else if (OnEventsPropertyType::Car == eventData.property.type) {
            uint64_t hour = atol(eventData.property.car.time.c_str());
            int enterNum  = eventData.property.car.enterOrgNum;
            int leaveNum  = eventData.property.car.leaveOrgNum;
            service::ServiceRegistry::Instance().Get<service::IAlarmRecordService>().InsertPassFlow(
                eventData.videoChannelId, eventData.algorithmId, hour, enterNum, leaveNum);
            return false;
        }
        (void)util::EncodeJson(eventData.property, alarmRecordUnit.property);
    }
    (void)util::EncodeJson(eventData.targets, alarmRecordUnit.targets);
    return service::ServiceRegistry::Instance().Get<service::IAlarmRecordService>().Insert(alarmRecordUnit);
}

}  // namespace cosmo
