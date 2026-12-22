// OverviewEventRecorder — shared implementation for event overview records.

#include "flow/overview/OverviewEventRecorder.h"

#include <filesystem>

#include "service/detail/ServiceRegistry.h"
#include "service/system/IOverviewConfig.h"
#include "util/FileUtil.h"
#include "util/JsonStructUtil.h"
#include "util/PathUtil.h"

namespace cosmo::flow::detail {

template <typename Frame>
OverviewEventRecorder<Frame>::OverviewEventRecorder(const std::string& task_id, const std::string& name,
                                                    size_t limit_count, size_t limit_duration_ms)
    : task_id_(task_id), name_(name), limit_count_(limit_count), limit_duration_ms_(limit_duration_ms) {}

template <typename Frame>
void OverviewEventRecorder<Frame>::Record(const Frame& frame) {
    auto& config = service::ServiceRegistry::Instance().Get<service::IOverviewConfig>();
    if (!config.GetOverviewStructureRecord()) {
        is_overview_enabled_ = false;
        return;
    }

    const bool should_overwrite = !is_overview_enabled_;
    if (should_overwrite) {
        const auto directory = path::GetTaskOverviewDataPath(task_id_);
        if (directory.empty() || !path::IsSafePathComponent(name_)) {
            return;
        }
        local_file_name_ = (std::filesystem::path(directory) / (name_ + ".json")).string();
    }

    SaveMem(frame, should_overwrite);
    if (config.GetOverviewStructureFile()) {
        SaveLocalFile(frame, should_overwrite);
    }
    is_overview_enabled_ = true;
}

template <typename Frame>
MsgOverviewMem OverviewEventRecorder<Frame>::Read(int64_t stream_index, int64_t from, int64_t to,
                                                  MsgOverviewMemDataType type,
                                                  std::vector<Frame> MsgOverviewMem::*field) {
    MsgOverviewMem info;
    if (!service::ServiceRegistry::Instance().Get<service::IOverviewConfig>().GetOverviewStructureRecord()) {
        is_overview_enabled_ = false;
        return info;
    }
    std::lock_guard lock(mutex_);
    if (frames_.empty()) {
        return info;
    }

    info.name     = name_;
    info.type     = type;
    auto& records = info.*field;
    if (stream_index == -1 && from == -1 && to == -1) {
        for (auto& frame : frames_) {
            if (!frame.bMsgReq) {
                records.push_back(frame);
                frame.bMsgReq = true;
            }
        }
    } else {
        // Video ranges are repeatable and use indices relative to the requested start.
        for (const auto& frame : frames_) {
            if (frame.streamIndex == stream_index && frame.index >= from && frame.index <= to) {
                records.push_back(frame);
                records.back().index -= from;
            }
        }
    }
    return info;
}

template <typename Frame>
void OverviewEventRecorder<Frame>::SaveMem(const Frame& frame, bool should_clear) {
    std::lock_guard lock(mutex_);
    if (should_clear) {
        frames_.clear();
    }

    frames_.push_back(frame);
    // Always keep the newest frame, including after a clock rollback.
    while (frames_.size() > 1) {
        const auto first_timestamp = frames_.front().timestamp;
        if (frame.timestamp >= first_timestamp &&
            static_cast<size_t>(frame.timestamp - first_timestamp) <= limit_duration_ms_ &&
            frames_.size() <= limit_count_) {
            break;
        }
        frames_.pop_front();
    }
}

template <typename Frame>
void OverviewEventRecorder<Frame>::SaveLocalFile(const Frame& frame, bool should_overwrite) const {
    std::string record;
    if (!util::EncodeJson(frame, record, -1, ' ', 4)) {
        return;
    }
    record.append("\n");

    if (should_overwrite) {
        util::WriteFile(local_file_name_, record);
    } else {
        util::WriteFileAppend(local_file_name_, record);
    }
}

template class OverviewEventRecorder<MsgRecAlarm>;
template class OverviewEventRecorder<MsgRecSensitity>;
template class OverviewEventRecorder<MsgRecPosSaveSensitity>;

}  // namespace cosmo::flow::detail
