#include "flow/video/ChannelHealth.h"

#include <chrono>
#include <exception>
#include <utility>

#include "media/VideoFrame.h"
#include "service/detail/ServiceRegistry.h"
#include "service/media/IVideoFrameTransform.h"
#include "util/Log.h"
#include "util/TimeUtil.h"

namespace cosmo::video_health {
namespace {
    constexpr int kWidth          = 320;
    constexpr int kHeight         = 180;
    constexpr int64_t kIntervalMs = 2000;
    constexpr int64_t kJitterMs   = 50;

    const char* Name(StreamState state) {
        switch (state) {
            case StreamState::kIdle:
                return "idle";
            case StreamState::kWaiting:
                return "waiting";
            case StreamState::kNoVideoPackets:
                return "no_video_packets";
            case StreamState::kDecodeStalled:
                return "decode_stalled";
            case StreamState::kSampleMissing:
                return "sample_missing";
            case StreamState::kProgressing:
                return "progressing";
        }
        return "unknown";
    }

    const char* Name(Finding finding) {
        switch (finding) {
            case Finding::kUnknown:
                return "unknown";
            case Finding::kNoFinding:
                return "no_finding";
            case Finding::kBlack:
                return "black";
            case Finding::kWhite:
                return "white";
            case Finding::kSuspectedFreeze:
                return "suspected_freeze";
            case Finding::kUnderexposed:
                return "underexposed";
            case Finding::kOverexposed:
                return "overexposed";
            case Finding::kObstruction:
                return "obstruction";
            case Finding::kBlur:
                return "blur";
        }
        return "unknown";
    }
}  // namespace

ChannelHealth::ChannelHealth(std::string channel) : channel_(std::move(channel)) {}

bool ChannelHealth::Subscribe(const AlgTaskUnit& task) {
    if (!task.que || task.channel_id != channel_)
        return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (subscribers_.empty()) {
        status_     = {};
        changed_at_ = 0;
        ResetLocked();
    }
    subscribers_[{task.task_id, task.flowActionId}] = task.que;
    dirty_                                          = true;
    active_                                         = true;
    return true;
}

bool ChannelHealth::Unsubscribe(const AlgTaskUnit& task) {
    std::lock_guard<std::mutex> lock(mutex_);
    bool removed = subscribers_.erase({task.task_id, task.flowActionId}) > 0;
    if (subscribers_.empty()) {
        active_ = false;
        ResetLocked();
    }
    return removed;
}

int ChannelHealth::RemoveTask(const std::string& task) {
    std::lock_guard<std::mutex> lock(mutex_);
    int count = 0;
    for (auto it = subscribers_.begin(); it != subscribers_.end();) {
        if (it->first.first == task) {
            it = subscribers_.erase(it);
            ++count;
        } else {
            ++it;
        }
    }
    if (subscribers_.empty()) {
        active_ = false;
        ResetLocked();
    }
    return count;
}

void ChannelHealth::ResetPictureLocked(int64_t stream) {
    ++generation_;
    pending_            = {};
    next_due_           = 0;
    status_.streamIndex = stream;
    observation_        = {};
    dirty_              = true;
}

void ChannelHealth::ResetLocked() {
    ++baseline_epoch_;
    ResetPictureLocked(-1);
    if (started_)
        probe_.Start(util::GetMillisecondsFromSteadyClock());
    else
        probe_.Stop();
}

bool ChannelHealth::Configure(const std::vector<MsgDynamicKeyValue>& params) {
    std::lock_guard<std::mutex> lock(mutex_);
    const auto before = options_;
    if (!options_.Apply(params))
        return false;
    if (before.sensitivity != options_.sensitivity || before.maskTop != options_.maskTop ||
        before.maskBottom != options_.maskBottom || before.reference != options_.reference) {
        ++baseline_epoch_;
        ResetPictureLocked(status_.streamIndex);
    }
    return true;
}

void ChannelHealth::Begin() {
    std::lock_guard<std::mutex> lock(mutex_);
    started_ = true;
    ResetLocked();
}

void ChannelHealth::End() {
    std::lock_guard<std::mutex> lock(mutex_);
    started_ = false;
    ResetLocked();
    if (active_)
        PublishLocked(util::GetMillisecondsFromSteadyClock(), false);
}

void ChannelHealth::Packet(int64_t stream) {
    if (!active_)
        return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!started_ || !active_)
        return;
    const auto now = util::GetMillisecondsFromSteadyClock();
    if (probe_.OnVideoPacket(now, stream != status_.streamIndex))
        ResetPictureLocked(stream);
    ++status_.packets;
}

void ChannelHealth::DecodeInput(int64_t stream) {
    if (!active_)
        return;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!started_ || stream != status_.streamIndex)
        return;
    ++status_.decodeInputs;
    probe_.OnDecodeInput(util::GetMillisecondsFromSteadyClock());
}

bool ChannelHealth::Decoded(int64_t stream) {
    if (!active_)
        return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!started_ || stream != status_.streamIndex)
        return false;
    ++status_.decoded;
    const auto now = util::GetMillisecondsFromSteadyClock();
    probe_.OnDecodedFrame(now);
    return TakeSample(now);
}

bool ChannelHealth::TakeSample(int64_t now) {
    // A two-second GOP can arrive slightly early. Keep the scheduled cadence
    // across small timing errors, without catching up in bursts after a gap.
    if (now + kJitterMs < next_due_)
        return false;
    if (!next_due_ || now > next_due_ + kJitterMs)
        next_due_ = now;
    next_due_ += kIntervalMs;
    return true;
}

void ChannelHealth::Offer(const VideoFramePtr& frame) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_ || !started_ || !frame || frame->GetStreamIndex() != status_.streamIndex)
        return;
    if (pending_.frame)
        ++status_.replaced;
    pending_ = {frame,
                util::GetMillisecondsFromSteadyClock(),
                util::GetMilliseconds(),
                generation_,
                baseline_epoch_,
                options_};
}

Observation ChannelHealth::Analyze(const Sample& sample) {
    if (analyzed_epoch_ != sample.baseline_epoch) {
        std::vector<Exclusion> masks;
        const int top    = kHeight * sample.options.maskTop / 100;
        const int bottom = kHeight * sample.options.maskBottom / 100;
        if (top)
            masks.push_back({0, 0, kWidth, top});
        if (bottom)
            masks.push_back({0, kHeight - bottom, kWidth, bottom});
        // Leave margin for the channel's 50 ms sample jitter. Three observations minimum.
        const auto level      = sample.options.sensitivity;
        const int64_t confirm = level == 3 ? 3000 : level == 2 ? 5000 : 9000;
        analyzer_             = VideoHealthAnalyzer(std::move(masks), Timing{confirm, confirm + 500, 5000},
                                                    sample.options.reference != 0);
        analyzed_epoch_       = sample.baseline_epoch;
    } else if (analyzed_generation_ != sample.generation) {
        analyzer_.ResetHistory();
    }
    analyzed_generation_ = sample.generation;
    auto& transform      = service::ServiceRegistry::Instance().Get<service::IVideoFrameTransform>();
    if (sample.frame->GetPixelFormat() != media::PixelFormat::PIXEL_I420)
        return {};
    const auto small = transform.Resize(sample.frame, kHeight, kWidth);
    if (!small || !small->Active() || small->GetPixelFormat() != media::PixelFormat::PIXEL_I420 ||
        small->GetWidth() != kWidth || small->GetHeight() != kHeight || !transform.EnsureHostData(small))
        return {};
    const uint8_t* y = small->GetHostData();
#ifndef COSMO_MEDIA_USE_SOPHON_BACKEND
    if (!y)
        y = small->GetData();
#endif
    // Resize produces packed I420. On Sophon GetData() holds a device descriptor.
    return analyzer_.Analyze({y, small->GetSize(), kWidth, kHeight, kWidth, true}, sample.time);
}

void ChannelHealth::Tick() {
    if (!active_)
        return;
    Sample sample;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        sample = std::exchange(pending_, Sample{});
    }
    Observation observation;
    if (sample.frame) {
        try {
            observation = Analyze(sample);
        } catch (const std::exception& e) {
            LOG_WARN("[VideoHealth] {} sample failed: {}", channel_, e.what());
        }
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (!active_)
        return;
    const auto now = util::GetMillisecondsFromSteadyClock();
    bool valid     = false;
    if (sample.frame && sample.generation == generation_) {
        if (observation.candidate == Finding::kUnknown) {
            ++status_.sampleErrors;
        } else {
            valid = true;
            ++status_.samples;
            status_.lastSampleMs = sample.wall;
            observation_         = observation;
            probe_.OnValidSample(now);
        }
    }
    PublishLocked(now, valid);
}

void ChannelHealth::PublishLocked(int64_t now, bool sampled) {
    const auto state       = probe_.Poll(now);
    const bool progressing = state == StreamState::kProgressing;
    const auto stream      = Name(state);
    const auto picture     = Name(progressing ? observation_.confirmed : Finding::kUnknown);
    const bool changed     = status_.stream != stream || status_.picture != picture;
    if (!changed && !dirty_ && !sampled && now - last_publish_ < 1000)
        return;
    if (changed) {
        status_.previousStream     = status_.stream;
        status_.previousPicture    = status_.picture;
        status_.previousDurationMs = changed_at_ ? now - changed_at_ : 0;
        changed_at_                = now;
        status_.changedAtMs        = util::GetMilliseconds();
        ++status_.transitions;
        status_.stream  = stream;
        status_.picture = picture;
        LOG_INFO("[VideoHealth] {} stream={} picture={} previous={}/{} durationMs={} samples={}", channel_,
                 stream, picture, status_.previousStream, status_.previousPicture, status_.previousDurationMs,
                 status_.samples);
    }
    status_.candidate           = Name(progressing ? observation_.candidate : Finding::kUnknown);
    const auto metrics          = progressing ? observation_.metrics : Metrics{};
    status_.meanLuma            = metrics.mean;
    status_.darkFraction        = metrics.dark_fraction;
    status_.brightFraction      = metrics.bright_fraction;
    status_.laplacianVariance   = metrics.laplacian_variance;
    status_.changedFraction     = metrics.changed_fraction.value_or(-1);
    status_.referenceState      = !options_.reference                                           ? "disabled"
                                  : !progressing || observation_.candidate == Finding::kUnknown ? "waiting"
                                  : metrics.lost_texture_fraction                               ? "ready"
                                  : metrics.calibration_samples                                 ? "learning"
                                                                : "insufficient";
    status_.detailRatio         = metrics.detail_ratio.value_or(-1);
    status_.highFrequencyRatio  = metrics.high_frequency_ratio.value_or(-1);
    status_.lostTextureFraction = metrics.lost_texture_fraction.value_or(-1);
    auto snapshot               = std::make_shared<const VideoHealthStatus>(status_);
    for (const auto& [key, queue] : subscribers_) {
        auto data            = std::make_shared<AlgData>();
        data->dataType       = AlgDataType::TaskDataAiVideoQuality;
        data->channelId      = channel_;
        data->taskId         = key.first;
        data->videoHealth    = snapshot;
        data->firstTimePoint = std::chrono::steady_clock::now();
        queue->Insert(std::move(data), true);
    }
    dirty_        = false;
    last_publish_ = now;
}
}  // namespace cosmo::video_health
