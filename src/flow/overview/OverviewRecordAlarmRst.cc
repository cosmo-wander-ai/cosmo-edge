// OverviewRecordAlarmRst — alarm overview entry point.

#include "flow/overview/OverviewRecordAlarmRst.h"

namespace cosmo {

OverviewRecordAlarmRst::OverviewRecordAlarmRst(const std::string& task_id, const std::string& name,
                                               size_t limit_count, size_t limit_duration_ms)
    : recorder_(task_id, name, limit_count, limit_duration_ms) {}

void OverviewRecordAlarmRst::OverviewRecordFrame(const MsgRecAlarm& rec_data) {
    recorder_.Record(rec_data);
}

MsgOverviewMem OverviewRecordAlarmRst::GetOverviewInfo(int64_t stream_index, int64_t from, int64_t to) {
    return recorder_.Read(stream_index, from, to, MsgOverviewMemDataType::MsgOverviewMemDataTypeAlarm,
                          &MsgOverviewMem::alarms);
}

}  // namespace cosmo
