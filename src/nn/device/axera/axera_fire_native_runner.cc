#ifdef COSMO_NN_USE_AXERA_BACKEND
#include "nn/device/axera/axera_fire_native_runner.h"

#include <cstdlib>
#include <limits>
#include <mutex>
#include <string_view>
#include <thread>
#include <utility>

#include "ax_sys_api.h"
#include "nn/device/axera/axera_face_model_sdk_loader.h"
#include "nn/device/axera/axera_jfif_fire_contract.h"
#include "nn/device/axera/axera_native_execution_state.h"
#include "util/Log.h"

namespace cosmo::nn::axera {
namespace {
    void TraceNativeYoloTiming(const RawYuvTiming& timing) {
        constexpr unsigned window          = 64;
        static thread_local unsigned count = 0;
        static thread_local RawYuvTiming total;
        total.lock_wait += timing.lock_wait;
        total.prepare += timing.prepare;
        total.forward += timing.forward;
        total.parse += timing.parse;
        if (++count == window) {
            LOG_INFO(
                "AX_NATIVE_YOLO_PROFILE frames={} lock_wait_ns={} prepare_ns={} runsync_ns={} parse_ns={}",
                count, total.lock_wait.count(), total.prepare.count(), total.forward.count(),
                total.parse.count());
            total = {};
            count = 0;
        }
    }
}  // namespace

struct FireNativeRunner::DeviceOutput {
    std::shared_ptr<face_binding::SdkLoadedModel> model;
    AX_U64 physical{0};
    void* host{nullptr};
    AX_U32 size{0};
    std::thread::id owner_thread;
};
std::shared_ptr<FireNativeRunner::DeviceOutput> FireNativeRunner::MakeOutput(
    std::shared_ptr<face_binding::SdkLoadedModel> model, AX_U32 size) {
    auto destroy = [](DeviceOutput* output) {
        if (output->physical || output->host) {
            auto& state = detail::NativeState();
            std::lock_guard<std::mutex> lock(state.mutex);
            if (state.poisoned || output->owner_thread != std::this_thread::get_id() || !output->physical ||
                !output->host || AX_SYS_MemFree(output->physical, output->host) != 0) {
                state.poisoned = true;
                return;
            }
        }
        // The model's final release may also take the native state lock.
        delete output;
    };
    auto* raw         = new DeviceOutput;
    raw->owner_thread = std::this_thread::get_id();
    raw->model        = std::move(model);
    raw->size         = size;
    std::shared_ptr<DeviceOutput> result(raw, destroy);
    auto& state = detail::NativeState();
    {
        std::lock_guard<std::mutex> lock(state.mutex);
        if (state.poisoned)
            return nullptr;
        const auto rc = AX_SYS_MemAlloc(&raw->physical, &raw->host, size, 128,
                                        reinterpret_cast<const AX_S8*>("cosmo-fire-result"));
        if (rc != 0 || !raw->physical || !raw->host) {
            if (raw->physical || raw->host)
                state.poisoned = true;
            return nullptr;
        }
    }
    return result;
}

RawYuvFireResult FireNativeRunner::Run(const std::shared_ptr<const fire_binding::Capability>& capability,
                                       media::NativeVideoBufferPtr source) {
    static const bool trace = [] {
        const auto* setting = std::getenv("COSMO_AXERA_NATIVE_YOLO_TRACE");
        return setting && std::string_view(setting) == "1";
    }();
    RawYuvTiming timing;
    auto result = RunForColor(capability, std::move(source), raw_yuv::ColorProfile::Video709Limited,
                              &raw_output_, trace ? &timing : nullptr);
    if (trace && timing.forward.count() > 0)
        TraceNativeYoloTiming(timing);
    return result;
}
RawYuvFireResult FireNativeRunner::RunJfif(const std::shared_ptr<const fire_binding::Capability>& capability,
                                           media::NativeVideoBufferPtr source) {
    return RunForColor(capability, std::move(source), raw_yuv::ColorProfile::Jfif601Full, nullptr);
}
void FireNativeRunner::ReleaseOutput() noexcept {
    raw_output_.reset();
}
RawYuvFireResult FireNativeRunner::RunForColor(
    const std::shared_ptr<const fire_binding::Capability>& capability, media::NativeVideoBufferPtr source,
    raw_yuv::ColorProfile color, std::shared_ptr<DeviceOutput>* reusable_output, RawYuvTiming* timing) {
    auto fail = [](RawYuvError error) { return RawYuvFireResult{error, {}}; };
    if (!capability || !source)
        return fail(RawYuvError::InvalidResources);
    const auto& semantic = capability->GetContract().semantic_contract;
    const bool jfif      = color == raw_yuv::ColorProfile::Jfif601Full;
    const auto geometry  = jfif ? std::optional{FireResultGeometry::kSquare736} : FireVideoGeometry(semantic);
    if (!geometry || (jfif && semantic != jfif_fire_contract::kSemantic))
        return fail(RawYuvError::InvalidContract);
    if (jfif && (!source->frame_witness || !source->frame_witness->Matches(*source)))
        return fail(RawYuvError::InvalidResources);
    try {
        // This holds the binding's execution lock through synchronous device
        // completion and parsing, preventing concurrent task/model revocation.
        auto execution = capability->AcquireForExecution();
        if (!execution)
            return fail(RawYuvError::InvalidContract);
        auto model = std::dynamic_pointer_cast<face_binding::SdkLoadedModel>(execution.Model());
        if (!model)
            return fail(RawYuvError::InvalidResources);
        const auto handle = model->HandleForOwnerThread();
        if (!handle)
            return fail(RawYuvError::InvalidResources);
        const auto& contract = capability->GetContract();
        const auto shape     = FireOutputShape(*geometry);
        const auto bytes     = shape[1] * shape[2] * sizeof(float);
        if (bytes > std::numeric_limits<AX_U32>::max())
            return fail(RawYuvError::InvalidContract);
        const auto output_size = static_cast<AX_U32>(bytes);
        std::shared_ptr<DeviceOutput> output;
        if (reusable_output && IsFireRawGeometry(*geometry)) {
            if (!*reusable_output)
                *reusable_output = MakeOutput(model, output_size);
            output = *reusable_output;
            if (output && (output->model != model || output->size != output_size ||
                           output->owner_thread != std::this_thread::get_id()))
                return fail(RawYuvError::InvalidResources);
        } else {
            output = MakeOutput(model, output_size);
        }
        if (!output)
            return fail(RawYuvError::InvalidResources);
        auto resources             = std::make_unique<RawYuvResources>();
        resources->device_owner    = output;
        resources->source          = std::move(source);
        resources->engine          = handle;
        resources->result_physical = output->physical;
        resources->result_host     = output->host;
        resources->result_bytes    = static_cast<AX_U32>(bytes);
        resources->owner_thread    = std::this_thread::get_id();
        const detections_v1::Contract result_contract{contract.result_capacity, contract.graph_confidence,
                                                      contract.graph_iou, 2};
        RawYuvSystemSdk sdk;
        return RawYuvExecutor::ExecuteFire(std::move(resources), sdk, contract.y_name.c_str(),
                                           contract.uv_name.c_str(), contract.output_name.c_str(),
                                           result_contract, contract.required_capacity, contract.classes,
                                           color, *geometry, timing);
    } catch (...) {
        return fail(RawYuvError::InvalidResources);
    }
}
}  // namespace cosmo::nn::axera
#endif
