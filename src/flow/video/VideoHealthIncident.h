#pragma once

#include <algorithm>
#include <string>

#include "util/dto/VideoHealthStatus.h"

namespace cosmo::video_health {

struct Transition {
    std::string phase;
    std::string reason;
    std::string incidentId;
    int64_t startedAtMs{};
    int64_t durationMs{};
};

// Only committed records advance the state. An outage or a missing sample
// cannot prove that a previous picture fault has cleared.
class Incident {
public:
    template <class Store, class NewId>
    bool Observe(const VideoHealthStatus& status, int64_t wall, int64_t now, Store store, NewId newId) {
        const auto& stream = status.stream;
        const auto& reason = stream == "progressing" ? status.picture : stream;
        const bool clear   = stream == "progressing" && reason == "no_finding";
        const bool ended   = stream == "idle";
        if (reason == "unknown" || reason == "waiting" || reason == active_.reason)
            return true;
        if (!active_.reason.empty()) {
            auto closing       = active_;
            closing.phase      = clear ? "recovered" : ended ? "ended" : "superseded";
            closing.durationMs = std::max<int64_t>(0, now - since_);
            if (!store(closing))
                return false;
            active_ = {};
        }
        if (!clear && !ended) {
            Transition opening{"raised", reason, newId(), wall, 0};
            if (!store(opening))
                return false;
            active_ = std::move(opening);
            since_  = now;
        }
        return true;
    }

private:
    Transition active_;
    int64_t since_{};
};
}  // namespace cosmo::video_health
