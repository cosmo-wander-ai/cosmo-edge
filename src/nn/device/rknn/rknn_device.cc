#ifdef COSMO_NN_USE_RKNN_BACKEND

#include "nn/device/rknn/rknn_device.h"

#include "nn/device/naive/naive_device.h"
#include "util/Log.h"

namespace cosmo::nn {

// Graph metadata and compatibility tensors retain the graph-owned NaiveDevice
// lifecycle. Native input allocation and rknn_set_io_mem binding are owned by
// RknnNetNode/RKNN preprocess, so this registration does not imply host-copy
// inference on the admitted DMA-BUF path.
TypeDeviceRegister<NaiveDevice> g_rknn_device_register(DEVICE_RKNN);

int ConfigureRknnCores(rknn_context context, uint64_t context_sequence, rknn_core_mask* applied_mask) {
    const auto* profile = platform::GetRockchipPerformance();
    const auto mode     = profile ? profile->core_mode : RknnCoreMode::Auto;
    const auto mask     = ResolveRknnCoreMask(mode, context_sequence);
    const bool apply    = ShouldConfigureRknnCoreMask(mode);
    const int result    = apply ? rknn_set_core_mask(context, mask) : RKNN_SUCC;
    if (applied_mask && result == RKNN_SUCC)
        *applied_mask = mask;
    LOG_INFO("RKNN core_mode={} core_mask={} core_mask_applied={} context_sequence={}",
             RknnCoreModeName(mode), static_cast<int>(mask), apply && result == RKNN_SUCC, context_sequence);
    return result;
}

rknn_core_mask ResolveRknnCoreMask(RknnCoreMode mode, uint64_t context_sequence) {
    switch (mode) {
        case RknnCoreMode::Core0:
            return RKNN_NPU_CORE_0;
        case RknnCoreMode::Core1:
            return RKNN_NPU_CORE_1;
        case RknnCoreMode::Core2:
            return RKNN_NPU_CORE_2;
        case RknnCoreMode::Core01:
            return RKNN_NPU_CORE_0_1;
        case RknnCoreMode::Core012:
            return RKNN_NPU_CORE_0_1_2;
        case RknnCoreMode::Split:
            return (context_sequence % 2 == 0) ? RKNN_NPU_CORE_0 : RKNN_NPU_CORE_1;
        case RknnCoreMode::Auto:
        default:
            return RKNN_NPU_CORE_AUTO;
    }
}

bool ShouldConfigureRknnCoreMask(RknnCoreMode mode) {
    // Leaving the runtime default untouched is the portable automatic mode.
    // Single-core RKNPU2 devices reject even RKNN_NPU_CORE_AUTO, while
    // multi-core targets still accept the explicit core/split modes below.
    return mode != RknnCoreMode::Auto;
}

const char* RknnCoreModeName(RknnCoreMode mode) {
    switch (mode) {
        case RknnCoreMode::Core0:
            return "core0";
        case RknnCoreMode::Core1:
            return "core1";
        case RknnCoreMode::Core2:
            return "core2";
        case RknnCoreMode::Core01:
            return "core0_1";
        case RknnCoreMode::Core012:
            return "core0_1_2";
        case RknnCoreMode::Split:
            return "split";
        case RknnCoreMode::Auto:
        default:
            return "auto";
    }
}

}  // namespace cosmo::nn

#endif  // COSMO_NN_USE_RKNN_BACKEND
