// InstancePool.h — Template-based instance pool with auto-scaling.

#pragma once

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <list>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include "util/ErrorCode.h"
#include "util/Log.h"
#include "util/TimingConstants.h"

namespace cosmo {

template <typename T, typename PTR>
class InstancePool {
public:
    explicit InstancePool(const std::string& name, size_t inst_per_tasks = 10, size_t max_inst_count = 4);
    ~InstancePool();
    PTR GetInst(const std::string& atomic_code, const std::string& cfg_path, const std::string& model_path,
                int timeout_ms = 1000);
    void ReturnInst(PTR inst);

    class Lease {
    public:
        Lease(InstancePool& pool, PTR inst) : pool_(pool), inst_(std::move(inst)) {}
        ~Lease() {
            pool_.ReturnInst(std::move(inst_));
        }
        Lease(const Lease&)            = delete;
        Lease& operator=(const Lease&) = delete;
        explicit operator bool() const noexcept {
            return static_cast<bool>(inst_);
        }
        T* operator->() const noexcept {
            return inst_.get();
        }

    private:
        InstancePool& pool_;
        PTR inst_;
    };

    [[nodiscard]] Lease Borrow(const std::string& code, const std::string& config, const std::string& model) {
        return Lease(*this, GetInst(code, config, model));
    }

    void CreateTask(const std::string& atomic_code, const std::string& cfg_path,
                    const std::string& model_path);
    void DeleteTask();

private:
    enum class CreatePurpose { kPrewarm, kAcquire };
    enum class CreateStatus { kCreated, kSkipped, kInitFailed };

    struct CreateResult {
        CreateStatus status;
        PTR inst;
    };

    struct CreationReservation {
        explicit CreationReservation(InstancePool& owner) : pool_(owner) {}
        ~CreationReservation() {
            if (active_) {
                std::lock_guard<std::mutex> lock(pool_.mtx_);
                CompleteLocked();
            }
        }
        CreationReservation(const CreationReservation&)            = delete;
        CreationReservation& operator=(const CreationReservation&) = delete;

        void ReserveLocked() {
            ++pool_.creating_count_;
            active_ = true;
        }

        void CompleteLocked() {
            --pool_.creating_count_;
            active_ = false;
        }

    private:
        InstancePool& pool_;
        bool active_{false};
    };

    size_t DesiredInstCountLocked() const;
    CreateResult TryCreateInst(const std::string& atomic_code, const std::string& cfg_path,
                               const std::string& model_path, CreatePurpose purpose);
    void TrimFreeInstsLocked(std::list<PTR>& retired);
    void LogState() const;

    mutable std::mutex mtx_;
    std::string name_;
    size_t inst_per_tasks_{10};
    size_t max_inst_count_{1};
    int64_t task_count_{0};
    size_t creating_count_{0};
    std::list<PTR> using_insts_;
    std::list<PTR> free_insts_;
};

template <typename T, typename PTR>
InstancePool<T, PTR>::InstancePool(const std::string& name, size_t inst_per_tasks, size_t max_inst_count)
    : name_(name), inst_per_tasks_(inst_per_tasks), max_inst_count_(max_inst_count) {
    LOG_INFO("{} inst_per_tasks:{} max_inst_count:{}", name_, inst_per_tasks_, max_inst_count_);
}

template <typename T, typename PTR>
InstancePool<T, PTR>::~InstancePool() {}

template <typename T, typename PTR>
void InstancePool<T, PTR>::CreateTask(const std::string& atomic_code, const std::string& cfg_path,
                                      const std::string& model_path) {
    {
        std::lock_guard<std::mutex> lock(mtx_);
        ++task_count_;
    }
    TryCreateInst(atomic_code, cfg_path, model_path, CreatePurpose::kPrewarm);
    LogState();
}

template <typename T, typename PTR>
void InstancePool<T, PTR>::DeleteTask() {
    std::list<PTR> retired;
    bool excess_delete = false;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (task_count_ > 0) {
            --task_count_;
        } else {
            excess_delete = true;
        }
        TrimFreeInstsLocked(retired);
    }
    retired.clear();
    if (excess_delete) {
        LOG_WARN("{} DeleteTask without a registered task", name_);
    }
    LogState();
}

template <typename T, typename PTR>
size_t InstancePool<T, PTR>::DesiredInstCountLocked() const {
    if (task_count_ == 0) {
        return 0;
    }
    if (inst_per_tasks_ == 0) {
        return max_inst_count_;
    }
    const auto tasks   = static_cast<uint64_t>(task_count_);
    const auto desired = tasks / inst_per_tasks_ + (tasks % inst_per_tasks_ != 0);
    return static_cast<size_t>(std::min<uint64_t>(max_inst_count_, desired));
}

template <typename T, typename PTR>
typename InstancePool<T, PTR>::CreateResult InstancePool<T, PTR>::TryCreateInst(
    const std::string& atomic_code, const std::string& cfg_path, const std::string& model_path,
    CreatePurpose purpose) {
    // Unpublished models are destroyed before their reservation is released.
    CreationReservation reservation(*this);
    PTR inst;
    std::list<PTR> retired;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        const auto reserved = using_insts_.size() + free_insts_.size() + creating_count_;
        if (reserved >= max_inst_count_) {
            return {CreateStatus::kSkipped, nullptr};
        }
        if (purpose == CreatePurpose::kPrewarm) {
            if (reserved >= DesiredInstCountLocked()) {
                return {CreateStatus::kSkipped, nullptr};
            }
        } else if (reserved != 0) {
            // Acquisitions recover an empty pool; registrations control scaling.
            return {CreateStatus::kSkipped, nullptr};
        }
        reservation.ReserveLocked();
    }

    inst           = std::make_shared<T>(atomic_code, cfg_path, model_path);
    const auto ret = inst->Init();
    if (ret != util::ErrorEnum::Success) {
        LOG_WARN("{} Create Inst Failed. ret:{}", name_, ret);
        return {CreateStatus::kInitFailed, nullptr};
    }

    {
        std::lock_guard<std::mutex> lock(mtx_);
        if (purpose == CreatePurpose::kPrewarm) {
            // Prefer a completed model over other, still unverified creations.
            if (using_insts_.size() + free_insts_.size() >= DesiredInstCountLocked()) {
                return {CreateStatus::kSkipped, nullptr};
            }
            free_insts_.push_back(inst);
        } else {
            // Complete the requested borrow even if its registration has ended.
            using_insts_.push_back(inst);
            TrimFreeInstsLocked(retired);
        }
        reservation.CompleteLocked();
    }
    retired.clear();
    // No potentially throwing logging after publishing a borrow to its caller.
    return {CreateStatus::kCreated, purpose == CreatePurpose::kAcquire ? std::move(inst) : PTR{}};
}

template <typename T, typename PTR>
void InstancePool<T, PTR>::TrimFreeInstsLocked(std::list<PTR>& retired) {
    const auto desired = DesiredInstCountLocked();
    const auto keep    = desired > using_insts_.size() ? desired - using_insts_.size() : 0;
    if (free_insts_.size() <= keep) {
        return;
    }
    auto first_retired =
        std::next(free_insts_.begin(), static_cast<typename std::list<PTR>::difference_type>(keep));
    retired.splice(retired.end(), free_insts_, first_retired, free_insts_.end());
}

template <typename T, typename PTR>
void InstancePool<T, PTR>::LogState() const {
    int64_t tasks;
    size_t instances;
    size_t creating;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        tasks     = task_count_;
        instances = using_insts_.size() + free_insts_.size();
        creating  = creating_count_;
    }
    LOG_INFO("{} inst_per_tasks:{} max_inst_count:{} TaskCount:{} InstCount:{} CreatingCount:{}", name_,
             inst_per_tasks_, max_inst_count_, tasks, instances, creating);
}

template <typename T, typename PTR>
PTR InstancePool<T, PTR>::GetInst(const std::string& atomic_code, const std::string& cfg_path,
                                  const std::string& model_path, int timeout_ms) {
    if (max_inst_count_ == 0) {
        return nullptr;
    }
    int count = 1;
    if (timeout_ms < 0) {
        count = 100000000;
    } else if (timeout_ms > 10) {
        count = timeout_ms / 10;
    }

    int index = 0;
    while (index++ < count) {
        bool needs_creation = false;
        {
            std::lock_guard<std::mutex> lock(mtx_);
            if (!free_insts_.empty()) {
                auto inst = free_insts_.back();
                using_insts_.splice(using_insts_.end(), free_insts_, std::prev(free_insts_.end()));
                return inst;
            }
            needs_creation = using_insts_.empty() && creating_count_ == 0;
        }
        if (needs_creation) {
            auto result = TryCreateInst(atomic_code, cfg_path, model_path, CreatePurpose::kAcquire);
            if (result.status == CreateStatus::kCreated) {
                return std::move(result.inst);
            }
            if (result.status == CreateStatus::kInitFailed) {
                return nullptr;
            }
        }
        std::this_thread::sleep_for(timing::kFastPollInterval);
    }

    return nullptr;
}

template <typename T, typename PTR>
void InstancePool<T, PTR>::ReturnInst(PTR inst) {
    if (!inst) {
        return;
    }
    std::list<PTR> retired;
    {
        std::lock_guard<std::mutex> lock(mtx_);
        const auto iter = std::find(using_insts_.begin(), using_insts_.end(), inst);
        if (iter == using_insts_.end()) {
            LOG_WARN("{} Inst Not Found", name_);
            return;
        }
        free_insts_.splice(free_insts_.end(), using_insts_, iter);
        TrimFreeInstsLocked(retired);
    }
}

}  // namespace cosmo
