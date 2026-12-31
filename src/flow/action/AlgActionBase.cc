// AlgActionBase — Alg Action Base implementation.

#include "flow/action/AlgActionBase.h"

#include "service/detail/ServiceRegistry.h"
#include "service/system/IConfigReadService.h"
#include "util/Log.h"
#include "util/dto/ActionCodes.h"

namespace cosmo {

AlgActionBase::AlgActionBase(AlgActionType actionType, ActionNode& action, std::string channel_,
                             std::string taskId, std::string threadName)
    : util::Thread(threadName.empty() ? (taskId + "-" + action.actionName + "-" + action.flowActionId)
                                      : threadName),
      action_type(actionType),
      channel(std::move(channel_)),
      task_id(std::move(taskId)),
      action_node(action),
      duration_stat(threadName.empty() ? (task_id + "-" + action.actionName + "-" + action.flowActionId)
                                       : threadName) {
    std::string name = threadName.empty()
                           ? (task_id + "-" + action_node.actionName + "-" + action_node.flowActionId)
                           : threadName;
    data_queue       = std::make_shared<AlgDataQueue<AlgDataPtr>>(name);
    distributor      = std::make_shared<AlgDataQueueDistributor>(name);

    action_status = util::ErrorEnum::ActionReady;
}

AlgActionBase::~AlgActionBase() {
    data_queue.reset();
    distributor.reset();
}

void AlgActionBase::RemoveActiveTask() {
    int current = m_activeTaskCount.load();
    while (current > 0 && !m_activeTaskCount.compare_exchange_weak(current, current - 1)) {
    }
    if (current <= 0) {
        LOG_WARN("[{}] Action [{}] RemoveActiveTask ignored because activeTaskCount is {}", task_id, Name(),
                 current);
    }
}

void AlgActionBase::RegisterTaskContext(const std::string& /*taskId*/, ActionAlgPtr alg,
                                        const ActionNode& /*action*/) {
    action_alg = alg;
}

bool AlgActionBase::Start() {
    std::lock_guard<std::mutex> lock(lifecycle_mtx_);
    if (!running.load()) {
        // A worker that stopped on an error still owns a joinable thread.
        stop();
        running = true;
        try {
            // data_queue is set to non-running state in Stop(); if the thread is restarted directly without
            // restoring the queue, Pop() in run() will keep fetching empty, and WaitForData() will return
            // immediately due to !m_isRunning, which leads to busy waiting (high CPU usage).
            if (!data_queue || !data_queue->IsRunning()) {
                size_t oldMaxSize     = data_queue ? data_queue->GetMaxSize() : -1;
                std::string queueName = Name();
                if (queueName.empty()) {
                    queueName = task_id + "-" + action_node.actionName + "-" + action_node.flowActionId;
                }
                data_queue = std::make_shared<AlgDataQueue<AlgDataPtr>>(queueName);
                if (oldMaxSize != static_cast<size_t>(-1)) {
                    data_queue->SetMaxSize(oldMaxSize);
                }
                LOG_INFO("[{}] Recreate data queue:{} before Start, OldMaxSize:{}", task_id, queueName,
                         oldMaxSize);
                // Clear per-run internal state that should not persist across stop→start cycles
                ResetStateOnRestart();
            }
            distributor->ResetDistributor();
            if (!start()) {
                running       = false;
                action_status = util::ErrorEnum::ActionStop;
                LOG_ERRO("[{}] Action [{}] start failed: worker thread is still joinable", task_id, Name());
                return false;
            }
            action_status = util::ErrorEnum::ActionStart;
        } catch (...) {
            running = false;
            if (data_queue)
                data_queue->Stop();
            stop();
            action_status = util::ErrorEnum::ActionStop;
            throw;
        }
    } else {
        LOG_INFO("[{}] Action [{}] already running, skip Start", task_id, Name());
    }
    return true;
}

void AlgActionBase::Stop() {
    std::lock_guard<std::mutex> lock(lifecycle_mtx_);
    const bool was_running = running.exchange(false);
    if (was_running && data_queue)
        data_queue->Stop();
    stop();
    if (was_running || (data_queue && !data_queue->IsRunning()))
        action_status = util::ErrorEnum::ActionStop;
}

AlgActionType AlgActionBase::GetActionType() const {
    return action_type;
}

const std::string& AlgActionBase::GetActionId() const {
    return action_node.actionId;
}

const std::string& AlgActionBase::GetFlowActionId() const {
    return action_node.flowActionId;
}

const std::string AlgActionBase::GetAtomicCode() const {
    return action_node.atomicCode.empty() ? action_node.atomAlgName : action_node.atomicCode;
}

const std::string& AlgActionBase::GetChannel() const {
    return channel;
}

const std::string& AlgActionBase::GetTaskId() const {
    return task_id;
}

const std::string& AlgActionBase::GetName() const {
    return action_node.actionName;
}

std::vector<MsgTaskArea> AlgActionBase::GetAssoAreas(const std::vector<MsgTaskArea>& areas) {
    std::vector<MsgTaskArea> assoArea = areas;
    for (auto& area : areas) {
        if (area.bHaveAssoArea) {
            auto assoUnit = GetAssoAreas(area.associatedAreas);
            assoArea.insert(assoArea.end(), assoUnit.begin(), assoUnit.end());
        }
    }
    return assoArea;
}

float AlgActionBase::GetFps() const {
    return 0;
}

bool AlgActionBase::RegistTaskQueue(AlgTaskUnit& param) {
    return distributor->RegistProcQueue(param);
}

bool AlgActionBase::RemoveTaskQueue(AlgTaskUnit& param) {
    return distributor->RemoveProcQueue(param);
}

int AlgActionBase::ForceRemoveByTaskId(const std::string& taskId) {
    return distributor->ForceRemoveByTaskId(taskId);
}

std::shared_ptr<AlgDataQueue<AlgDataPtr>> AlgActionBase::GetQueue() {
    return data_queue;
}

void AlgActionBase::QueueStatus(std::vector<AlgActionDataQueueStatus>& queStatus, unsigned int durationSec) {
    if (data_queue) {
        AlgActionDataQueueStatus status;
        auto durationInfo = duration_stat.ComputeStats();
        status.durationInfos.push_back(durationInfo);
        if (!data_queue->Status(status.queueStatus, durationSec))
            return;

        status.actionId = GetActionId();
        status.taskIds.push_back(task_id);
        status.actionStatus = action_status;

        queStatus.push_back(status);
    }
}

void AlgActionBase::ActionInfo(std::vector<ActionRuntimeInfo>& infos) {
    ActionRuntimeInfo actionInfoEl;
    actionInfoEl.actionId = GetActionId();
    auto bindTasks        = distributor->GetBindTasks();
    for (auto& bindTask : bindTasks) {
        for (auto& task : bindTask.tasks) {
            ActionRuntimeSon son;
            son.channelId = task.channel_id;
            son.taskId    = task.task_id;
            son.actionId  = task.actionId;
            actionInfoEl.sons.push_back(son);
        }
    }
    infos.push_back(actionInfoEl);
}

bool AlgActionBase::ModifyParam(const std::string& /*channelId*/, const std::string& /*taskId*/,
                                std::vector<MsgDynamicKeyValue>& /*params*/) {
    return false;
}

bool AlgActionBase::SetParam(const std::string& /*channelId*/, const std::string& /*taskId*/,
                             std::vector<MsgDynamicKeyValue>& /*params*/) {
    return false;
}

bool AlgActionBase::SetArea(const std::string& /*channelId*/, const std::string& /*taskId*/,
                            std::vector<MsgTaskArea>& /*areas*/,
                            std::vector<MsgTaskArea>& /*shieldedAreas*/) {
    return false;
}

std::vector<DataDetTrackClassify> AlgActionBase::GetHistory(const std::string& /*channelId*/,
                                                            const std::string& /*taskId*/, int64_t /*from*/,
                                                            int64_t /*ts*/, int64_t /*to*/) {
    return {};
}

MsgOverviewMem AlgActionBase::GetOverviewInfo(const std::string& /*channelId*/, const std::string& /*taskId*/,
                                              int64_t /*streamIndex*/, int64_t /*from*/, int64_t /*to*/) {
    MsgOverviewMem info;
    info.type = MsgOverviewMemDataType::MsgOverviewMemDataTypeNone;

    return info;
}

void AlgActionBase::run() {
    int consecutive_errors                     = 0;
    static constexpr int kMaxConsecutiveErrors = 10;
    while (running) {
        try {
            OnTick();
            auto decData = data_queue->Pop();
            if (decData) {
                auto fpsResult = input_fps_calc.FpsWithFrame();
                handle_frame_cnt.store(fpsResult.first, std::memory_order_relaxed);
                in_fps.store(fpsResult.second, std::memory_order_relaxed);
                if (service::ServiceRegistry::Instance().Get<service::IConfigReadService>().GetActionSwitch(
                        GetActionId())) {
                    duration_stat.BeginSample();
                    HandFrame(decData);
                    duration_stat.EndSample();
                }
                consecutive_errors = 0;
            } else {
                data_queue->WaitForData();
                consecutive_errors = 0;
            }
        } catch (const std::exception& e) {
            consecutive_errors++;
            if (consecutive_errors <= 3) {
                LOG_ERRO("[{}] Action [{}] HandFrame exception ({}): {}", task_id, Name(), consecutive_errors,
                         e.what());
            } else if (consecutive_errors == 4) {
                LOG_ERRO(
                    "[{}] Action [{}] HandFrame exception: suppressed further errors "
                    "(10ms backoff, auto-stop at {})",
                    task_id, Name(), kMaxConsecutiveErrors);
            }
            if (consecutive_errors >= kMaxConsecutiveErrors) {
                LOG_ERRO("[{}] Action [{}] Stopping due to {} consecutive HandFrame failures", task_id,
                         Name(), consecutive_errors);
                data_queue->Stop();
                running = false;
                break;
            }
            // Backoff to avoid tight-loop log storms (e.g. VPU resource destroyed)
            data_queue->WaitForData(10);
        } catch (...) {
            consecutive_errors++;
            if (consecutive_errors <= 3) {
                LOG_ERRO("[{}] Action [{}] HandFrame non-std exception caught ({})", task_id, Name(),
                         consecutive_errors);
            }
            if (consecutive_errors >= kMaxConsecutiveErrors) {
                LOG_ERRO("[{}] Action [{}] Stopping due to {} consecutive HandFrame failures", task_id,
                         Name(), consecutive_errors);
                data_queue->Stop();
                running = false;
                break;
            }
            data_queue->WaitForData(10);
        }
    }

    LOG_INFO("[{}] THREAD [{}] Stop ", task_id, Name());
}
}  // namespace cosmo
