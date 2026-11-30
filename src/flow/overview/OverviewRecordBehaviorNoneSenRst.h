#pragma once

#include <memory>
#include <string>

#include "flow/overview/OverviewEventRecorder.h"

namespace cosmo {

class OverviewRecordBehaviorNoneSenRst {
public:
    OverviewRecordBehaviorNoneSenRst(const std::string& task_id, const std::string& name,
                                     size_t limit_count = 500, size_t limit_duration_ms = 30000);
    ~OverviewRecordBehaviorNoneSenRst() = default;

    void OverviewRecordFrame(const MsgRecPosSaveSensitity& rec_data);
    [[nodiscard]] MsgOverviewMem GetOverviewInfo(int64_t stream_index = -1, int64_t from = -1,
                                                 int64_t to = -1);

private:
    flow::detail::OverviewEventRecorder<MsgRecPosSaveSensitity> recorder_;
};

using OverviewRecordBehaviorNoneSenRstRstPtr = std::shared_ptr<OverviewRecordBehaviorNoneSenRst>;

}  // namespace cosmo
