// OverviewEventRecorder — shared implementation for event overview records.

#pragma once

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "util/dto/OverviewTypes.h"

namespace cosmo::flow::detail {

template <typename Frame>
class OverviewEventRecorder {
public:
    OverviewEventRecorder(const std::string& task_id, const std::string& name, size_t limit_count,
                          size_t limit_duration_ms);

    void Record(const Frame& frame);
    [[nodiscard]] MsgOverviewMem Read(int64_t stream_index, int64_t from, int64_t to,
                                      MsgOverviewMemDataType type, std::vector<Frame> MsgOverviewMem::*field);

private:
    void SaveMem(const Frame& frame, bool should_clear);
    void SaveLocalFile(const Frame& frame, bool should_overwrite) const;

    std::mutex mutex_;
    std::string task_id_;
    std::string name_;
    std::string local_file_name_;
    size_t limit_count_;
    size_t limit_duration_ms_;
    std::atomic<bool> is_overview_enabled_{false};
    std::deque<Frame> frames_;
};

}  // namespace cosmo::flow::detail
