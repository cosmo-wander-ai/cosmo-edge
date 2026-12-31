#include "flow/video/AiVideoQuality.h"

#include <atomic>

#include "service/detail/ServiceRegistry.h"
#include "service/event/IAlarmRecordService.h"
#include "service/event/IEventNotifier.h"
#include "util/Keys.h"
#include "util/Log.h"
#include "util/TimeUtil.h"
#include "util/UuidUtil.h"

namespace cosmo {

AiVideoQuality::AiVideoQuality(const std::string& task, ActionNode& action_param,
                               const std::string& channel_id)
    : AlgActionBase(AlgActionType::AlgActionAiVideoQuality, action_param, channel_id, task) {
    data_queue->SetMaxSize(1);
}

AiVideoQuality::~AiVideoQuality() {
    Stop();
}

bool AiVideoQuality::Start() {
    if (!channel.empty() && !AiSdkInit())
        return false;
    if (!AlgActionBase::Start())
        return false;
    if (channel.empty())
        action_status = util::ErrorEnum::NotImplement;
    return true;
}

bool AiVideoQuality::AiSdkInit() {
    if (channel.empty()) {
        action_status = util::ErrorEnum::NotImplement;
        return false;
    }
    // Legacy per-defect SDK parameters have no equivalent in the native monitor.
    for (const auto& param : action_node.configObject.params) {
        const auto key_name = param.key.ToString();
        const auto leaf     = key_name.substr(key_name.find_last_of('.') + 1);
        if (leaf == key::diagnosis::TYPE || leaf == key::diagnosis::THRESHOLD ||
            leaf == key::diagnosis::THRESHOLD_EXT) {
            LOG_WARN("[VideoHealth] {} unsupported legacy parameter {}", channel, key_name);
            action_status = util::ErrorEnum::NotImplement;
            return false;
        }
    }
    return true;
}

void AiVideoQuality::ResetStateOnRestart() {
    std::atomic_store(&snapshot_, VideoHealthStatusPtr{});
}

VideoHealthStatusPtr AiVideoQuality::Snapshot() const {
    return std::atomic_load(&snapshot_);
}

void AiVideoQuality::HandFrame(AlgDataPtr data) {
    if (channel.empty()) {
        action_status = util::ErrorEnum::NotImplement;
        return;
    }
    if (!data || data->dataType != AlgDataType::TaskDataAiVideoQuality || !data->videoHealth ||
        data->channelId != channel || data->taskId != task_id) {
        action_status = util::ErrorEnum::FlowDataInvalid;
        return;
    }
    std::atomic_store(&snapshot_, data->videoHealth);
    action_status = Record(*data->videoHealth) ? util::ErrorEnum::Success : util::ErrorEnum::Failed;
}

void AiVideoQuality::Stop() {
    AlgActionBase::Stop();
    Record(VideoHealthStatus{});
}

bool AiVideoQuality::Record(const VideoHealthStatus& status) {
    if (!action_alg)
        return true;
    std::lock_guard<std::mutex> lock(incident_mutex_);
    const auto wall = util::GetMilliseconds();
    try {
        const bool ok = incident_.Observe(
            status, wall, util::GetMillisecondsFromSteadyClock(),
            [this, wall](const auto& event) { return Persist(event, wall); },
            [] { return util::GenerateUUID(); });
        if (!ok)
            LOG_WARN("[VideoHealth] {} alarm insert failed", channel);
        return ok;
    } catch (const std::exception& e) {
        LOG_WARN("[VideoHealth] {} alarm store failed: {}", channel, e.what());
        return false;
    }
}

bool AiVideoQuality::Persist(const video_health::Transition& event, int64_t wall) {
    CMsgOnEventsReq message;
    message.messageId      = event.phase == "raised" ? event.incidentId : util::GenerateUUID();
    message.recordId       = event.incidentId;
    message.taskId         = task_id;
    message.videoChannelId = channel;
    message.channelName    = channel_name_;
    message.timestamp      = std::to_string(wall);
    message.itimestamp     = wall;
    message.algorithmCode = message.algorithmId = action_alg->algorithmCode;
    message.algorithmName                       = action_alg->algorithmName;
    message.category                            = action_alg->category;
    message.bHaveProperty                       = true;
    message.property.videoHealth                = {{"phase", event.phase},
                                                   {"reason", event.reason},
                                                   {"incidentId", event.incidentId},
                                                   {"startedAtMs", event.startedAtMs},
                                                   {"durationMs", event.durationMs}};

    if (event.phase == "raised" && (event.reason == "blur" || event.reason == "obstruction")) {
        if (const auto snapshot = Snapshot()) {
            auto& evidence                  = message.property.videoHealth;
            evidence["detailRatio"]         = snapshot->detailRatio;
            evidence["highFrequencyRatio"]  = snapshot->highFrequencyRatio;
            evidence["lostTextureFraction"] = snapshot->lostTextureFraction;
        }
    }

    AlarmRecordUnit record;
    record.id             = message.messageId;
    record.category       = message.category;
    record.videoChannelId = channel;
    record.channelName    = channel_name_;
    record.timestamp      = wall;
    record.algorithmId    = message.algorithmId;
    record.algorithmName  = message.algorithmName;
    record.trackId        = event.incidentId;
    record.extraFiles     = "[]";
    record.targets        = "[]";
    record.property       = nlohmann::json(message.property).dump();
    auto& registry        = service::ServiceRegistry::Instance();
    if (!registry.Get<service::IAlarmRecordService>().Insert(record))
        return false;
    // A notification failure must never duplicate an already committed event.
    try {
        auto& notifier = registry.Get<service::IEventNotifier>();
        notifier.WebSocketEventPush(message);
        notifier.EventPush(message);
    } catch (const std::exception& e) {
        LOG_WARN("[VideoHealth] {} notification failed: {}", channel, e.what());
    }
    return true;
}

void AiVideoQuality::QueueStatus(std::vector<AlgActionDataQueueStatus>& statuses, unsigned int duration_sec) {
    const auto before = statuses.size();
    AlgActionBase::QueueStatus(statuses, duration_sec);
    if (before == statuses.size() || channel.empty())
        return;
    statuses.back().channelIds.push_back(channel);
    statuses.back().videoHealth = Snapshot();
}
}  // namespace cosmo
