#include "flow/recognizer/FaceTrackScheduler.h"

#include <algorithm>
#include <cmath>

namespace cosmo {
namespace {
    constexpr int kAttempts      = 3;
    constexpr auto kRetry        = std::chrono::milliseconds(500);
    constexpr auto kRecheck      = std::chrono::seconds(5);
    constexpr auto kTrackGap     = std::chrono::seconds(2);
    constexpr float kMinQuality  = 60.0f;
    constexpr float kQualityGain = 10.0f;

    bool HasTrack(const AiDetectRstEl& face) {
        return face.trackId >= 0 && !face.trackIdInfo.empty();
    }
}  // namespace

void FaceTrackScheduler::Reset() {
    tracks_.clear();
}

std::vector<AiDetectRstEl> FaceTrackScheduler::Select(const std::vector<AiDetectRstEl>& faces, int64_t stream,
                                                      TimePoint now) {
    if (now == TimePoint{})
        now = std::chrono::steady_clock::now();
    if (stream != stream_) {
        Reset();
        stream_ = stream;
    }
    std::vector<AiDetectRstEl> selected;
    for (const auto& face : faces) {
        if (!HasTrack(face)) {
            selected.push_back(face);
            continue;
        }
        if (face.trackStatus == AITrackingStatus::LOSS) {
            tracks_.erase(face.trackIdInfo);
            continue;
        }
        auto& track = tracks_[face.trackIdInfo];
        if (now < track.last_seen || now - track.last_seen >= kTrackGap ||
            now - track.last_attempt >= kRecheck) {
            track = {};
        }
        track.last_seen = now;
        if (face.bFilter || track.attempts >= kAttempts ||
            (track.attempts && now - track.last_attempt < kRetry)) {
            continue;
        }

        AiConfidence quality;
        const bool measured = GetFaceQuality(face.classifyRst, quality);
        if (measured && (!std::isfinite(quality.confidence) || quality.confidence < kMinQuality)) {
            continue;
        }
        const float score = measured ? quality.confidence : 0.0f;
        if (track.confirmed && score < track.best_quality + kQualityGain) {
            continue;
        }
        ++track.attempts;
        track.last_attempt = now;
        track.best_quality = std::max(track.best_quality, score);
        selected.push_back(face);
    }

    // Tracker UUIDs change on reacquisition even when a numeric ID is recycled.
    for (auto it = tracks_.begin(); it != tracks_.end();) {
        if (it->second.last_seen != now) {
            it = tracks_.erase(it);
        } else {
            ++it;
        }
    }
    return selected;
}

bool FaceTrackScheduler::Confirm(const AiDetectRstEl& face, const AiDetectMatchHighScoreInfo& observation) {
    if (!HasTrack(face))
        return true;
    auto it = tracks_.find(face.trackIdInfo);
    if (it == tracks_.end())
        return false;
    auto& track = it->second;
    if (observation.setPicCount <= 0 || (observation.matched && observation.person_id.empty())) {
        track.candidate.reset();
        track.confirmed = false;
        return false;
    }
    // A below-threshold search also returns its closest person. Never count that as a hit.
    const std::string identity = observation.matched ? observation.person_id : std::string{};
    const bool consistent      = track.candidate && *track.candidate == identity;
    track.candidate            = identity;
    track.confirmed            = consistent && observation.matched;
    return consistent;
}

}  // namespace cosmo
