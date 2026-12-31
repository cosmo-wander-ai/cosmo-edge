// Internal-only definitions for TaskAlarm implementation units.
// IMPORTANT: This header is intentionally NOT included by TaskAlarm.h to keep
// public interface stable. It is only included by TaskAlarm*.cc files.

#pragma once

#include <chrono>
#include <map>
#include <optional>
#include <string>

namespace cosmo {

// Definitions of TaskAlarm's private nested types (forward-declared in TaskAlarm.h).
struct TaskAlarm::AlarmIdData {
    using ReportTime = std::optional<std::chrono::steady_clock::time_point>;

    struct AlarmIdAreaData {
        int64_t inAreaTime{0};
        std::string inAreaFullImageUrl;
        ReportTime lastReport;
    };
    int trackId{0};
    std::string trackUuid;
    int alarmCount{0};
    std::map<std::string, AlarmIdAreaData> areasInfo;
    ReportTime lastAlarmTime;

    bool IsReused(const std::string& uuid) const {
        return !trackUuid.empty() && !uuid.empty() && trackUuid != uuid;
    }

    ReportTime LastReportIn(const std::string& areaId) const {
        const auto it = areasInfo.find(areaId);
        return it == areasInfo.end() ? std::nullopt : it->second.lastReport;
    }
};

struct TaskAlarm::AreaIdData {
    bool haveReport{false};
    std::chrono::steady_clock::time_point lastAlarmTime;

    bool WithinInterval(std::chrono::steady_clock::time_point now, int seconds) const {
        return haveReport && seconds > 0 && now - lastAlarmTime < std::chrono::seconds(seconds);
    }
};

}  // namespace cosmo
