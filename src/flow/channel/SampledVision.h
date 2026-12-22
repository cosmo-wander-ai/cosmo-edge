#pragma once

#include <string_view>

#include "util/dto/ActionCodes.h"

namespace cosmo::sampled_vision {

inline bool IsVideoAction(std::string_view code) {
    return code == DAQwen3VL_Code || code == DADinoDetect_Code;
}

// Switching from host-only to native H.264 needs new demux witnesses and a
// fresh VDEC. Stop the producer before the decoder, keeping task queues alive.
enum class StreamMode { Native, Host, Failed };

template <typename Stop, typename Start>
StreamMode Promote(Stop stop, Start start) {
    if (!stop())
        return StreamMode::Failed;
    if (start(true))
        return StreamMode::Native;
    if (stop() && start(false))
        return StreamMode::Host;
    return StreamMode::Failed;
}

}  // namespace cosmo::sampled_vision
