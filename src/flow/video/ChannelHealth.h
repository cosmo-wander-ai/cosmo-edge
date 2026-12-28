#pragma once

#include <atomic>
#include <map>
#include <mutex>
#include <utility>

#include "flow/common/AlgDataQueueDistributor.h"
#include "flow/video/StreamHealthProbe.h"
#include "flow/video/VideoHealthAnalyzer.h"
#include "util/VideoHealthOptions.h"
#include "util/dto/VideoHealthStatus.h"

namespace cosmo::video_health {

// One sampler per live channel. Producers never wait for resizing or analysis.
// Tick runs on the existing channel consumer even while FFmpeg is blocked.
class ChannelHealth {
public:
    explicit ChannelHealth(std::string channel);
    bool Subscribe(const AlgTaskUnit& task);
    bool Unsubscribe(const AlgTaskUnit& task);
    int RemoveTask(const std::string& task);
    bool Configure(const std::vector<MsgDynamicKeyValue>& params);
    void Begin();
    void End();
    void Packet(int64_t stream);
    void DecodeInput(int64_t stream);
    [[nodiscard]] bool Decoded(int64_t stream);
    void Offer(const VideoFramePtr& frame);
    void Tick();

private:
    struct Sample {
        VideoFramePtr frame;
        int64_t time{};
        int64_t wall{};
        uint64_t generation{};
        uint64_t baseline_epoch{};
        Options options;
    };
    using Key   = std::pair<std::string, std::string>;
    using Queue = std::shared_ptr<AlgDataQueue<AlgDataPtr>>;
    bool TakeSample(int64_t now);
    void ResetPictureLocked(int64_t stream);
    void ResetLocked();
    void PublishLocked(int64_t now, bool sampled);
    Observation Analyze(const Sample& sample);

    const std::string channel_;
    std::atomic<bool> active_{false};
    std::mutex mutex_;
    std::map<Key, Queue> subscribers_;
    bool started_{};
    bool dirty_{};
    uint64_t generation_{};
    uint64_t baseline_epoch_{};
    int64_t next_due_{};
    int64_t last_publish_{};
    int64_t changed_at_{};
    Sample pending_;
    Options options_;
    // FFmpeg may spend more than five seconds probing RTSP before its first packet.
    StreamHealthProbe probe_{{5000, 8000, 15000, 12000, true}};
    VideoHealthStatus status_;
    Observation observation_;
    // Only touched by the channel consumer.
    uint64_t analyzed_generation_{};
    uint64_t analyzed_epoch_{};
    VideoHealthAnalyzer analyzer_;
};

}  // namespace cosmo::video_health
