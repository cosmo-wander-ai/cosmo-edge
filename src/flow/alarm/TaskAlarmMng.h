// TaskAlarmMng.h — TaskAlarm instance manager.

#pragma once

#include <string>

#include "flow/action/ActionInstMngBase.h"
#include "flow/alarm/TaskAlarm.h"

namespace cosmo {
class TaskAlarmMng : public VectorActionMng<TaskAlarm> {
public:
    TaskAlarmMng() : VectorActionMng("TaskAlarmMng") {}

    // A task-only lookup is unambiguous only for a single alarm node.
    TaskAlarmPtr GetInst(const std::string& /*channelId*/, const std::string& taskId) {
        std::shared_lock<std::shared_mutex> lock(mtx);
        TaskAlarmPtr match;
        for (const auto& inst : insts) {
            if (inst->GetTaskId() != taskId)
                continue;
            if (match)
                return nullptr;
            match = inst;
        }
        return match;
    }

    // Sibling alarm nodes can have different properties and suppression state.
    TaskAlarmPtr GetInst(const std::string& channelId, const std::string& taskId, ActionNode& action) {
        std::lock_guard<std::shared_mutex> lock(mtx);
        auto inst = FindByTaskAndFlowUnlocked(taskId, action.flowActionId);
        if (inst) {
            return inst;
        }
        auto newInst = std::make_shared<TaskAlarm>(channelId, taskId, action);
        insts.push_back(newInst);
        return newInst;
    }

protected:
    bool MatchForDelete(const InstPtr& existing, const InstPtr& target) const override {
        return existing == target;
    }
};
}  // namespace cosmo
