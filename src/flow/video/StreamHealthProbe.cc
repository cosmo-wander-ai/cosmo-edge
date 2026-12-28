#include "flow/video/StreamHealthProbe.h"

namespace cosmo::video_health {

StreamHealthProbe::StreamHealthProbe(StreamTimeouts timeouts) : timeouts_(timeouts) {}

void StreamHealthProbe::Start(int64_t now_ms) {
    Stop();
    if (now_ms >= 0) {
        started_ = now_ms;
    }
}

void StreamHealthProbe::Stop() {
    confirming_ = false;
    started_.reset();
    packet_.reset();
    pending_decode_.reset();
    decoded_.reset();
    sample_.reset();
}

bool StreamHealthProbe::PacketTimeout(int64_t now_ms) const {
    if (!packet_ && timeouts_.startup_ms > 0)
        return now_ms - *started_ >= timeouts_.startup_ms;
    return now_ms - packet_.value_or(*started_) >= timeouts_.packet_ms;
}

bool StreamHealthProbe::OnVideoPacket(int64_t now_ms, bool new_stream) {
    if (!started_ || now_ms < packet_.value_or(*started_)) {
        return false;
    }
    // A single delayed packet from the demuxer must not clear a live outage.
    const bool gap        = PacketTimeout(now_ms);
    const bool recovering = gap || (new_stream && confirming_);
    if (new_stream || gap)
        Start(now_ms);
    confirming_ = timeouts_.confirm_recovery && recovering;
    packet_     = now_ms;
    return new_stream || gap;
}

void StreamHealthProbe::OnDecodeInput(int64_t now_ms) {
    if (packet_ && now_ms >= *packet_ && !pending_decode_) {
        pending_decode_ = now_ms;
    }
}

void StreamHealthProbe::OnDecodedFrame(int64_t now_ms) {
    if (pending_decode_ && now_ms >= *pending_decode_) {
        if (now_ms - *pending_decode_ >= timeouts_.decode_ms) {
            sample_.reset();
        }
        pending_decode_.reset();
        decoded_ = now_ms;
    }
}

void StreamHealthProbe::OnValidSample(int64_t now_ms) {
    if (decoded_ && now_ms >= *decoded_ && now_ms >= sample_.value_or(0)) {
        sample_ = now_ms;
    }
}

StreamState StreamHealthProbe::Poll(int64_t now_ms) const {
    if (!started_) {
        return StreamState::kIdle;
    }
    if (now_ms < *started_ || timeouts_.packet_ms <= 0 || timeouts_.decode_ms <= 0 ||
        timeouts_.sample_ms <= 0) {
        return StreamState::kWaiting;
    }
    if (confirming_ || PacketTimeout(now_ms)) {
        return StreamState::kNoVideoPackets;
    }
    if (pending_decode_ && now_ms - *pending_decode_ >= timeouts_.decode_ms) {
        return StreamState::kDecodeStalled;
    }
    if (now_ms - sample_.value_or(*started_) >= timeouts_.sample_ms) {
        return StreamState::kSampleMissing;
    }
    return sample_ ? StreamState::kProgressing : StreamState::kWaiting;
}

}  // namespace cosmo::video_health
