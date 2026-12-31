#pragma once

#ifdef COSMO_NN_USE_RKNN_BACKEND

#include <cstdint>

#include "platform/RockchipPerformance.h"
#include "rknn_api.h"

namespace cosmo::nn {

using platform::RknnCoreMode;
int ConfigureRknnCores(rknn_context context, uint64_t context_sequence,
                       rknn_core_mask* applied_mask = nullptr);
rknn_core_mask ResolveRknnCoreMask(RknnCoreMode mode, uint64_t context_sequence);
bool ShouldConfigureRknnCoreMask(RknnCoreMode mode);
const char* RknnCoreModeName(RknnCoreMode mode);

}  // namespace cosmo::nn

#endif  // COSMO_NN_USE_RKNN_BACKEND
