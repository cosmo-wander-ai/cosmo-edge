// OverviewRecordBehaviorNoneSenRst — position-save overview entry point.

#include "flow/overview/OverviewRecordBehaviorNoneSenRst.h"

namespace cosmo {

OverviewRecordBehaviorNoneSenRst::OverviewRecordBehaviorNoneSenRst(const std::string& task_id,
                                                                   const std::string& name,
                                                                   size_t limit_count,
                                                                   size_t limit_duration_ms)
    : recorder_(task_id, name, limit_count, limit_duration_ms) {}

void OverviewRecordBehaviorNoneSenRst::OverviewRecordFrame(const MsgRecPosSaveSensitity& rec_data) {
    recorder_.Record(rec_data);
}

MsgOverviewMem OverviewRecordBehaviorNoneSenRst::GetOverviewInfo(int64_t stream_index, int64_t from,
                                                                 int64_t to) {
    return recorder_.Read(stream_index, from, to,
                          MsgOverviewMemDataType::MsgOverviewMemDataTypePosSaveSensitity,
                          &MsgOverviewMem::posSaveSens);
}

}  // namespace cosmo
