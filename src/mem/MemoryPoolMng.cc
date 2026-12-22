// Device memory pool manager.
// Manages fixed-size block pools_ backed by VPU device memory.

#include "mem/MemoryPoolMng.h"

#include <algorithm>
#include <mutex>

#include "util/Log.h"

namespace cosmo::mem {

static MemoryPoolMng* g_memoryPoolMng = nullptr;

void SetMemoryPoolContext(MemoryPoolMng* pool) {
    g_memoryPoolMng = pool;
}

MemoryPoolMng& GetMemoryPool() {
    if (!g_memoryPoolMng) {
        LOG_ERRO("{}", "FATAL: MemoryPoolMng not initialized! Call SetMemoryPoolContext() in app_init.");
        std::abort();
    }
    return *g_memoryPoolMng;
}

MemoryPoolMng::MemoryPoolMng(std::unique_ptr<Allocator> alloc, std::vector<int> poolSize)
    : block_op_queue_("Block Malloc", 20), allocator_(std::move(alloc)) {
    poolSize.erase(std::remove_if(poolSize.begin(), poolSize.end(), [](int size) { return size <= 0; }),
                   poolSize.end());
    // Sort pool sizes ascending for GetPoolSize() binary search
    sort(poolSize.begin(), poolSize.end(), [](const auto& p1, const auto& p2) { return p1 < p2; });
    poolSize.erase(std::unique(poolSize.begin(), poolSize.end()), poolSize.end());
    pool_block_size_.assign(poolSize.begin(), poolSize.end());

    for (auto size : pool_block_size_) {
        auto pool = CreatePoolInst(size);
        if (!pool) {
            LOG_WARN("[POOL:{}] Create Failed.", size);
            continue;
        }
    }

    block_op_queue_.SetProcessor([this](BlockOp&& data) {
        if (data.malloc) {
            RealMalloc(std::move(data));
        } else {
            RealFree(std::move(data));
        }
    });
}

MemoryPoolMng::~MemoryPoolMng() {
    LOG_INFO("{}", "MemoryPoolMng Stop");
    block_op_queue_.Stop();
    LOG_INFO("{}", "MemoryPoolMng Clean Pool");
    CleanAllPool();

    allocator_.reset();
    LOG_INFO("{}", "MemoryPoolMng Quit");
}

void MemoryPoolMng::CleanAllPool() {
    std::lock_guard<std::shared_mutex> lock(mtx_);
    for (auto it = pools_.begin(); it != pools_.end();) {
        while (1) {
            auto pool  = it->second;
            auto block = pool->DeleteBlock();
            if (block) {
                allocator_->Free(block);
            } else {
                break;
            }
        }
        it++;
    }
    pools_.clear();
}

void MemoryPoolMng::RealMalloc(BlockOp&& op) {
    auto size         = op.size;
    int step          = op.malloc_step;
    int successBlocks = 0;

    if (size == 0) {
        return;
    }

    // get pool
    auto pool = GetPoolInst(op.size);
    if (!pool) {
        LOG_WARN("Malloc {} for {} Blocks But Cant Get Pool Inst", size, step);
        return;
    }

    // Throttle: skip if idle count already above threshold
    if (pool->IdleCount() > pool->GetMallocThres()) {
        return;
    }

    if ((pool->GetMaxLimit() > 0) && (pool->TotalBlockCount() >= pool->GetMaxLimit())) {
        return;
    }

    // RealMalloc runs on the pool's single operation worker. A batch may
    // begin at a non-multiple of the step after a partial failure or free.
    // Clamp the batch so the configured limit remains a hard ceiling.
    if (pool->GetMaxLimit() > 0) {
        step = static_cast<int>(
            std::min(static_cast<size_t>(step), pool->GetMaxLimit() - pool->TotalBlockCount()));
    }

    for (int i = 0; i < step; i++) {
        auto block_ = allocator_->Allocate(size);
        if (block_) {
            try {
                pool->AddBlock(block_);
            } catch (...) {
                allocator_->Free(block_);
                throw;
            }
            successBlocks += 1;
        } else {
            LOG_WARN("bm_malloc_device_byte {} failed, FREE:{} TOTAL:{}", size, pool->IdleCount(),
                     pool->TotalBlockCount());
            return;
        }
    }

    if (successBlocks != step) {
        LOG_WARN("[POOL:{}] Add {} Blocks, Success {} Blocks, Now(Using/Free):{}/{}", pool->BlockSize(), step,
                 successBlocks, pool->UsingCount(), pool->IdleCount());
    } else {
        LOG_INFO("[POOL:{}] Add {} Blocks, Now(Using/Free):{}/{}", pool->BlockSize(), step,
                 pool->UsingCount(), pool->IdleCount());
    }
}

void MemoryPoolMng::RealFree(BlockOp&& op) {
    auto size         = op.size;
    int step          = op.free_step;
    int successBlocks = 0;

    if (size == 0) {
        return;
    }

    // get pool
    auto pool = GetPoolInst(op.size);
    if (!pool) {
        LOG_WARN("Free {} for {} Blocks But Cant Get Pool Inst", size, step);
        return;
    }

    // Throttle: skip if idle count already below threshold
    if (pool->IdleCount() <= pool->GetFreeThres()) {
        return;
    }

    if (pool->TotalBlockCount() <= pool->GetMinLimit()) {
        return;
    }

    for (int i = 0; i < step; i++) {
        auto block = pool->DeleteBlock();
        if (block) {
            successBlocks += 1;
            allocator_->Free(block);
        }
    }

    if (successBlocks != step) {
        LOG_WARN("[POOL:{}] Delete {} Blocks, Success {} Blocks, Now(Using/Free):{}/{}", pool->BlockSize(),
                 step, successBlocks, pool->UsingCount(), pool->IdleCount());
    } else {
        LOG_INFO("[POOL:{}] Delete {} Blocks, Now(Using/Free):{}/{}", pool->BlockSize(), step,
                 pool->UsingCount(), pool->IdleCount());
    }
}

size_t MemoryPoolMng::GetPoolSize(size_t size) const {
    auto it = std::find_if(pool_block_size_.begin(), pool_block_size_.end(),
                           [size](size_t poolSize) { return poolSize >= size; });
    if (it != pool_block_size_.end()) {
        return *it;
    }
    LOG_WARN("size:{} is Not Init in Pool", size);
    return 0;
}

std::shared_ptr<FixedBlockPool> MemoryPoolMng::CreatePoolInst(size_t poolSize) {
    std::lock_guard<std::shared_mutex> lock(mtx_);
    auto it = pools_.find(poolSize);
    if (it == pools_.end()) {
        auto pool = std::make_shared<FixedBlockPool>(poolSize);
        pools_.emplace(poolSize, pool);
        return pool;
    }

    return nullptr;
}

std::shared_ptr<FixedBlockPool> MemoryPoolMng::GetPoolInst(size_t size) const {
    size_t poolSize = GetPoolSize(size);
    if (0 == poolSize) {
        return nullptr;
    }

    std::shared_lock<std::shared_mutex> lock(mtx_);
    auto it = pools_.find(poolSize);
    if (it == pools_.end()) {
        return nullptr;
    }
    return it->second;
}

Block* MemoryPoolMng::Acquire(size_t size) {
    auto pool = GetPoolInst(size);
    if (!pool) {
        LOG_WARN("Malloc {} But Cant Get Pool Inst", size);
        return nullptr;
    }

    auto block = pool->AcquireIdleBlock();

    // After acquire, check if idle count is below threshold and request more
    if (pool->IdleCount() <= pool->GetMallocThres()) {
        BlockOp op;
        op.malloc      = true;  // Request allocation
        op.size        = pool->BlockSize();
        op.malloc_step = pool->GetMallocStep();
        op.free_step   = pool->GetFreeStep();
        block_op_queue_.Insert(op);
    }

    return block;
}

void MemoryPoolMng::Recycle(Block* block) {
    if (!block) {
        return;
    }

    auto size = block->size;
    if (size == 0)
        return;

    auto pool = GetPoolInst(size);
    if (!pool) {
        LOG_WARN("Recycle {} But Cant Get Pool Inst", size);
        return;
    }
    pool->RecycleBlock(block);

    // Periodically print pool status, assist in diagnosing if RealFree is triggered
    static thread_local uint64_t recycle_counter = 0;
    if (0 == (++recycle_counter % 100)) {
        LOG_DEBUG("[POOL:{}] Recycle#{} Using:{} Idle:{} Total:{} FreeThres:{} MinLimit:{}{}",
                  pool->BlockSize(), recycle_counter, pool->UsingCount(), pool->IdleCount(),
                  pool->TotalBlockCount(), pool->GetFreeThres(), pool->GetMinLimit(),
                  pool->IdleCount() > pool->GetFreeThres() ? " -> TriggerFree" : "");
    }

    if (pool->IdleCount() > pool->GetFreeThres()) {
        BlockOp op;
        op.malloc      = false;  // Request deallocation
        op.size        = pool->BlockSize();
        op.malloc_step = pool->GetMallocStep();
        op.free_step   = pool->GetFreeStep();
        block_op_queue_.Insert(op);
    }
}

std::vector<PoolStatus> MemoryPoolMng::Status() const {
    std::vector<PoolStatus> status;
    ForEachPool([&status](const std::shared_ptr<FixedBlockPool>& pool) {
        PoolStatus statu;
        statu.pool_size         = pool->BlockSize();
        statu.used_cnt          = pool->UsingCount();
        statu.idle_cnt          = pool->IdleCount();
        statu.used_nodes_status = pool->Status();
        status.push_back(statu);
    });
    return status;
}

std::string MemoryPoolMng::OutputMallocBuf() const {
    std::string msg;
    ForEachPool([&msg](const std::shared_ptr<FixedBlockPool>& pool) {
        msg += pool->OutputMalloc();
        msg += "\\n";
    });
    return msg;
}

}  // namespace cosmo::mem
