#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "infer/AiCommon.h"

namespace cosmo {

// Owned by one video recognition task. Never retain an image or reuse an old feature for an alarm.
class FaceTrackScheduler {
public:
    using TimePoint = std::chrono::steady_clock::time_point;

    std::vector<AiDetectRstEl> Select(const std::vector<AiDetectRstEl>& faces, int64_t stream, TimePoint now);
    // Validate the observation before applying the caller's match/non-match alarm mode.
    bool Confirm(const AiDetectRstEl& face, const AiDetectMatchHighScoreInfo& observation);
    void Reset();

private:
    struct Track {
        TimePoint last_seen{};
        TimePoint last_attempt{};
        int attempts{0};
        float best_quality{0};
        // No value means no observation. An empty ID represents a verified non-match.
        std::optional<std::string> candidate;
        bool confirmed{false};
    };

    int64_t stream_{-1};
    std::unordered_map<std::string, Track> tracks_;
};

}  // namespace cosmo
