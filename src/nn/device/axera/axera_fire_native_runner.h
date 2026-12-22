#pragma once
#ifdef COSMO_NN_USE_AXERA_BACKEND
#include <memory>

#include "media/NativeVideoBuffer.h"
#include "nn/device/axera/axera_fire_model_binding.h"
#include "nn/device/axera/axera_raw_yuv_executor.h"

namespace cosmo::nn::axera {
namespace face_binding {
    class SdkLoadedModel;
}

// Low-level synchronous adapter, not an admission or application API.
// Caller must already verify same-frame identity and color provenance.
// V2 parses its raw output on CPU without materializing a host image.
class FireNativeRunner {
public:
    FireNativeRunner()                                   = default;
    FireNativeRunner(const FireNativeRunner&)            = delete;
    FireNativeRunner& operator=(const FireNativeRunner&) = delete;

    RawYuvFireResult Run(const std::shared_ptr<const fire_binding::Capability>& capability,
                         media::NativeVideoBufferPtr source);
    static RawYuvFireResult RunJfif(const std::shared_ptr<const fire_binding::Capability>& capability,
                                    media::NativeVideoBufferPtr source);
    // Called on the detector worker after its final synchronous frame.
    void ReleaseOutput() noexcept;

private:
    struct DeviceOutput;
    static std::shared_ptr<DeviceOutput> MakeOutput(std::shared_ptr<face_binding::SdkLoadedModel> model,
                                                    AX_U32 size);
    static RawYuvFireResult RunForColor(const std::shared_ptr<const fire_binding::Capability>& capability,
                                        media::NativeVideoBufferPtr source, raw_yuv::ColorProfile color,
                                        std::shared_ptr<DeviceOutput>* reusable_output,
                                        RawYuvTiming* timing = nullptr);

    std::shared_ptr<DeviceOutput> raw_output_;
};
}  // namespace cosmo::nn::axera
#endif
