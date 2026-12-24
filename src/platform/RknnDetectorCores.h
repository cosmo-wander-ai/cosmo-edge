#pragma once

#include <atomic>
#include <memory>

#include "platform/RockchipPerformance.h"

namespace cosmo::platform {

// One slot per live video detector, independent of its task and submodel counts.
class RknnDetectorSlot {
public:
    static std::unique_ptr<RknnDetectorSlot> Acquire(const RockchipPerformance* profile);
    ~RknnDetectorSlot();
    RknnDetectorSlot(const RknnDetectorSlot&)            = delete;
    RknnDetectorSlot& operator=(const RknnDetectorSlot&) = delete;

    RknnCoreMode Mode() const {
        return mode_.load(std::memory_order_relaxed);
    }

private:
    RknnDetectorSlot();
    std::atomic<RknnCoreMode> mode_{RknnCoreMode::Core012};
};

// Detection and all gated classification calls execute synchronously on the
// detector thread. Snapshot the slot once so they cannot split across cores
// when another stream starts or stops during the frame.
class ScopedRknnDetectorCore {
public:
    explicit ScopedRknnDetectorCore(const RknnDetectorSlot* slot);
    ~ScopedRknnDetectorCore();
    ScopedRknnDetectorCore(const ScopedRknnDetectorCore&)            = delete;
    ScopedRknnDetectorCore& operator=(const ScopedRknnDetectorCore&) = delete;

    static RknnCoreMode Current();

private:
    RknnCoreMode previous_;
};

}  // namespace cosmo::platform
