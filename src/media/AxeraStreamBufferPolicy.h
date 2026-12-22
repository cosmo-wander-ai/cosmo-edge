#pragma once

#include <cstring>

namespace cosmo::media {

struct AxeraStreamBufferPolicy {
    bool reuse;
    bool cached;
};

// The native H.264 path verifies and parses the retained access unit before
// submitting it. Reading that data from uncached device memory is expensive.
// Keep the legacy overrides for controlled comparisons and explicit opt-outs.
inline AxeraStreamBufferPolicy SelectAxeraStreamBuffers(bool native_only, bool has_h264_witness,
                                                        const char* pool_override,
                                                        const char* cache_override) {
    const bool reuse =
        native_only && (pool_override ? std::strcmp(pool_override, "1") == 0 : has_h264_witness);
    const bool cached =
        reuse && has_h264_witness && (!cache_override || std::strcmp(cache_override, "1") == 0);
    return {reuse, cached};
}

}  // namespace cosmo::media
