#pragma once

#include <atomic>
#include <chrono>

namespace cosmo::service::camera {

enum class AlgDemuxStatus {
    AlgDemuxInit,
    AlgDemuxInvalidUrl,
    AlgDemuxOpened,
    AlgDemuxOpenFailed,
    AlgDemuxOpenUnauthorized,
    AlgDemuxReading,
    AlgDemuxReadEnd,
    AlgDemuxReadFailed,
    AlgDemuxClosed,
    AlgDemuxRtspServerError
};

struct AlgDemuxStatusInfo {
    std::atomic<AlgDemuxStatus> status{AlgDemuxStatus::AlgDemuxInit};
    std::chrono::steady_clock::time_point timePoint;
};

}  // namespace cosmo::service::camera
