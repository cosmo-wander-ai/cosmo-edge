#pragma once

#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "flow/action/AlgActionBase.h"
#include "flow/video/VideoHealthIncident.h"
#include "util/dto/VideoHealthStatus.h"

namespace cosmo {

// AA_00010 consumes a channel-level diagnostic snapshot, never a synthetic detector box.
class AiVideoQuality : public AlgActionBase {
public:
    AiVideoQuality(const std::string& task, ActionNode& action_param, const std::string& channel_id = {});
    ~AiVideoQuality() override;

    [[nodiscard]] bool Start() override;
    void Stop() override;
    void SetChannelName(const std::string& name) {
        channel_name_ = name;
    }
    [[nodiscard]] bool AiSdkInit();
    void QueueStatus(std::vector<AlgActionDataQueueStatus>& statuses,
                     unsigned int duration_sec = 30) override;
    [[nodiscard]] VideoHealthStatusPtr Snapshot() const;

private:
    void HandFrame(AlgDataPtr data) override;
    void ResetStateOnRestart() override;
    bool Record(const VideoHealthStatus& status);
    bool Persist(const video_health::Transition& event, int64_t wall);
    std::string channel_name_;
    std::mutex incident_mutex_;
    video_health::Incident incident_;
    VideoHealthStatusPtr snapshot_;
};
using AiVideoQualityPtr = std::shared_ptr<AiVideoQuality>;
}  // namespace cosmo
