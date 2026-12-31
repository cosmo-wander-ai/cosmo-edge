#include "platform/RknnDetectorCores.h"

#include <algorithm>
#include <array>
#include <mutex>
#include <vector>

namespace cosmo::platform {
namespace {
    constexpr std::array kCores{RknnCoreMode::Core0, RknnCoreMode::Core1, RknnCoreMode::Core2};
    std::mutex slots_mutex;
    std::vector<RknnDetectorSlot*> slots;
    thread_local RknnCoreMode frame_core = RknnCoreMode::Auto;
}  // namespace

std::unique_ptr<RknnDetectorSlot> RknnDetectorSlot::Acquire(const RockchipPerformance* profile) {
    if (!profile || profile->chip != "rk3588" || profile->core_mode != RknnCoreMode::Core012)
        return nullptr;
    return std::unique_ptr<RknnDetectorSlot>(new RknnDetectorSlot());
}

RknnDetectorSlot::RknnDetectorSlot() {
    std::lock_guard<std::mutex> lock(slots_mutex);
    slots.push_back(this);
    if (slots.size() == 2)
        slots.front()->mode_ = kCores.front();
    if (slots.size() > 1)
        mode_ = kCores[(slots.size() - 1) % kCores.size()];
}

RknnDetectorSlot::~RknnDetectorSlot() {
    std::lock_guard<std::mutex> lock(slots_mutex);
    // Fill a vacated slot with the last instance. This keeps the distribution
    // balanced even above three streams and moves at most one survivor.
    const auto removed = std::find(slots.begin(), slots.end(), this);
    auto* last         = slots.back();
    *removed           = last;
    slots.pop_back();
    if (slots.size() == 1)
        slots.front()->mode_ = RknnCoreMode::Core012;
    else if (last != this)
        last->mode_ = Mode();
}

ScopedRknnDetectorCore::ScopedRknnDetectorCore(const RknnDetectorSlot* slot) : previous_(frame_core) {
    frame_core = slot ? slot->Mode() : RknnCoreMode::Auto;
}

ScopedRknnDetectorCore::~ScopedRknnDetectorCore() {
    frame_core = previous_;
}

RknnCoreMode ScopedRknnDetectorCore::Current() {
    return frame_core;
}

}  // namespace cosmo::platform
