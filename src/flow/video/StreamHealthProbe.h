#pragma once

#include <cstdint>
#include <optional>

namespace cosmo::video_health {

enum class StreamState { kIdle, kWaiting, kNoVideoPackets, kDecodeStalled, kSampleMissing, kProgressing };

struct StreamTimeouts {
    int64_t packet_ms{5000};
    int64_t decode_ms{8000};
    int64_t sample_ms{15000};
    // Extra time for the initial demuxer probe. Zero uses the regular packet timeout.
    int64_t startup_ms{};
    bool confirm_recovery{};
};

// Per-session monotonic progress. All events and Poll must be serialized by the owner.
// Call Start on demand/reconnect, Stop on manual stop, end of file or end of a patrol.
// Poll must run independently of frame delivery. No network or decode failure is inferred
// solely from a stale picture sample.
class StreamHealthProbe {
public:
    explicit StreamHealthProbe(StreamTimeouts timeouts = {});
    void Start(int64_t now_ms);
    void Stop();
    // Returns true if a stream change or packet outage invalidated picture history.
    bool OnVideoPacket(int64_t now_ms, bool new_stream = false);
    // Count only packets actually offered to the decoder, excluding intentional frame skips.
    void OnDecodeInput(int64_t now_ms);
    void OnDecodedFrame(int64_t now_ms);
    void OnValidSample(int64_t now_ms);
    [[nodiscard]] StreamState Poll(int64_t now_ms) const;

private:
    bool PacketTimeout(int64_t now_ms) const;
    StreamTimeouts timeouts_;
    bool confirming_{};
    std::optional<int64_t> started_;
    std::optional<int64_t> packet_;
    std::optional<int64_t> pending_decode_;
    std::optional<int64_t> decoded_;
    std::optional<int64_t> sample_;
};

}  // namespace cosmo::video_health
