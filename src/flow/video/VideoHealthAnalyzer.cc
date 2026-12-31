#include "flow/video/VideoHealthAnalyzer.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace cosmo::video_health {
namespace {

    // Prototype thresholds are for sampled luma, not camera-independent quality scores.
    constexpr int kDark                 = 15;
    constexpr int kBright               = 240;
    constexpr double kTexturedDeviation = 12.0;
    constexpr size_t kMinTexturedTiles  = 4;
    constexpr uint16_t kInvalidLuma     = 256;

    struct Moments {
        double sum{};
        double squares{};

        void Add(double x) {
            sum += x;
            squares += x * x;
        }
        double Variance(size_t count) const {
            const double mean = sum / count;
            return std::max(0.0, squares / count - mean * mean);
        }
    };

    Finding Classify(const Metrics& metrics, bool stationary) {
        if (metrics.dark_fraction >= 0.98) {
            return Finding::kBlack;
        }
        if (metrics.bright_fraction >= 0.98) {
            return Finding::kWhite;
        }
        if (metrics.mean < 24 || (metrics.dark_fraction >= 0.55 && metrics.mean < 32)) {
            return Finding::kUnderexposed;
        }
        if (metrics.mean > 231 || (metrics.bright_fraction >= 0.55 && metrics.mean > 223)) {
            return Finding::kOverexposed;
        }
        if (metrics.lost_texture_fraction.value_or(0) >= 0.35) {
            return Finding::kObstruction;
        }
        // At small scales, a moderate gradient loss needs independent high-frequency evidence.
        // Strong smoothed-gradient loss still counts when noise inflates the raw Laplacian.
        const double detail = metrics.detail_ratio.value_or(1);
        if (detail < 0.5 || (detail < 0.75 && metrics.high_frequency_ratio.value_or(1) < 0.5)) {
            return Finding::kBlur;
        }
        return stationary ? Finding::kSuspectedFreeze : Finding::kNoFinding;
    }

}  // namespace

VideoHealthAnalyzer::VideoHealthAnalyzer(std::vector<Exclusion> exclusions, Timing timing,
                                         bool auto_calibrate)
    : exclusions_(std::move(exclusions)), timing_(timing), auto_calibrate_(auto_calibrate) {}

void VideoHealthAnalyzer::ResetHistory() {
    calibration_.clear();
    last_time_ms_ = -1;
    anchor_.clear();
    pending_ = confirmed_ = Finding::kUnknown;
    hits_                 = 0;
    still_samples_        = 0;
}

void VideoHealthAnalyzer::Reset() {
    reference_.reset();
    ResetHistory();
}

bool VideoHealthAnalyzer::Prepare(const LumaFrame& frame) {
    const int w = frame.width;
    const int h = frame.height;
    if (!frame.data || w < 64 || h < 32 || w > 4096 || h > 4096 || frame.stride < static_cast<size_t>(w) ||
        frame.bytes < static_cast<size_t>(w) ||
        (frame.bytes - w) / frame.stride < static_cast<size_t>(h - 1)) {
        return false;
    }
    if (w != width_ || h != height_ || frame.limited_range != limited_range_) {
        Reset();
        const size_t size = static_cast<size_t>(w) * h;
        valid_.assign(size, 1);
        for (const auto& area : exclusions_) {
            if (area.x < 0 || area.y < 0 || area.width <= 0 || area.height <= 0 || area.x > w - area.width ||
                area.y > h - area.height) {
                width_ = 0;
                return false;
            }
            for (int y = area.y; y < area.y + area.height; ++y) {
                std::fill_n(valid_.begin() + y * w + area.x, area.width, 0);
            }
        }
        valid_pixels_ = std::count(valid_.begin(), valid_.end(), 1);
        if (valid_pixels_ < 64) {
            width_ = 0;
            return false;
        }
        width_         = w;
        height_        = h;
        limited_range_ = frame.limited_range;
        current_.resize(size);
        smooth_.resize(size);
    }
    for (int y = 0; y < h; ++y) {
        const auto* row = frame.data + frame.stride * y;
        auto* dst       = current_.data() + y * w;
        if (limited_range_) {
            for (int x = 0; x < w; ++x) {
                dst[x] = (std::clamp<int>(row[x] - 16, 0, 219) * 255 + 109) / 219;
            }
        } else {
            std::copy_n(row, w, dst);
        }
    }

    // A 3x3 binomial filter suppresses noise. Sentinel marks any stencil touching a mask.
    std::fill(smooth_.begin(), smooth_.end(), kInvalidLuma);
    for (int y = 1; y + 1 < h; ++y) {
        for (int x = 1; x + 1 < w; ++x) {
            const int p = y * w + x;
            auto sum    = [this](int i) { return current_[i - 1] + 2 * current_[i] + current_[i + 1]; };
            auto valid  = [this](int i) { return valid_[i - 1] && valid_[i] && valid_[i + 1]; };
            if (valid(p - w) && valid(p) && valid(p + w)) {
                smooth_[p] = (sum(p - w) + 2 * sum(p) + sum(p + w) + 8) / 16;
            }
        }
    }
    return true;
}

Metrics VideoHealthAnalyzer::Measure(Tiles& tiles) const {
    const int w = width_;
    size_t dark = 0, bright = 0, flat = 0, samples = 0;
    Moments laplacian, filtered;
    double luma_sum = 0;
    double energy   = 0;
    for (size_t t = 0; t < tiles.size(); ++t) {
        const int left   = (t % kColumns) * w / kColumns;
        const int right  = (t % kColumns + 1) * w / kColumns;
        const int top    = (t / kColumns) * height_ / kRows;
        const int bottom = (t / kColumns + 1) * height_ / kRows;
        auto& tile       = tiles[t];
        Moments raw, smoothed, high_frequency;
        size_t n         = 0;
        double gradients = 0;
        for (int y = top; y < bottom; ++y) {
            for (int x = left; x < right; ++x) {
                const int p = y * w + x;
                if (!valid_[p]) {
                    continue;
                }
                const int v = current_[p];
                dark += v <= kDark;
                bright += v >= kBright;
                raw.Add(v);
                ++tile.pixels;
                // Border pixels carry the sentinel, so neighbor reads stay inside the plane.
                if (smooth_[p] == kInvalidLuma || smooth_[p - w] == kInvalidLuma ||
                    smooth_[p + w] == kInvalidLuma || smooth_[p - 1] == kInvalidLuma ||
                    smooth_[p + 1] == kInvalidLuma) {
                    continue;
                }
                const int dx = smooth_[p + 1] - smooth_[p - 1];
                const int dy = smooth_[p + w] - smooth_[p - w];
                gradients += dx * dx + dy * dy;
                high_frequency.Add(current_[p - w] + current_[p + w] + current_[p - 1] + current_[p + 1] -
                                   4 * v);
                smoothed.Add(smooth_[p]);
                ++n;
            }
        }
        if (tile.pixels == 0) {
            continue;
        }
        luma_sum += raw.sum;
        tile.deviation = std::sqrt(raw.Variance(tile.pixels));
        if (tile.deviation < 5) {
            flat += tile.pixels;
        }
        if (n > 0) {
            tile.gradient       = gradients / n / std::max(1.0, smoothed.Variance(n));
            tile.high_frequency = high_frequency.Variance(n) / std::max(1.0, raw.Variance(tile.pixels));
            laplacian.sum += high_frequency.sum;
            laplacian.squares += high_frequency.squares;
            samples += n;
            energy += gradients;
            filtered.sum += smoothed.sum;
            filtered.squares += smoothed.squares;
        }
    }
    Metrics metrics;
    const double count      = static_cast<double>(valid_pixels_);
    metrics.mean            = luma_sum / count;
    metrics.dark_fraction   = dark / count;
    metrics.bright_fraction = bright / count;
    metrics.flat_fraction   = flat / count;
    if (samples > 0) {
        metrics.laplacian_variance  = laplacian.Variance(samples);
        metrics.normalized_gradient = energy / samples / std::max(1.0, filtered.Variance(samples));
    }
    return metrics;
}

bool VideoHealthAnalyzer::SetReference(const LumaFrame& frame) {
    Reset();
    if (!Prepare(frame)) {
        return false;
    }
    Tiles tiles{};
    const auto metrics = Measure(tiles);
    if (Classify(metrics, false) != Finding::kNoFinding || !Usable(tiles))
        return false;
    reference_ = tiles;
    return true;
}

bool VideoHealthAnalyzer::Usable(const Tiles& tiles) {
    const auto usable = std::count_if(tiles.begin(), tiles.end(), [](const Tile& tile) {
        return tile.deviation >= kTexturedDeviation && tile.gradient > 0;
    });
    return usable >= static_cast<int>(kMinTexturedTiles);
}

void VideoHealthAnalyzer::Calibrate(const Tiles& tiles, Finding candidate) {
    if (candidate != Finding::kNoFinding || !Usable(tiles)) {
        calibration_.clear();
        return;
    }
    calibration_.push_back(tiles);
    if (calibration_.size() < 3)
        return;

    // A transient foreground object in one sample must not set the baseline.
    // Freeze the statistics after calibration so gradual degradation is not learned.
    Tiles baseline = tiles;
    for (size_t i = 0; i < tiles.size(); ++i) {
        for (auto field : {&Tile::deviation, &Tile::gradient, &Tile::high_frequency}) {
            const auto a       = calibration_[0][i].*field;
            const auto b       = calibration_[1][i].*field;
            baseline[i].*field = std::clamp(tiles[i].*field, std::min(a, b), std::max(a, b));
        }
    }
    if (Usable(baseline))
        reference_ = baseline;
    calibration_.clear();
}

void VideoHealthAnalyzer::CompareReference(const Tiles& tiles, Metrics& metrics) const {
    std::array<double, kColumns * kRows> ratios{}, high_frequencies{};
    size_t textured = 0, lost = 0, n = 0;
    for (size_t i = 0; i < tiles.size(); ++i) {
        const auto& base = (*reference_)[i];
        if (base.deviation < kTexturedDeviation || base.gradient <= 0) {
            continue;
        }
        ++textured;
        const auto& tile = tiles[i];
        if (tile.deviation < 5 && tile.deviation < base.deviation * 0.2) {
            ++lost;
        } else if (tile.gradient > 0) {
            ratios[n]           = tile.gradient / base.gradient;
            high_frequencies[n] = base.high_frequency > 0 ? tile.high_frequency / base.high_frequency : 1.0;
            ++n;
        }
    }
    metrics.lost_texture_fraction = static_cast<double>(lost) / textured;
    if (n >= kMinTexturedTiles) {
        // A median limits the impact of motion inside a few foreground tiles.
        auto median = [n](auto& values) {
            auto mid = values.begin() + n / 2;
            std::nth_element(values.begin(), mid, values.begin() + n);
            return *mid;
        };
        metrics.detail_ratio         = median(ratios);
        metrics.high_frequency_ratio = median(high_frequencies);
    }
}

void VideoHealthAnalyzer::UpdateFinding(Finding candidate, int64_t time_ms) {
    if (candidate != pending_) {
        pending_          = candidate;
        pending_since_ms_ = time_ms;
        hits_             = 0;
    }
    // Freeze already passed its own elapsed-time test. Two fresh observations recover an event.
    hits_ = std::min(hits_ + 1, 3);
    if (candidate == Finding::kSuspectedFreeze || (candidate == Finding::kNoFinding && hits_ >= 2) ||
        (hits_ >= 3 && time_ms - pending_since_ms_ >= timing_.confirm_ms)) {
        confirmed_ = candidate;
    }
}

Observation VideoHealthAnalyzer::Analyze(const LumaFrame& frame, int64_t time_ms) {
    if (time_ms < 0 || timing_.confirm_ms < 0 || timing_.freeze_ms <= 0 || timing_.max_gap_ms <= 0 ||
        !Prepare(frame)) {
        ResetHistory();
        return {};
    }
    if (last_time_ms_ >= 0 && time_ms <= last_time_ms_) {
        ResetHistory();
        return {};
    }
    if (last_time_ms_ >= 0 && time_ms - last_time_ms_ > timing_.max_gap_ms) {
        ResetHistory();
    }
    Tiles tiles{};
    auto metrics = Measure(tiles);
    if (reference_) {
        CompareReference(tiles, metrics);
    }
    // Compare with the start of the still period to avoid accumulating slow motion as a freeze.
    bool stationary = false;
    if (!anchor_.empty()) {
        size_t changed = 0, strong = 0;
        uint64_t absolute_error = 0;
        for (size_t i = 0; i < current_.size(); ++i) {
            if (!valid_[i])
                continue;
            const int delta = std::abs(current_[i] - anchor_[i]);
            changed += delta > 2;
            strong += delta > 10;
            absolute_error += delta;
        }
        metrics.changed_fraction = static_cast<double>(changed) / valid_pixels_;
        // Re-encoding the same picture across GOPs introduces small quantization
        // errors. Keep the raw change metric and reject localized strong motion
        // (e.g. a running overlay clock) even when its global mean is tiny.
        // Even a ticking clock may change fewer than 0.05% of a 320x180 sample.
        // Reject strong changes independently of the global fraction. Allow two
        // isolated outliers in a full sample, scaling down for cropped images.
        const bool quiet = *metrics.changed_fraction <= 0.0005 ||
                           static_cast<double>(absolute_error) / valid_pixels_ <= 1.25;
        stationary = quiet && strong <= valid_pixels_ / 25000;
    }
    if (!stationary) {
        anchor_         = current_;
        still_since_ms_ = time_ms;
        still_samples_  = 1;
    } else {
        still_samples_ = std::min(still_samples_ + 1, 3);
    }
    last_time_ms_ = time_ms;
    const auto candidate =
        Classify(metrics, still_samples_ >= 3 && time_ms - still_since_ms_ >= timing_.freeze_ms);
    if (auto_calibrate_ && !reference_) {
        Calibrate(tiles, candidate);
        metrics.calibration_samples = static_cast<int>(calibration_.size());
        if (reference_)
            CompareReference(tiles, metrics);
    }
    UpdateFinding(candidate, time_ms);
    return {candidate, confirmed_, metrics};
}

}  // namespace cosmo::video_health
