// Ring-buffer based duration statistics implementation.

#include "util/DurationStat.h"

#include <algorithm>

namespace cosmo::util {

DurationStat::DurationStat(std::string name) : name_(std::move(name)), samples_(kMaxDurationSamples) {}

void DurationStat::BeginSample() {
    sample_start_ = Clock::now();
}

void DurationStat::EndSample() {
    const auto stop    = Clock::now();
    const auto cost_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(stop - sample_start_).count();
    std::lock_guard<std::mutex> lock(mutex_);
    samples_[next_] = {sample_start_, stop, cost_ns};
    next_           = (next_ + 1) % kMaxDurationSamples;
    count_          = std::min(count_ + 1, kMaxDurationSamples);
    cost_max_ns_    = std::max<int64_t>(cost_max_ns_, cost_ns);
    cost_min_ns_    = std::min<int64_t>(cost_min_ns_, cost_ns);
}

DurationStatInfo DurationStat::ComputeStats(int duration_ms) const {
    std::lock_guard<std::mutex> lock(mutex_);
    const size_t count = count_;
    if (count == 0) {
        DurationStatInfo stat;
        stat.name = name_;
        return stat;
    }

    // Oldest element position in the ring buffer.
    const size_t oldest = count == kMaxDurationSamples ? next_ : 0;
    // Newest element position (exclusive).
    const size_t newest = next_;

    // Find start offset within the time window.
    auto now            = Clock::now();
    size_t start_offset = 0;
    for (size_t i = 0; i < count; i++) {
        size_t si = (oldest + i) % kMaxDurationSamples;
        int64_t duration_start =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - samples_[si].start_time).count();
        int64_t duration_end =
            std::chrono::duration_cast<std::chrono::milliseconds>(now - samples_[si].stop_time).count();
        if (((duration_start >= duration_ms) && (duration_end <= duration_ms)) ||
            (duration_start < duration_ms)) {
            start_offset = i;
            break;
        }
    }

    // Aggregate stats within the time window.
    size_t start_idx = (oldest + start_offset) % kMaxDurationSamples;
    size_t last_idx  = (newest - 1 + kMaxDurationSamples) % kMaxDurationSamples;

    DurationStatInfo stat;
    stat.start_time = samples_[start_idx].start_time;
    stat.stop_time  = samples_[last_idx].stop_time;
    int64_t total_ns{0};
    int64_t stat_count{0};
    int64_t max_ns{0};
    int64_t min_ns{std::numeric_limits<int64_t>::max()};
    for (size_t i = start_offset; i < count; i++) {
        const Sample& sample = samples_[(oldest + i) % kMaxDurationSamples];
        total_ns += sample.duration_ns;
        if (max_ns < sample.duration_ns) {
            max_ns = sample.duration_ns;
        }
        if (min_ns > sample.duration_ns) {
            min_ns = sample.duration_ns;
        }
        stat_count += 1;
    }
    stat.name            = name_;
    stat.duration_ns     = total_ns;
    stat.count           = stat_count;
    stat.duration_max_ns = max_ns;
    stat.duration_min_ns = min_ns;
    stat.cost_max_ns     = cost_max_ns_;
    stat.cost_min_ns     = cost_min_ns_;

    return stat;
}

}  // namespace cosmo::util
