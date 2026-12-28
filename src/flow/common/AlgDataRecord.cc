// AlgDataRecord — Overview recording limits

#include "flow/common/AlgDataRecord.h"

#include <filesystem>

#include "service/detail/ServiceRegistry.h"
#include "service/system/IOverviewConfig.h"
#include "util/FileUtil.h"
#include "util/JsonStructUtil.h"
#include "util/Log.h"
#include "util/PathUtil.h"
#include "util/dto/AlgorithmMsgTypes.h"
#include "util/dto/TaskCreateTypes.h"

namespace cosmo {

void RecordAlgTaskInfo(const std::string& taskId, const MsgTaskCreateRecv& data) {
    std::string recStr;
    if (!util::EncodeJson(data, recStr)) {
        return;
    }

    auto path = cosmo::path::GetTaskOverviewDataPath(taskId);
    if (path.empty()) {
        LOG_WARN("{}", "Reject invalid overview task ID");
        return;
    }
    auto fileName = path + "/taskInfo" + ".json";
    util::WriteFile(fileName, recStr);
    return;
}

void RecordAlgTaskAction(const std::string& taskId, ActionAlgPtr data) {
    if (!data) {
        return;
    }

    std::string recStr;
    if (!util::EncodeJson(data, recStr)) {
        return;
    }

    auto path = cosmo::path::GetTaskOverviewDataPath(taskId);
    if (path.empty()) {
        LOG_WARN("{}", "Reject invalid overview task ID");
        return;
    }
    auto fileName = path + "/taskAction" + ".json";
    util::WriteFile(fileName, recStr);
    return;
}

void RecordAlgDataClearTaskData(const std::string& taskId) {
    // Whether to save structured files
    if (!service::ServiceRegistry::Instance().Get<service::IOverviewConfig>().GetOverviewStructureFile()) {
        return;
    }

    auto path = cosmo::path::GetTaskOverviewDataPath(taskId, false);
    if (path.empty()) {
        LOG_WARN("{}", "Reject invalid overview task ID");
        return;
    }
    std::error_code err;
    std::filesystem::remove_all(path, err);
}

}  // namespace cosmo
