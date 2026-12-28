#pragma once

#include <string>

#include "util/dto/CosmoFwd.h"

namespace cosmo {

// Overview recording limits
constexpr int kOverviewLimitCount    = 250;
constexpr int kOverviewLimitDuration = 10000;  // milliseconds

void RecordAlgDataClearTaskData(const std::string& taskId);
void RecordAlgTaskInfo(const std::string& taskId, const MsgTaskCreateRecv& data);
void RecordAlgTaskAction(const std::string& taskId, ActionAlgPtr data);

}  // namespace cosmo
