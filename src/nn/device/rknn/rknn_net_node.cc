#ifdef COSMO_NN_USE_RKNN_BACKEND

#include "nn/device/rknn/rknn_net_node.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <mutex>
#include <numeric>
#include <unordered_map>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#include "nn/core/inference_pipeline_metrics.h"
#include "nn/device/rknn/rknn_grid_sample.h"
#include "nn/device/rknn/rknn_yolov8_adapter.h"
#include "nn/node/node_type_utils.h"
#include "nn/utils/rknn_bound_input_padding.h"
#include "util/Log.h"

namespace cosmo::nn {
namespace {

    using MetricsClock = std::chrono::steady_clock;

    uint64_t ElapsedNanoseconds(MetricsClock::time_point started_at) {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(MetricsClock::now() - started_at).count());
    }

    Status RknnError(const std::string& operation, int code) {
        return Status(COSMO_NN_ERR_NET, operation + " failed with RKNN code " + std::to_string(code));
    }

    class OutputGuard {
    public:
        OutputGuard(rknn_context context, std::vector<rknn_output>& outputs)
            : context_(context), outputs_(outputs) {}
        ~OutputGuard() {
            if (active_)
                rknn_outputs_release(context_, static_cast<uint32_t>(outputs_.size()), outputs_.data());
        }
        void Activate() {
            active_ = true;
        }
        int Release() {
            if (!active_)
                return RKNN_SUCC;
            active_ = false;
            return rknn_outputs_release(context_, static_cast<uint32_t>(outputs_.size()), outputs_.data());
        }

    private:
        rknn_context context_;
        std::vector<rknn_output>& outputs_;
        bool active_{false};
    };

    size_t BlobElementCount(const BlobDesc& desc) {
        if (desc.dims.empty())
            return 0;
        size_t count = 1;
        for (int dim : desc.dims) {
            if (dim <= 0 || count > std::numeric_limits<size_t>::max() / static_cast<size_t>(dim))
                return 0;
            count *= static_cast<size_t>(dim);
        }
        return count;
    }

    size_t TensorAttrElementCount(const rknn_tensor_attr& attr) {
        if (attr.n_elems != 0)
            return attr.n_elems;
        if (attr.n_dims == 0)
            return 0;
        size_t count = 1;
        for (uint32_t index = 0; index < attr.n_dims; ++index) {
            if (attr.dims[index] == 0 ||
                count > std::numeric_limits<size_t>::max() / static_cast<size_t>(attr.dims[index])) {
                return 0;
            }
            count *= static_cast<size_t>(attr.dims[index]);
        }
        return count;
    }

    std::vector<int> TensorAttrShape(const rknn_tensor_attr& attr) {
        std::vector<int> shape;
        shape.reserve(attr.n_dims);
        for (uint32_t index = 0; index < attr.n_dims; ++index) {
            if (attr.dims[index] > static_cast<uint32_t>(std::numeric_limits<int>::max()))
                return {};
            shape.push_back(static_cast<int>(attr.dims[index]));
        }
        return shape;
    }

    bool EnvironmentFlag(const char* name, bool default_value) {
        const char* raw = std::getenv(name);
        if (!raw || *raw == '\0')
            return default_value;
        std::string value(raw);
        std::transform(value.begin(), value.end(), value.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (value == "0" || value == "false" || value == "off" || value == "no")
            return false;
        if (value == "1" || value == "true" || value == "on" || value == "yes")
            return true;
        return default_value;
    }

    std::string LowercaseTrimmed(std::string value) {
        const auto begin = value.find_first_not_of(" \t\n\r\f\v");
        if (begin == std::string::npos)
            return {};
        const auto end = value.find_last_not_of(" \t\n\r\f\v");
        value          = value.substr(begin, end - begin + 1);
        std::transform(value.begin(), value.end(), value.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return value;
    }

    uint64_t ModelFingerprint(const std::vector<unsigned char>& model) {
        constexpr uint64_t kFnvOffset = 1469598103934665603ULL;
        constexpr uint64_t kFnvPrime  = 1099511628211ULL;
        uint64_t fingerprint          = kFnvOffset;
        for (const auto byte : model) {
            fingerprint ^= byte;
            fingerprint *= kFnvPrime;
        }
        return fingerprint;
    }

    uint64_t NextModelContextSequence(uint64_t fingerprint) {
        static std::mutex sequence_mutex;
        static std::unordered_map<uint64_t, uint64_t> model_sequences;
        std::lock_guard<std::mutex> lock(sequence_mutex);
        auto& sequence = model_sequences[fingerprint];
        return sequence++;
    }

}  // namespace

RknnCoreMode ParseRknnCoreMode(const std::string& value, bool* valid) {
    const auto normalized = LowercaseTrimmed(value);
    if (valid)
        *valid = true;
    if (normalized.empty() || normalized == "auto")
        return RknnCoreMode::Auto;
    if (normalized == "core0" || normalized == "core_0" || normalized == "0")
        return RknnCoreMode::Core0;
    if (normalized == "core1" || normalized == "core_1" || normalized == "1")
        return RknnCoreMode::Core1;
    if (normalized == "core01" || normalized == "core0_1" || normalized == "core_0_1" ||
        normalized == "dual") {
        return RknnCoreMode::Core01;
    }
    if (normalized == "split")
        return RknnCoreMode::Split;
    if (valid)
        *valid = false;
    return RknnCoreMode::Auto;
}

rknn_core_mask ResolveRknnCoreMask(RknnCoreMode mode, uint64_t context_sequence) {
    switch (mode) {
        case RknnCoreMode::Core0:
            return RKNN_NPU_CORE_0;
        case RknnCoreMode::Core1:
            return RKNN_NPU_CORE_1;
        case RknnCoreMode::Core01:
            return RKNN_NPU_CORE_0_1;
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
        case RknnCoreMode::Core01:
            return "core0_1";
        case RknnCoreMode::Split:
            return "split";
        case RknnCoreMode::Auto:
        default:
            return "auto";
    }
}

bool MatchesRknnPaddedTensorShape(const DimsVector& logical, const DimsVector& compiled) {
    // The compiler can promote e.g. prompt coordinates [1,P,2] to [1,P,1,2].
    // Only insertion of singleton axes preserves both the order and the strides of the data.
    if (logical.empty() || logical.size() >= compiled.size() || logical.front() != 1 || compiled.front() != 1)
        return false;
    auto next = logical.begin();
    for (int dim : compiled) {
        if (dim <= 0)
            return false;
        if (next != logical.end() && *next == dim)
            ++next;
        else if (dim != 1)
            return false;
    }
    return next == logical.end();
}

bool IsRknnInt32InputCompatible(const rknn_tensor_attr& attr, const BlobDesc& desc) {
    if (attr.type != RKNN_TENSOR_INT32 || desc.data_type != DATA_TYPE_INT32 ||
        desc.data_format != DATA_FORMAT_NCHW || desc.dims.empty() || attr.n_dims == 0 ||
        attr.n_dims > RKNN_MAX_DIMS)
        return false;

    if (attr.fmt != RKNN_TENSOR_NCHW && attr.fmt != RKNN_TENSOR_NHWC && attr.fmt != RKNN_TENSOR_UNDEFINED)
        return false;

    DimsVector shape;
    shape.reserve(attr.n_dims);
    for (uint32_t i = 0; i < attr.n_dims; ++i) {
        if (attr.dims[i] == 0 || attr.dims[i] > static_cast<uint32_t>(std::numeric_limits<int>::max()))
            return false;
        shape.push_back(static_cast<int>(attr.dims[i]));
    }
    if (attr.n_dims == 4 && attr.fmt == RKNN_TENSOR_NHWC) {
        std::rotate(shape.begin() + 1, shape.end() - 1, shape.end());
        // Token IDs are contiguous vectors, including when RKNN pads their rank.
        // A genuine channels-last tensor would need a transpose before binding.
        if (shape[1] != 1 && (shape[2] != 1 || shape[3] != 1))
            return false;
    }
    return shape == desc.dims || MatchesRknnPaddedTensorShape(desc.dims, shape);
}

bool IsRknnRgbUint8InputContract(const std::string& contract) {
    return contract == kRknnRgbUint8InputContract;
}

bool IsRknnNativeInt8InputCompatible(const rknn_tensor_attr& attr, const BlobDesc& desc) {
    constexpr float kExpectedScale = 0.00392157f;
    return desc.data_type == DATA_TYPE_INT8 && desc.data_format == DATA_FORMAT_NHWC &&
           desc.dims.size() == 4 && desc.dims[0] == 1 && desc.dims[1] > 0 && desc.dims[2] > 0 &&
           desc.dims[3] == 3 && attr.n_dims == 4 && attr.fmt == RKNN_TENSOR_NHWC &&
           attr.type == RKNN_TENSOR_INT8 && attr.qnt_type == RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC &&
           attr.zp == -128 && std::fabs(attr.scale - kExpectedScale) <= 1e-7f && attr.dims[0] == 1 &&
           attr.dims[1] == static_cast<uint32_t>(desc.dims[1]) &&
           attr.dims[2] == static_cast<uint32_t>(desc.dims[2]) && attr.dims[3] == 3;
}

bool IsRknnNativeYolov8OutputCompatible(const std::vector<rknn_tensor_attr>& attrs, std::string* reason) {
    const auto reject = [&](const char* message) {
        if (reason)
            *reason = message;
        return false;
    };
    std::vector<std::vector<int>> shapes;
    shapes.reserve(attrs.size());
    for (const auto& attr : attrs) {
        if (attr.type != RKNN_TENSOR_INT8)
            return reject(attr.type == RKNN_TENSOR_FLOAT16
                              ? "FP16 outputs retain the RKNN float compatibility path"
                              : "output type is not INT8");
        if (attr.fmt != RKNN_TENSOR_NCHW)
            return reject("INT8 output format is not NCHW");
        if (attr.qnt_type != RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC)
            return reject("INT8 output quantization is not affine asymmetric");
        if (!std::isfinite(attr.scale) || !(attr.scale > 0.0f) || attr.zp < -128 || attr.zp > 127)
            return reject("INT8 output quantization parameters are invalid");
        const size_t element_count = TensorAttrElementCount(attr);
        if (element_count == 0 || attr.size != element_count)
            return reject("INT8 output byte count does not match its compact shape");
        auto shape = TensorAttrShape(attr);
        if (shape.empty())
            return reject("INT8 output shape cannot be represented");
        shapes.push_back(std::move(shape));
    }
    RknnYolov8Layout layout;
    std::string adapter_error;
    if (!DetectRknnYolov8Layout(shapes, layout, adapter_error)) {
        if (reason)
            *reason = adapter_error;
        return false;
    }
    if (reason)
        reason->clear();
    return true;
}

static bool IsRknnBoundPackedInputCompatible(const rknn_tensor_attr& attr, const BlobDesc& desc,
                                             rknn_tensor_type type, int zero_point, std::string* reason) {
    const auto reject = [&](const char* message) {
        if (reason)
            *reason = message;
        return false;
    };
    if (desc.data_type != DATA_TYPE_INT8 || desc.data_format != DATA_FORMAT_NHWC || desc.dims.size() != 4 ||
        desc.dims[0] != 1 || desc.dims[1] <= 0 || desc.dims[2] <= 0 || desc.dims[3] <= 0) {
        return reject("bound input requires packed batch-1 INT8 NHWC data");
    }
    if (attr.n_dims != 4 || attr.fmt != RKNN_TENSOR_NHWC || attr.type != type)
        return reject("RKNN native input type or layout does not match the packed input");
    if (attr.qnt_type != RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC || attr.zp != zero_point ||
        !std::isfinite(attr.scale) || std::fabs(attr.scale - 0.00392157f) > 1e-7f) {
        return reject("RKNN native input quantization does not match the host fast path");
    }
    if (attr.dims[0] != 1 || attr.dims[1] != static_cast<uint32_t>(desc.dims[1]) ||
        attr.dims[2] != static_cast<uint32_t>(desc.dims[2]) ||
        attr.dims[3] != static_cast<uint32_t>(desc.dims[3])) {
        return reject("RKNN native input dimensions do not match the graph blob");
    }
    const uint32_t width_stride = attr.w_stride == 0 ? attr.dims[2] : attr.w_stride;
    if (width_stride < attr.dims[2])
        return reject("RKNN native input width stride is smaller than the tensor width");
    const uint64_t required  = static_cast<uint64_t>(attr.dims[1]) * width_stride * attr.dims[3];
    const uint64_t available = attr.size_with_stride == 0 ? attr.size : attr.size_with_stride;
    if (required == 0 || available < required)
        return reject("RKNN native input stride allocation is too small");
    if (reason)
        reason->clear();
    return true;
}

bool IsRknnBoundInt8InputCompatible(const rknn_tensor_attr& attr, const BlobDesc& desc, std::string* reason) {
    return IsRknnBoundPackedInputCompatible(attr, desc, RKNN_TENSOR_INT8, -128, reason);
}

bool IsRknnRgaBoundInputCompatible(const rknn_tensor_attr& attr, int height, int width, std::string* reason) {
    BlobDesc desc;
    desc.data_type   = DATA_TYPE_INT8;
    desc.data_format = DATA_FORMAT_NHWC;
    desc.dims        = {1, height, width, 3};
    if (attr.type == RKNN_TENSOR_UINT8)
        return IsRknnBoundPackedInputCompatible(attr, desc, RKNN_TENSOR_UINT8, 0, reason);
    return IsRknnBoundInt8InputCompatible(attr, desc, reason);
}

bool CopyRknnPackedInt8Input(const int8_t* source, size_t source_bytes, int8_t* destination,
                             size_t destination_bytes, int height, int width, int channels, int width_stride,
                             std::string* reason) {
    const auto reject = [&](const char* message) {
        if (reason)
            *reason = message;
        return false;
    };
    if (!source || !destination || height <= 0 || width <= 0 || channels <= 0)
        return reject("bound input copy received an invalid packed tensor");
    const int effective_stride = width_stride == 0 ? width : width_stride;
    if (effective_stride < width)
        return reject("bound input copy width stride is too small");
    const uint64_t row_bytes            = static_cast<uint64_t>(width) * channels;
    const uint64_t source_required      = static_cast<uint64_t>(height) * row_bytes;
    const uint64_t destination_required = static_cast<uint64_t>(height) * effective_stride * channels;
    if (source_required > source_bytes || destination_required > destination_bytes)
        return reject("bound input copy buffer is smaller than its tensor contract");
    if (effective_stride == width) {
        std::memcpy(destination, source, static_cast<size_t>(source_required));
    } else {
        const size_t source_row_bytes = static_cast<size_t>(row_bytes);
        const size_t destination_row_bytes =
            static_cast<size_t>(effective_stride) * static_cast<size_t>(channels);
        for (int row = 0; row < height; ++row) {
            std::memcpy(destination + static_cast<size_t>(row) * destination_row_bytes,
                        source + static_cast<size_t>(row) * source_row_bytes, source_row_bytes);
        }
    }
    if (reason)
        reason->clear();
    return true;
}

bool CopyRknnPackedNativeInt8ToUint8(const int8_t* source, size_t source_bytes, uint8_t* destination,
                                     size_t destination_bytes, int height, int width, int channels,
                                     int width_stride, std::string* reason) {
    const auto reject = [&](const char* message) {
        if (reason)
            *reason = message;
        return false;
    };
    if (!source || !destination || height <= 0 || width <= 0 || channels <= 0)
        return reject("UINT8 contract restore received an invalid packed tensor");
    const int effective_stride = width_stride == 0 ? width : width_stride;
    if (effective_stride < width)
        return reject("UINT8 contract restore width stride is too small");
    const uint64_t row_elements         = static_cast<uint64_t>(width) * channels;
    const uint64_t source_required      = static_cast<uint64_t>(height) * row_elements;
    const uint64_t destination_required = static_cast<uint64_t>(height) * effective_stride * channels;
    if (source_required > source_bytes || destination_required > destination_bytes)
        return reject("UINT8 contract restore buffer is smaller than its tensor contract");
    const size_t source_row_elements = static_cast<size_t>(row_elements);
    const size_t destination_stride  = static_cast<size_t>(effective_stride) * static_cast<size_t>(channels);
    for (int row = 0; row < height; ++row) {
        const auto* source_row = source + static_cast<size_t>(row) * source_row_elements;
        auto* destination_row  = destination + static_cast<size_t>(row) * destination_stride;
        for (size_t index = 0; index < source_row_elements; ++index)
            destination_row[index] = static_cast<uint8_t>(static_cast<int>(source_row[index]) + 128);
    }
    if (reason)
        reason->clear();
    return true;
}

bool ConvertRknnNormalizedFloatToUint8(const float* source, size_t source_count, uint8_t* destination,
                                       size_t destination_count, std::string* reason) {
    const auto reject = [&](const char* message) {
        if (reason)
            *reason = message;
        return false;
    };
    if (!source || !destination || source_count == 0 || destination_count < source_count)
        return reject("UINT8 contract conversion received an invalid tensor");
    for (size_t index = 0; index < source_count; ++index) {
        if (!std::isfinite(source[index]))
            return reject("UINT8 contract conversion received a non-finite value");
        destination[index] =
            static_cast<uint8_t>(std::lround(std::clamp(source[index], 0.0f, 1.0f) * 255.0f));
    }
    if (reason)
        reason->clear();
    return true;
}

bool RequantizeRknnPackedUint8ToInt8InPlace(uint8_t* data, size_t data_bytes, int height, int width,
                                            int channels, int width_stride, std::string* reason) {
    const auto reject = [&](const char* message) {
        if (reason)
            *reason = message;
        return false;
    };
    if (!data || height <= 0 || width <= 0 || channels <= 0)
        return reject("RGA bound input requantization received an invalid packed tensor");
    const int effective_stride = width_stride == 0 ? width : width_stride;
    if (effective_stride < width)
        return reject("RGA bound input requantization width stride is too small");
    const uint64_t required = static_cast<uint64_t>(height) * effective_stride * channels;
    if (required == 0 || required > data_bytes)
        return reject("RGA bound input requantization buffer is smaller than its tensor contract");
    const auto flip_sign_bits = [](uint8_t* bytes, size_t count) {
        size_t index = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        const uint8x16_t sign_bit = vdupq_n_u8(0x80);
        for (; index + 64 <= count; index += 64) {
            vst1q_u8(bytes + index, veorq_u8(vld1q_u8(bytes + index), sign_bit));
            vst1q_u8(bytes + index + 16, veorq_u8(vld1q_u8(bytes + index + 16), sign_bit));
            vst1q_u8(bytes + index + 32, veorq_u8(vld1q_u8(bytes + index + 32), sign_bit));
            vst1q_u8(bytes + index + 48, veorq_u8(vld1q_u8(bytes + index + 48), sign_bit));
        }
        for (; index + 16 <= count; index += 16)
            vst1q_u8(bytes + index, veorq_u8(vld1q_u8(bytes + index), sign_bit));
#endif
        for (; index < count; ++index)
            bytes[index] ^= 0x80;
    };

    const size_t row_bytes    = static_cast<size_t>(width) * static_cast<size_t>(channels);
    const size_t stride_bytes = static_cast<size_t>(effective_stride) * static_cast<size_t>(channels);
    if (row_bytes == stride_bytes) {
        flip_sign_bits(data, static_cast<size_t>(height) * row_bytes);
    } else {
        for (int row = 0; row < height; ++row)
            flip_sign_bits(data + static_cast<size_t>(row) * stride_bytes, row_bytes);
    }
    if (reason)
        reason->clear();
    return true;
}

const char* RknnRgaBoundRequantizeImplementation() {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    return "arm-neon-xor-sign-bit";
#else
    return "scalar-xor-sign-bit";
#endif
}

bool RknnFastOutputEnabled() {
    return EnvironmentFlag("COSMO_RKNN_FAST_OUTPUT", true);
}

bool RknnDirectCandidatesEnabled() {
    return EnvironmentFlag("COSMO_RKNN_DIRECT_CANDIDATES", true);
}

bool RknnBoundInputEnabled() {
    return EnvironmentFlag("COSMO_RKNN_BOUND_INPUT", true);
}

bool RknnRgaBoundInputEnabled() {
    return EnvironmentFlag("COSMO_RKNN_RGA_BOUND_INPUT", true);
}

RknnNetNode::RknnNetNode() : NetNode() {
    name = NodeTypeUtils::NodeTypeToStr(NodeType::NODE_NET).append("_0");
}

RknnNetNode::~RknnNetNode() {
    std::lock_guard<std::mutex> lock(mutex_);
    DestroyContext();
}

void RknnNetNode::DestroyContext() {
    ClearRgaBoundInputTarget();
    if (bound_input_memory_) {
        if (context_ != 0)
            rknn_destroy_mem(context_, bound_input_memory_);
        bound_input_memory_ = nullptr;
    }
    if (context_ != 0) {
        rknn_destroy(context_);
        context_ = 0;
    }
    input_attrs_.clear();
    tensor_input_indices_.clear();
    tensor_inputs_.clear();
    tensor_input_nhwc_.clear();
    output_attrs_.clear();
    std::vector<rknn_output>().swap(runtime_outputs_);
    std::vector<RknnYolov8Head>().swap(float_yolov8_heads_);
    std::vector<RknnYolov8QuantizedHead>().swap(quantized_yolov8_heads_);
    std::vector<int8_t>().swap(yolov8_candidate_scratch_.class_max);
    std::vector<int>().swap(yolov8_candidate_scratch_.class_ids);
    std::vector<int>().swap(yolov8_candidate_scratch_.active_points);
    model_data_.clear();
    std::vector<float>().swap(input_nhwc_);
    std::vector<uint8_t>().swap(input_uint8_);
    io_count_                 = {};
    output_adapter_contract_  = {};
    bound_input_attr_         = {};
    yolov8_heads_             = false;
    native_yolov8_outputs_    = false;
    detector_model_           = false;
    bound_input_eligible_     = true;
    rga_bound_input_eligible_ = true;
    bound_input_mode_         = BoundInputMode::None;
    yolov8_class_count_       = 0;
    yolov8_point_count_       = 0;
}

bool RknnNetNode::AllocateAndBindInputMemory(rknn_tensor_attr attr, BoundInputMode mode,
                                             std::string& reason) {
    if (bound_input_memory_) {
        reason = "RKNN input memory is already bound";
        return false;
    }
    const uint32_t bytes = attr.size_with_stride == 0 ? attr.size : attr.size_with_stride;
    auto* memory         = rknn_create_mem(context_, bytes);
    if (!memory || !memory->virt_addr || memory->size < bytes) {
        if (memory)
            rknn_destroy_mem(context_, memory);
        reason = "rknn_create_mem failed for the bound input";
        return false;
    }
    const int result = rknn_set_io_mem(context_, memory, &attr);
    if (result != RKNN_SUCC) {
        rknn_destroy_mem(context_, memory);
        reason = "rknn_set_io_mem failed with RKNN code " + std::to_string(result);
        return false;
    }
    bound_input_attr_   = attr;
    bound_input_memory_ = memory;
    bound_input_mode_   = mode;
    if (HasRgaBoundInput())
        PublishRgaBoundInputTarget();
    reason.clear();
    return true;
}

bool RknnNetNode::TryBindNativeInputMemory(const BlobDesc& desc, std::string& reason) {
    rknn_tensor_attr attr{};
    attr.index = 0;
    const auto query =
        input_sizes_.empty() ? RKNN_QUERY_NATIVE_INPUT_ATTR : RKNN_QUERY_CURRENT_NATIVE_INPUT_ATTR;
    int result = rknn_query(context_, query, &attr, sizeof(attr));
    if (result != RKNN_SUCC) {
        reason = "RKNN_QUERY_NATIVE_INPUT_ATTR failed with RKNN code " + std::to_string(result);
        return false;
    }
    if (!IsRknnBoundInt8InputCompatible(attr, desc, &reason))
        return false;
    attr.pass_through = 1;
    return AllocateAndBindInputMemory(attr, BoundInputMode::NativeInt8, reason);
}

bool RknnNetNode::TryBindRgaInputMemory(int height, int width, std::string& reason) {
    rknn_tensor_attr native_attr{};
    native_attr.index = 0;
    const auto query =
        input_sizes_.empty() ? RKNN_QUERY_NATIVE_INPUT_ATTR : RKNN_QUERY_CURRENT_NATIVE_INPUT_ATTR;
    int result = rknn_query(context_, query, &native_attr, sizeof(native_attr));
    if (result != RKNN_SUCC) {
        reason = "RKNN_QUERY_NATIVE_INPUT_ATTR failed with RKNN code " + std::to_string(result);
        return false;
    }
    if (!IsRknnRgaBoundInputCompatible(native_attr, height, width, &reason))
        return false;

    // RGA writes RGB bytes. For native INT8, Forward still needs to flip the sign bit.
    native_attr.pass_through = 1;
    const auto mode          = native_attr.type == RKNN_TENSOR_UINT8 ? BoundInputMode::RgaNativeUint8
                                                                     : BoundInputMode::RgaNativeInt8;
    return AllocateAndBindInputMemory(native_attr, mode, reason);
}

bool RknnNetNode::HasRgaBoundInput() const {
    return bound_input_mode_ == BoundInputMode::RgaNativeInt8 ||
           bound_input_mode_ == BoundInputMode::RgaNativeUint8;
}

void RknnNetNode::PublishRgaBoundInputTarget() {
    if (!shared_resource || !bound_input_memory_ || !HasRgaBoundInput()) {
        return;
    }
    auto& target           = shared_resource->rknn_bound_input_target;
    target.owner           = this;
    target.virtual_address = bound_input_memory_->virt_addr;
    target.fd              = bound_input_memory_->fd;
    target.bytes           = bound_input_memory_->size;
    target.height          = static_cast<int>(bound_input_attr_.dims[1]);
    target.width           = static_cast<int>(bound_input_attr_.dims[2]);
    target.channels        = static_cast<int>(bound_input_attr_.dims[3]);
    target.width_stride    = static_cast<int>(bound_input_attr_.w_stride == 0 ? bound_input_attr_.dims[2]
                                                                              : bound_input_attr_.w_stride);
    target.generation      = ++bound_input_generation_;
    target.frame_ready     = false;
}

void RknnNetNode::ClearRgaBoundInputTarget() {
    if (!shared_resource)
        return;
    if (shared_resource->rknn_bound_input_provider == this)
        shared_resource->rknn_bound_input_provider = nullptr;
    if (shared_resource->rknn_bound_input_target.owner == this)
        shared_resource->rknn_bound_input_target.Reset();
}

bool RknnNetNode::EnsureRgaBoundInput(int height, int width, std::string& reason) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (context_ == 0 || !IsRknnRgbUint8InputContract(input_contract_)) {
        reason = "RKNN RGB UINT8 input context is not initialized";
        return false;
    }
    if (!RknnBoundInputEnabled() || !RknnRgaBoundInputEnabled()) {
        reason = "RKNN RGA bound input is disabled";
        return false;
    }
    if (bound_input_memory_) {
        if (HasRgaBoundInput() && shared_resource && shared_resource->rknn_bound_input_target.owner == this &&
            shared_resource->rknn_bound_input_target.Matches(height, width)) {
            reason.clear();
            return true;
        }
        reason = "RKNN input was already bound by another input path";
        return false;
    }
    if (!rga_bound_input_eligible_) {
        reason = "RKNN RGA bound input was previously rejected";
        return false;
    }
    const bool bound = TryBindRgaInputMemory(height, width, reason);
    GetInferencePipelineMetrics().RecordRknnRgaBoundInputBind(bound);
    if (!bound) {
        rga_bound_input_eligible_ = false;
        return false;
    }
    const auto* transform = bound_input_mode_ == BoundInputMode::RgaNativeUint8
                                ? "native-uint8"
                                : RknnRgaBoundRequantizeImplementation();
    LOG_INFO("RKNN RGA input bound: implementation={} bytes={} width_stride={}", transform,
             bound_input_memory_->size, bound_input_attr_.w_stride);
    return true;
}

bool RknnNetNode::FillRgaBoundInput(uint64_t generation, const std::array<uint8_t, 3>& color,
                                    std::string& reason) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (context_ == 0 || !bound_input_memory_ || !HasRgaBoundInput() || !shared_resource) {
        reason = "RKNN RGB padding requires an active RGA-bound input";
        return false;
    }
    auto& target = shared_resource->rknn_bound_input_target;
    if (target.owner == this)
        target.frame_ready = false;
    const auto expected_stride = static_cast<int>(
        bound_input_attr_.w_stride == 0 ? bound_input_attr_.dims[2] : bound_input_attr_.w_stride);
    if (target.virtual_address != bound_input_memory_->virt_addr || target.fd != bound_input_memory_->fd ||
        target.bytes != bound_input_memory_->size || target.width_stride != expected_stride ||
        !target.Matches(static_cast<int>(bound_input_attr_.dims[1]),
                        static_cast<int>(bound_input_attr_.dims[2]))) {
        reason = "RKNN RGB padding target differs from the bound allocation";
        return false;
    }
    const auto sync = [&](bool from_device, std::string& sync_reason) {
        const auto started = MetricsClock::now();
        const int result =
            rknn_mem_sync(context_, bound_input_memory_,
                          from_device ? RKNN_MEMORY_SYNC_FROM_DEVICE : RKNN_MEMORY_SYNC_TO_DEVICE);
        GetInferencePipelineMetrics().RecordRknnBoundInputSync(ElapsedNanoseconds(started),
                                                               result == RKNN_SUCC);
        if (result != RKNN_SUCC) {
            sync_reason = std::string("RKNN RGB padding sync ") + (from_device ? "from" : "to") +
                          " device failed with RKNN code " + std::to_string(result);
            return false;
        }
        return true;
    };
    return FillRknnBoundRgbPadding(target, this, generation, color, sync, reason);
}

size_t RknnNetNode::TensorElementCount(const rknn_tensor_attr& attr) const {
    if (attr.n_elems != 0)
        return attr.n_elems;
    size_t count = 1;
    for (uint32_t index = 0; index < attr.n_dims; ++index) {
        if (attr.dims[index] == 0 ||
            count > std::numeric_limits<size_t>::max() / static_cast<size_t>(attr.dims[index]))
            return 0;
        count *= static_cast<size_t>(attr.dims[index]);
    }
    return count;
}

std::vector<int> RknnNetNode::TensorShape(const rknn_tensor_attr& attr) const {
    std::vector<int> shape;
    shape.reserve(attr.n_dims);
    for (uint32_t index = 0; index < attr.n_dims; ++index) {
        if (attr.dims[index] > static_cast<uint32_t>(std::numeric_limits<int>::max()))
            return {};
        shape.push_back(static_cast<int>(attr.dims[index]));
    }
    return shape;
}

Status RknnNetNode::QueryTensorAttributes() {
    int result = rknn_query(context_, RKNN_QUERY_IN_OUT_NUM, &io_count_, sizeof(io_count_));
    if (result != RKNN_SUCC)
        return RknnError("RKNN_QUERY_IN_OUT_NUM", result);
    if (io_count_.n_input == 0 || io_count_.n_input > 64 || io_count_.n_output == 0 ||
        io_count_.n_output > 64)
        return Status(COSMO_NN_ERR_UNSUPPORT_NET, "RKNN backend requires 1-64 inputs and 1-64 outputs");

    input_attrs_.resize(io_count_.n_input);
    for (uint32_t index = 0; index < io_count_.n_input; ++index) {
        input_attrs_[index]       = {};
        input_attrs_[index].index = index;
        result =
            rknn_query(context_, input_sizes_.empty() ? RKNN_QUERY_INPUT_ATTR : RKNN_QUERY_CURRENT_INPUT_ATTR,
                       &input_attrs_[index], sizeof(input_attrs_[index]));
        if (result != RKNN_SUCC)
            return RknnError("RKNN_QUERY_INPUT_ATTR", result);
    }

    output_attrs_.resize(io_count_.n_output);
    std::vector<std::vector<int>> output_shapes;
    output_shapes.reserve(io_count_.n_output);
    for (uint32_t index = 0; index < io_count_.n_output; ++index) {
        output_attrs_[index]       = {};
        output_attrs_[index].index = index;
        result                     = rknn_query(context_,
                            input_sizes_.empty() ? RKNN_QUERY_OUTPUT_ATTR : RKNN_QUERY_CURRENT_OUTPUT_ATTR,
                                                &output_attrs_[index], sizeof(output_attrs_[index]));
        if (result != RKNN_SUCC)
            return RknnError("RKNN_QUERY_OUTPUT_ATTR", result);
        auto shape = TensorShape(output_attrs_[index]);
        if (shape.empty() || TensorElementCount(output_attrs_[index]) == 0)
            return Status(COSMO_NN_ERR_UNSUPPORT_NET, "RKNN model contains an invalid output shape");
        output_shapes.push_back(std::move(shape));
    }
    runtime_outputs_.resize(output_attrs_.size());
    float_yolov8_heads_.reserve(output_attrs_.size());
    quantized_yolov8_heads_.reserve(output_attrs_.size());

    std::string adapter_error;
    if (!ResolveRknnOutputAdapter(output_shapes, output_adapter_contract_, adapter_error))
        return Status(COSMO_NN_ERR_UNSUPPORT_NET, adapter_error);
    yolov8_heads_ = IsRknnYolov8DflAdapter(output_adapter_contract_.kind);
    if (yolov8_heads_) {
        yolov8_class_count_ = output_adapter_contract_.class_count;
        yolov8_point_count_ = output_adapter_contract_.point_count;
    }
    std::string native_output_reason;
    native_yolov8_outputs_ =
        yolov8_heads_ && IsRknnNativeYolov8OutputCompatible(output_attrs_, &native_output_reason);
    if (yolov8_heads_ && !native_yolov8_outputs_) {
        LOG_INFO("RKNN YOLOv8 native INT8 output disabled: {}", native_output_reason);
    }
    const auto& input = input_attrs_.front();
    detector_model_   = yolov8_heads_ && input.n_dims == 4 && input.fmt == RKNN_TENSOR_NHWC &&
                      input.dims[0] == 1 && input.dims[1] == 640 && input.dims[2] == 640 &&
                      input.dims[3] == 3;
    return Status{COSMO_NN_OK};
}

Status RknnNetNode::PrepareInputSize() {
    if (input_sizes_.empty())
        return Status{COSMO_NN_OK};
    rknn_input_output_num count{};
    if (rknn_query(context_, RKNN_QUERY_IN_OUT_NUM, &count, sizeof(count)) != RKNN_SUCC ||
        count.n_input != 1 || count.n_output != 1)
        return Status(COSMO_NN_ERR_INVALID_CFG, "Dynamic YOLO26 expects one input and one output");
    rknn_tensor_attr input{};
    int result = rknn_query(context_, RKNN_QUERY_INPUT_ATTR, &input, sizeof(input));
    if (result != RKNN_SUCC)
        return RknnError("RKNN_QUERY_INPUT_ATTR", result);
    if (input.n_dims != 4 || (input.fmt != RKNN_TENSOR_NHWC && input.fmt != RKNN_TENSOR_NCHW))
        return Status(COSMO_NN_ERR_INVALID_CFG, "Dynamic detector requires a 4D image input");
    rknn_input_range range{};
    result = rknn_query(context_, RKNN_QUERY_INPUT_DYNAMIC_RANGE, &range, sizeof(range));
    if (result != RKNN_SUCC)
        return RknnError("RKNN_QUERY_INPUT_DYNAMIC_RANGE", result);
    if (range.n_dims != 4 || range.fmt != input.fmt)
        return Status(COSMO_NN_ERR_INVALID_CFG, "RKNN dynamic input layout is inconsistent");
    const int height_axis  = input.fmt == RKNN_TENSOR_NHWC ? 1 : 2;
    const int width_axis   = height_axis + 1;
    const int channel_axis = input.fmt == RKNN_TENSOR_NHWC ? 3 : 1;
    if (range.shape_number == 0 || range.shape_number > RKNN_MAX_DYNAMIC_SHAPE_NUM)
        return Status(COSMO_NN_ERR_INVALID_CFG, "RKNN model has no supported dynamic input sizes");
    for (const auto& size : input_sizes_) {
        bool found = false;
        for (uint32_t i = 0; i < range.shape_number; ++i) {
            const auto* dims = range.dyn_range[i];
            if (dims[0] == 1 && dims[channel_axis] == 3 &&
                dims[height_axis] == static_cast<uint32_t>(size.height) &&
                dims[width_axis] == static_cast<uint32_t>(size.width))
                found = true;
        }
        if (!found)
            return Status(COSMO_NN_ERR_INVALID_CFG, "Declared size is absent from the RKNN artifact");
    }
    input.dims[0]            = 1;
    input.dims[channel_axis] = 3;
    input.dims[height_axis]  = selected_input_size_.height;
    input.dims[width_axis]   = selected_input_size_.width;
    result                   = rknn_set_input_shapes(context_, 1, &input);
    if (result != RKNN_SUCC)
        return RknnError("rknn_set_input_shapes", result);
    return Status{COSMO_NN_OK};
}

Status RknnNetNode::LoadWeight(const char* data, size_t size) {
    if (!data || size == 0)
        return Status(COSMO_NN_ERR_LOAD_MODEL, "RKNN model data is empty");
    if (size > std::numeric_limits<uint32_t>::max())
        return Status(COSMO_NN_ERR_LOAD_MODEL, "RKNN model exceeds the runtime size limit");

    std::lock_guard<std::mutex> lock(mutex_);
    DestroyContext();
    try {
        model_data_.assign(reinterpret_cast<const unsigned char*>(data),
                           reinterpret_cast<const unsigned char*>(data) + size);
    } catch (const std::bad_alloc&) {
        return Status(COSMO_NN_ERR_OUT_OF_MEMORY, "Not enough memory to retain RKNN model data");
    }

    int result =
        rknn_init(&context_, model_data_.data(), static_cast<uint32_t>(model_data_.size()), 0, nullptr);
    if (result != RKNN_SUCC) {
        DestroyContext();
        return RknnError("rknn_init", result);
    }
    return InitializeLoadedContext(NextModelContextSequence(ModelFingerprint(model_data_)));
}

Status RknnNetNode::AttachOwnedContext(rknn_context context, uint64_t model_fingerprint) {
    if (context == 0)
        return Status(COSMO_NN_ERR_LOAD_MODEL, "Protected RKNN context is invalid");
    std::lock_guard<std::mutex> lock(mutex_);
    DestroyContext();
    context_ = context;
    model_data_.clear();
    return InitializeLoadedContext(NextModelContextSequence(model_fingerprint));
}

Status RknnNetNode::InitializeLoadedContext(uint64_t context_sequence) {
    if (input_contract_ == kGroundingDinoRknnContract) {
        auto registered = RegisterDinoGridSample(context_);
        if (!registered) {
            DestroyContext();
            return registered;
        }
    }
    int result                = RKNN_SUCC;
    bool core_mode_valid      = true;
    const char* core_mode_env = std::getenv("COSMO_RKNN_CORE_MODE");
    const auto core_mode      = ParseRknnCoreMode(core_mode_env ? core_mode_env : "auto", &core_mode_valid);
    if (!core_mode_valid) {
        LOG_WARN("Invalid COSMO_RKNN_CORE_MODE value:{}, fallback:auto", core_mode_env ? core_mode_env : "");
    }
    const auto core_mask           = ResolveRknnCoreMask(core_mode, context_sequence);
    const bool configure_core_mask = ShouldConfigureRknnCoreMask(core_mode);
    if (configure_core_mask) {
        result = rknn_set_core_mask(context_, core_mask);
        if (result != RKNN_SUCC) {
            DestroyContext();
            return RknnError("rknn_set_core_mask", result);
        }
    }

    rknn_sdk_version version{};
    result = rknn_query(context_, RKNN_QUERY_SDK_VERSION, &version, sizeof(version));
    if (result != RKNN_SUCC) {
        DestroyContext();
        return RknnError("RKNN_QUERY_SDK_VERSION", result);
    }
    auto status = PrepareInputSize();
    if (status)
        status = QueryTensorAttributes();
    if (!status) {
        DestroyContext();
        return status;
    }
    if (network_input_names.size() != io_count_.n_input) {
        DestroyContext();
        return Status(COSMO_NN_ERR_INVALID_CFG, "RKNN input count does not match config.json");
    }
    if (io_count_.n_input > 1) {
        // RKNN indices need not follow the config order used to wire the graph.
        tensor_inputs_.resize(io_count_.n_input);
        tensor_input_nhwc_.resize(io_count_.n_input);
        for (const auto& attr : input_attrs_) {
            const auto it = std::find(network_input_names.begin(), network_input_names.end(), attr.name);
            if (it == network_input_names.end()) {
                DestroyContext();
                return Status(COSMO_NN_ERR_INVALID_CFG, "RKNN tensor input name does not match config.json");
            }
            const auto index = static_cast<size_t>(it - network_input_names.begin());
            if (std::find(tensor_input_indices_.begin(), tensor_input_indices_.end(), index) !=
                tensor_input_indices_.end()) {
                DestroyContext();
                return Status(COSMO_NN_ERR_INVALID_CFG, "RKNN tensor input names must be unique");
            }
            tensor_input_indices_.push_back(index);
        }
    }
    const size_t logical_outputs = yolov8_heads_ ? 1 : io_count_.n_output;
    if (network_output_names.size() != logical_outputs) {
        DestroyContext();
        return Status(COSMO_NN_ERR_INVALID_CFG, "RKNN logical output count does not match config.json");
    }
    // Publish the graph-local capability endpoint independently of admission.
    // EnsureRgaBoundInput remains the single authority for the model contract,
    // runtime tensor attributes, and allocation/binding decision. Conditional
    // publication hides the rejection reason from an otherwise compatible
    // producer and lets the later generic copy path win silently.
    if (io_count_.n_input == 1 && shared_resource && shared_resource->rknn_rga_binding_allowed)
        shared_resource->rknn_bound_input_provider = this;

    LOG_INFO(
        "RKNN model loaded: api={} driver={} inputs={} runtime_outputs={} logical_outputs={} "
        "output_adapter={} native_int8_output={} rgb_uint8_input_contract={} core_mode={} core_mask={} "
        "core_mask_applied={} context_sequence={}",
        version.api_version, version.drv_version, io_count_.n_input, io_count_.n_output, logical_outputs,
        RknnOutputAdapterName(output_adapter_contract_.kind), native_yolov8_outputs_,
        IsRknnRgbUint8InputContract(input_contract_), RknnCoreModeName(core_mode),
        static_cast<int>(core_mask), configure_core_mask, context_sequence);
    return Status{COSMO_NN_OK};
}

DeviceType RknnNetNode::GetTopBlobDeviceType() {
    return DEVICE_NAIVE;
}

Status RknnNetNode::InferTopShapes() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (context_ == 0)
        return Status(COSMO_NN_ERR_GRAPH_NOT_INIT, "RKNN context is not initialized");
    top_blob_shapes.clear();
    top_blob_data_types.clear();
    if (yolov8_heads_) {
        top_blob_shapes.push_back({1, 4 + yolov8_class_count_, yolov8_point_count_});
        top_blob_data_types.push_back(DATA_TYPE_FLOAT);
        return Status{COSMO_NN_OK};
    }
    for (const auto& attr : output_attrs_) {
        auto shape = TensorShape(attr);
        if (shape.empty())
            return Status(COSMO_NN_ERR_UNSUPPORT_NET, "RKNN output shape cannot be represented");
        top_blob_shapes.push_back(std::move(shape));
        // rknn_outputs_get(want_float=1) always materializes float output.
        top_blob_data_types.push_back(DATA_TYPE_FLOAT);
    }
    return Status{COSMO_NN_OK};
}

Status RknnNetNode::PrepareInput(Blob& blob, const rknn_tensor_attr& attr, std::vector<float>& nhwc,
                                 int& height, int& width) const {
    const auto& desc  = blob.GetBlobDesc();
    const auto handle = blob.GetHandle();
    if (!handle.base || desc.data_type != DATA_TYPE_FLOAT || desc.data_format != DATA_FORMAT_NCHW ||
        desc.dims.empty() || desc.dims.front() != 1 || attr.n_dims != 4 || attr.dims[0] != 1)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN input must be a non-empty batch-1 float tensor");

    auto shape = TensorShape(attr);
    if (shape.size() != 4 || BlobElementCount(desc) != TensorElementCount(attr))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN input shape does not match the model");
    if (attr.fmt == RKNN_TENSOR_NHWC)
        std::rotate(shape.begin() + 1, shape.end() - 1, shape.end());
    else if (attr.fmt != RKNN_TENSOR_NCHW)
        return Status(COSMO_NN_ERR_UNSUPPORT_NET, "RKNN input format must be NCHW or NHWC");

    if (desc.dims != shape && (io_count_.n_input == 1 || !MatchesRknnPaddedTensorShape(desc.dims, shape)))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN tensor dimensions do not match the graph");
    const int channels = shape[1];
    height             = shape[2];
    width              = shape[3];
    if (channels <= 0 || height <= 0 || width <= 0)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN tensor requires positive dimensions");
    if (io_count_.n_input == 1 && channels != 3)
        return Status(COSMO_NN_ERR_UNSUPPORT_NET, "RKNN CV backend currently requires three channels");

    const size_t plane = static_cast<size_t>(height) * static_cast<size_t>(width);
    try {
        nhwc.resize(plane * static_cast<size_t>(channels));
    } catch (const std::bad_alloc&) {
        return Status(COSMO_NN_ERR_OUT_OF_MEMORY, "Not enough memory for RKNN NCHW-to-NHWC copy");
    }
    const auto* source = static_cast<const float*>(handle.base);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const size_t pixel = static_cast<size_t>(y) * static_cast<size_t>(width) + x;
            for (int channel = 0; channel < channels; ++channel)
                nhwc[pixel * static_cast<size_t>(channels) + channel] =
                    source[static_cast<size_t>(channel) * plane + pixel];
        }
    }
    return Status{COSMO_NN_OK};
}

Status RknnNetNode::PrepareNativeCompatibilityInput(const Blob& blob, std::vector<float>& nhwc, int& height,
                                                    int& width) const {
    auto& mutable_blob = const_cast<Blob&>(blob);
    const auto desc    = mutable_blob.GetBlobDesc();
    const auto handle  = mutable_blob.GetHandle();
    if (!handle.base || desc.data_type != DATA_TYPE_INT8 || desc.data_format != DATA_FORMAT_NHWC ||
        desc.dims.size() != 4 || desc.dims[0] != 1 || desc.dims[1] <= 0 || desc.dims[2] <= 0 ||
        desc.dims[3] != 3 || BlobElementCount(desc) != TensorElementCount(input_attrs_[0])) {
        return Status(COSMO_NN_ERR_INVALID_INPUT,
                      "RKNN native compatibility input must be batch-1 NHWC int8");
    }
    height           = desc.dims[1];
    width            = desc.dims[2];
    const auto count = BlobElementCount(desc);
    try {
        nhwc.resize(count);
    } catch (const std::bad_alloc&) {
        return Status(COSMO_NN_ERR_OUT_OF_MEMORY,
                      "Not enough memory for RKNN native-input compatibility fallback");
    }
    const auto* source              = static_cast<const int8_t*>(handle.base);
    constexpr float kNormalizeScale = 0.00392157f;
    for (size_t index = 0; index < count; ++index)
        nhwc[index] = static_cast<float>(static_cast<int>(source[index]) + 128) * kNormalizeScale;
    return Status{COSMO_NN_OK};
}

Status RknnNetNode::SetImageInput(Blob& blob, int& input_height, int& input_width) {
    const auto scope            = detector_model_ ? RknnModelScope::Detector : RknnModelScope::Other;
    bool native_int8            = false;
    bool uint8_contract_input   = false;
    bool compatibility_fallback = false;
    rknn_input input{};
    input.index                 = 0;
    const auto prepare_started  = MetricsClock::now();
    const auto input_desc       = blob.GetBlobDesc();
    const bool rga_native_uint8 = bound_input_mode_ == BoundInputMode::RgaNativeUint8;
    bool rga_bound_frame        = false;
    if (shared_resource && shared_resource->rknn_bound_input_target.frame_ready &&
        shared_resource->rknn_bound_input_target.owner == this) {
        auto& target            = shared_resource->rknn_bound_input_target;
        target.frame_ready      = false;
        const bool blob_matches = input_desc.data_type == DATA_TYPE_INT8 &&
                                  input_desc.data_format == DATA_FORMAT_NHWC &&
                                  input_desc.image_format == IMAGE_RGB && input_desc.dims.size() == 4 &&
                                  input_desc.dims[0] == 1 && input_desc.dims[1] == target.height &&
                                  input_desc.dims[2] == target.width && input_desc.dims[3] == 3;
        if (target.owner != this || !HasRgaBoundInput() || !blob_matches ||
            target.generation != bound_input_generation_ ||
            !target.Matches(input_desc.dims[1], input_desc.dims[2])) {
            return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN RGA bound input frame has a stale target");
        }
        input_height    = target.height;
        input_width     = target.width;
        rga_bound_frame = true;
    }
    Status prepare_status;
    if (rga_bound_frame) {
        prepare_status = COSMO_NN_OK;
    } else if (input_desc.data_type == DATA_TYPE_INT8 && input_desc.data_format == DATA_FORMAT_NHWC) {
        // An RGA rejection may happen after rknn_set_io_mem. Prepare this frame
        // against the actual bound tensor, even if its logical attr differs.
        const auto& attr = bound_input_memory_ ? bound_input_attr_ : input_attrs_[0];
        native_int8      = rga_native_uint8
                               ? input_desc.image_format == IMAGE_RGB && input_desc.dims.size() == 4 &&
                                input_desc.dims[0] == 1 && input_desc.dims[3] == 3 &&
                                IsRknnRgaBoundInputCompatible(attr, input_desc.dims[1], input_desc.dims[2])
                               : IsRknnNativeInt8InputCompatible(attr, input_desc);
        if (native_int8) {
            const auto count = BlobElementCount(input_desc);
            if (!blob.GetHandle().base || count == 0 || count > std::numeric_limits<uint32_t>::max()) {
                prepare_status =
                    Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN native input exceeds runtime size limit");
            } else {
                input.buf          = blob.GetHandle().base;
                input.size         = static_cast<uint32_t>(count);
                input.pass_through = 1;
                input.type         = RKNN_TENSOR_INT8;
                input.fmt          = RKNN_TENSOR_NHWC;
                input_height       = input_desc.dims[1];
                input_width        = input_desc.dims[2];
                prepare_status     = COSMO_NN_OK;
            }
        } else if (IsRknnRgbUint8InputContract(input_contract_)) {
            const auto count = BlobElementCount(input_desc);
            if (!blob.GetHandle().base || count == 0 || count > std::numeric_limits<uint32_t>::max()) {
                prepare_status = Status(COSMO_NN_ERR_INVALID_INPUT,
                                        "RKNN UINT8 contract input exceeds runtime size limit");
            } else {
                try {
                    input_uint8_.resize(count);
                } catch (const std::bad_alloc&) {
                    return Status(COSMO_NN_ERR_OUT_OF_MEMORY,
                                  "Not enough memory for RKNN UINT8 contract input");
                }
                std::string conversion_reason;
                const bool converted = CopyRknnPackedNativeInt8ToUint8(
                    static_cast<const int8_t*>(blob.GetHandle().base), count, input_uint8_.data(),
                    input_uint8_.size(), input_desc.dims[1], input_desc.dims[2], input_desc.dims[3],
                    input_desc.dims[2], &conversion_reason);
                if (!converted) {
                    prepare_status = Status(COSMO_NN_ERR_INVALID_INPUT, conversion_reason);
                } else {
                    input_height         = input_desc.dims[1];
                    input_width          = input_desc.dims[2];
                    uint8_contract_input = true;
                    prepare_status       = COSMO_NN_OK;
                }
            }
        } else {
            compatibility_fallback = true;
            prepare_status = PrepareNativeCompatibilityInput(blob, input_nhwc_, input_height, input_width);
        }
    } else {
        prepare_status = PrepareInput(blob, input_attrs_.front(), input_nhwc_, input_height, input_width);
        if (prepare_status && IsRknnRgbUint8InputContract(input_contract_)) {
            try {
                input_uint8_.resize(input_nhwc_.size());
            } catch (const std::bad_alloc&) {
                return Status(COSMO_NN_ERR_OUT_OF_MEMORY, "Not enough memory for RKNN UINT8 contract input");
            }
            std::string conversion_reason;
            if (!ConvertRknnNormalizedFloatToUint8(input_nhwc_.data(), input_nhwc_.size(),
                                                   input_uint8_.data(), input_uint8_.size(),
                                                   &conversion_reason)) {
                prepare_status = Status(COSMO_NN_ERR_INVALID_INPUT, conversion_reason);
            } else {
                uint8_contract_input = true;
            }
        }
    }
    GetInferencePipelineMetrics().RecordRknnPrepare(ElapsedNanoseconds(prepare_started), scope);
    if (!prepare_status)
        return prepare_status;
    if (uint8_contract_input) {
        input.buf          = input_uint8_.data();
        input.size         = static_cast<uint32_t>(input_uint8_.size());
        input.pass_through = 0;
        input.type         = RKNN_TENSOR_UINT8;
        input.fmt          = RKNN_TENSOR_NHWC;
    } else if (!native_int8 && !rga_bound_frame) {
        if (input_nhwc_.size() > std::numeric_limits<uint32_t>::max() / sizeof(float))
            return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN input exceeds the runtime size limit");
        input.buf          = input_nhwc_.data();
        input.size         = static_cast<uint32_t>(input_nhwc_.size() * sizeof(float));
        input.pass_through = 0;
        input.type         = RKNN_TENSOR_FLOAT32;
        // Runtime 2.3.2 silently rejects source NCHW on this model path while
        // reporting success. The graph boundary copy above makes NHWC explicit.
        input.fmt = RKNN_TENSOR_NHWC;
    }
    bool use_bound_input = rga_bound_frame;
    if (bound_input_memory_ && !native_int8 && !rga_bound_frame) {
        return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN bound input cannot accept a non-native tensor");
    }
    if (native_int8 && !bound_input_memory_ && bound_input_eligible_ && RknnBoundInputEnabled()) {
        std::string bind_reason;
        const bool bound = TryBindNativeInputMemory(input_desc, bind_reason);
        GetInferencePipelineMetrics().RecordRknnBoundInputBind(bound);
        if (bound) {
            LOG_INFO("RKNN bound input enabled: bytes={} fd={} width_stride={}", bound_input_memory_->size,
                     bound_input_memory_->fd, bound_input_attr_.w_stride);
        } else {
            bound_input_eligible_ = false;
            LOG_WARN("RKNN bound input unavailable; retaining rknn_inputs_set path: {}", bind_reason);
        }
    }
    const bool runtime_uint8_contract = uint8_contract_input || rga_native_uint8;
    if (!rga_bound_frame)
        GetInferencePipelineMetrics().RecordRknnInputFormat(native_int8 && !runtime_uint8_contract,
                                                            compatibility_fallback, runtime_uint8_contract);
    if (native_int8 && bound_input_memory_) {
        std::string copy_reason;
        const auto copy_started   = MetricsClock::now();
        const size_t source_bytes = input.size;
        const auto* source        = static_cast<const int8_t*>(input.buf);
        const auto stride         = static_cast<int>(bound_input_attr_.w_stride);
        const bool copied =
            rga_native_uint8
                ? CopyRknnPackedNativeInt8ToUint8(
                      source, source_bytes, static_cast<uint8_t*>(bound_input_memory_->virt_addr),
                      bound_input_memory_->size, input_height, input_width, 3, stride, &copy_reason)
                : CopyRknnPackedInt8Input(
                      source, source_bytes, static_cast<int8_t*>(bound_input_memory_->virt_addr),
                      bound_input_memory_->size, input_height, input_width, 3, stride, &copy_reason);
        GetInferencePipelineMetrics().RecordRknnBoundInputCopy(ElapsedNanoseconds(copy_started),
                                                               copied ? source_bytes : 0, copied);
        if (!copied)
            return Status(COSMO_NN_ERR_INVALID_INPUT, copy_reason);
        const auto sync_started = MetricsClock::now();
        const int sync_result   = rknn_mem_sync(context_, bound_input_memory_, RKNN_MEMORY_SYNC_TO_DEVICE);
        GetInferencePipelineMetrics().RecordRknnBoundInputSync(ElapsedNanoseconds(sync_started),
                                                               sync_result == RKNN_SUCC);
        if (sync_result != RKNN_SUCC)
            return RknnError("rknn_mem_sync", sync_result);
        GetInferencePipelineMetrics().RecordRknnBoundInputFrame();
        use_bound_input = true;
    }
    if (rga_bound_frame && !rga_native_uint8) {
        const auto sync_from_started = MetricsClock::now();
        int sync_result = rknn_mem_sync(context_, bound_input_memory_, RKNN_MEMORY_SYNC_FROM_DEVICE);
        GetInferencePipelineMetrics().RecordRknnBoundInputSync(ElapsedNanoseconds(sync_from_started),
                                                               sync_result == RKNN_SUCC);
        if (sync_result != RKNN_SUCC)
            return RknnError("rknn_mem_sync from device", sync_result);

        std::string requantize_reason;
        const auto requantize_started = MetricsClock::now();
        const bool requantized        = RequantizeRknnPackedUint8ToInt8InPlace(
            static_cast<uint8_t*>(bound_input_memory_->virt_addr), bound_input_memory_->size, input_height,
            input_width, 3, static_cast<int>(bound_input_attr_.w_stride), &requantize_reason);
        GetInferencePipelineMetrics().RecordRknnRgaBoundInputRequantize(
            ElapsedNanoseconds(requantize_started), requantized);
        if (!requantized)
            return Status(COSMO_NN_ERR_INVALID_INPUT, requantize_reason);

        const auto sync_to_started = MetricsClock::now();
        sync_result                = rknn_mem_sync(context_, bound_input_memory_, RKNN_MEMORY_SYNC_TO_DEVICE);
        GetInferencePipelineMetrics().RecordRknnBoundInputSync(ElapsedNanoseconds(sync_to_started),
                                                               sync_result == RKNN_SUCC);
        if (sync_result != RKNN_SUCC)
            return RknnError("rknn_mem_sync to device", sync_result);
    }
    if (rga_bound_frame)
        GetInferencePipelineMetrics().RecordRknnRgaBoundInputFrame(rga_native_uint8);
    int result = RKNN_SUCC;
    if (!use_bound_input) {
        bound_input_eligible_         = false;
        const auto inputs_set_started = MetricsClock::now();
        result                        = rknn_inputs_set(context_, 1, &input);
        GetInferencePipelineMetrics().RecordRknnInputsSet(ElapsedNanoseconds(inputs_set_started), scope);
        if (result != RKNN_SUCC)
            return RknnError("rknn_inputs_set", result);
    }
    return Status{COSMO_NN_OK};
}

Status RknnNetNode::SetTensorInputs(const std::vector<std::shared_ptr<Blob>>& blobs) {
    for (size_t i = 0; i < input_attrs_.size(); ++i) {
        const auto& attr   = input_attrs_[i];
        auto& blob         = *blobs[tensor_input_indices_[i]];
        const auto& desc   = blob.GetBlobDesc();
        auto& input        = tensor_inputs_[i];
        const size_t count = BlobElementCount(desc);
        if (!UsesHostMemory(desc.device_type) || count == 0 || count != TensorElementCount(attr) ||
            count > std::numeric_limits<uint32_t>::max() / sizeof(float))
            return Status(COSMO_NN_ERR_INVALID_INPUT,
                          "Invalid RKNN tensor: " + network_input_names[tensor_input_indices_[i]]);
        input       = {};
        input.index = attr.index;
        input.size  = static_cast<uint32_t>(count * sizeof(float));
        if (desc.data_type == DATA_TYPE_INT32) {
            input.buf = blob.GetHandle().base;
            if (!input.buf || !IsRknnInt32InputCompatible(attr, desc))
                return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN integer input type or shape mismatch: " +
                                                              network_input_names[tensor_input_indices_[i]]);
            input.type = RKNN_TENSOR_INT32;
            input.fmt  = attr.fmt;
            continue;
        }
        if (desc.data_type != DATA_TYPE_FLOAT)
            return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN multi-input tensors must be float32 or int32");
        input.type = RKNN_TENSOR_FLOAT32;
        if (attr.n_dims == 4 && attr.fmt != RKNN_TENSOR_UNDEFINED) {
            // Runtime 2.3.2 accepts NHWC source data on the float conversion path.
            int height = 0, width = 0;
            auto status = PrepareInput(blob, attr, tensor_input_nhwc_[i], height, width);
            if (!status)
                return status;
            input.fmt = RKNN_TENSOR_NHWC;
            input.buf = tensor_input_nhwc_[i].data();
        } else {
            if (TensorShape(attr) != desc.dims || !blob.GetHandle().base)
                return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN tensor shape or data mismatch: " +
                                                              network_input_names[tensor_input_indices_[i]]);
            input.fmt = attr.fmt;
            input.buf = blob.GetHandle().base;
        }
    }
    const auto start = MetricsClock::now();
    const int result = rknn_inputs_set(context_, io_count_.n_input, tensor_inputs_.data());
    GetInferencePipelineMetrics().RecordRknnInputsSet(ElapsedNanoseconds(start), RknnModelScope::Other);
    return result == RKNN_SUCC ? Status{COSMO_NN_OK} : RknnError("rknn_inputs_set", result);
}

Status RknnNetNode::Forward(std::vector<std::shared_ptr<Blob>>& bottom_blobs,
                            std::vector<std::shared_ptr<Blob>>& top_blobs) {
    const auto mutex_wait_started = MetricsClock::now();
    std::unique_lock<std::mutex> lock(mutex_);
    const auto scope = detector_model_ ? RknnModelScope::Detector : RknnModelScope::Other;
    GetInferencePipelineMetrics().RecordRknnMutexWait(ElapsedNanoseconds(mutex_wait_started), scope);
    if (context_ == 0)
        return Status(COSMO_NN_ERR_GRAPH_NOT_INIT, "RKNN context is not initialized");
    if (bottom_blobs.size() != input_attrs_.size() ||
        std::any_of(bottom_blobs.begin(), bottom_blobs.end(), [](const auto& blob) { return !blob; }))
        return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN input blobs do not match the model");
    const size_t logical_outputs = yolov8_heads_ ? 1 : output_attrs_.size();
    if (top_blobs.size() != logical_outputs)
        return Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN output blob count mismatch");
    if (yolov8_heads_ && shared_resource)
        shared_resource->yolov8_candidate_batch.Reset();

    timer.Start();
    const auto forward_started = MetricsClock::now();
    const auto finish          = [&](Status status) -> Status {
        timer.Stop();
        GetInferencePipelineMetrics().RecordRknnForward(ElapsedNanoseconds(forward_started), bool(status),
                                                                 scope);
        return status;
    };
    int input_height = 0, input_width = 0;
    auto input_status = bottom_blobs.size() == 1
                            ? SetImageInput(*bottom_blobs.front(), input_height, input_width)
                            : SetTensorInputs(bottom_blobs);
    if (!input_status)
        return finish(input_status);
    const auto run_started = MetricsClock::now();
    int result             = rknn_run(context_, nullptr);
    GetInferencePipelineMetrics().RecordRknnRun(ElapsedNanoseconds(run_started), scope);
    if (result != RKNN_SUCC)
        return finish(RknnError("rknn_run", result));

    const bool native_yolov8_output = native_yolov8_outputs_ && RknnFastOutputEnabled();
    const bool direct_yolov8_candidates =
        native_yolov8_output && RknnDirectCandidatesEnabled() && shared_resource &&
        shared_resource->yolov8_direct_postprocess.configured &&
        shared_resource->yolov8_direct_postprocess.input_width == input_width &&
        shared_resource->yolov8_direct_postprocess.input_height == input_height;
    if (shared_resource)
        shared_resource->prefer_yolov8_class_major_scan = native_yolov8_output && !direct_yolov8_candidates;
    auto& outputs = runtime_outputs_;
    std::fill(outputs.begin(), outputs.end(), rknn_output{});
    for (uint32_t index = 0; index < outputs.size(); ++index) {
        outputs[index].index       = index;
        outputs[index].want_float  = native_yolov8_output ? 0 : 1;
        outputs[index].is_prealloc = 0;
    }
    OutputGuard output_guard(context_, outputs);
    const auto outputs_get_started = MetricsClock::now();
    result = rknn_outputs_get(context_, static_cast<uint32_t>(outputs.size()), outputs.data(), nullptr);
    GetInferencePipelineMetrics().RecordRknnOutputsGet(ElapsedNanoseconds(outputs_get_started), scope);
    if (result != RKNN_SUCC)
        return finish(RknnError("rknn_outputs_get", result));
    output_guard.Activate();

    uint64_t output_bytes = 0;
    for (const auto& output : outputs)
        output_bytes += output.size;
    GetInferencePipelineMetrics().RecordRknnOutputFormat(native_yolov8_output, output_bytes,
                                                         yolov8_heads_ && !native_yolov8_outputs_);

    const auto output_transform_started = MetricsClock::now();
    const auto release_outputs          = [&]() {
        const auto release_started = MetricsClock::now();
        const int release_result   = output_guard.Release();
        GetInferencePipelineMetrics().RecordRknnOutputsRelease(ElapsedNanoseconds(release_started), scope);
        return release_result;
    };
    const auto finish_output_error = [&](Status status) -> Status {
        GetInferencePipelineMetrics().RecordRknnOutputTransform(ElapsedNanoseconds(output_transform_started),
                                                                scope);
        release_outputs();
        return finish(status);
    };
    if (yolov8_heads_) {
        auto top_desc          = top_blobs[0]->GetBlobDesc();
        const size_t top_count = BlobElementCount(top_desc);
        if (!top_blobs[0]->GetHandle().base || top_desc.data_type != DATA_TYPE_FLOAT)
            return finish_output_error(Status(COSMO_NN_ERR_INVALID_INPUT, "RKNN YOLOv8 top blob is invalid"));
        std::string adapter_error;
        if (native_yolov8_output) {
            auto& heads = quantized_yolov8_heads_;
            heads.clear();
            for (size_t index = 0; index < outputs.size(); ++index) {
                if (!outputs[index].buf || outputs[index].size != output_attrs_[index].size) {
                    return finish_output_error(
                        Status(COSMO_NN_ERR_NET, "RKNN returned an invalid native YOLOv8 output buffer"));
                }
                heads.push_back({static_cast<const int8_t*>(outputs[index].buf), outputs[index].size,
                                 TensorShape(output_attrs_[index]), output_attrs_[index].zp,
                                 output_attrs_[index].scale});
            }
            if (direct_yolov8_candidates) {
                auto& candidate_batch = shared_resource->yolov8_candidate_batch;
                const auto& config    = shared_resource->yolov8_direct_postprocess;
                RknnYolov8CandidateTiming timing;
                const bool decoded = DecodeRknnYolov8QuantizedCandidates(
                    heads, input_height, input_width, config.confidence_threshold, yolov8_candidate_scratch_,
                    candidate_batch.candidates, adapter_error, &timing);
                GetInferencePipelineMetrics().RecordRknnYolov8Transform(timing.dfl_nanoseconds,
                                                                        timing.class_nanoseconds);
                GetInferencePipelineMetrics().RecordRknnYolov8DirectCandidates(
                    decoded, timing.points_scanned, timing.points_decoded,
                    decoded ? top_count * sizeof(float) : 0, timing.score_sum_points_rejected);
                if (!decoded)
                    return finish_output_error(Status(COSMO_NN_ERR_NET, adapter_error));
                candidate_batch.ready = true;
            } else {
                RknnYolov8TransformTiming timing;
                const bool reconstructed = ReconstructRknnYolov8Quantized(
                    heads, input_height, input_width, static_cast<float*>(top_blobs[0]->GetHandle().base),
                    top_count, adapter_error, &timing);
                GetInferencePipelineMetrics().RecordRknnYolov8Transform(timing.dfl_nanoseconds,
                                                                        timing.class_nanoseconds);
                if (!reconstructed)
                    return finish_output_error(Status(COSMO_NN_ERR_NET, adapter_error));
            }
        } else {
            auto& heads = float_yolov8_heads_;
            heads.clear();
            for (size_t index = 0; index < outputs.size(); ++index) {
                if (!outputs[index].buf || outputs[index].size % sizeof(float) != 0) {
                    return finish_output_error(
                        Status(COSMO_NN_ERR_NET, "RKNN returned an invalid YOLOv8 output buffer"));
                }
                heads.push_back({static_cast<const float*>(outputs[index].buf),
                                 outputs[index].size / sizeof(float), TensorShape(output_attrs_[index])});
            }
            if (!ReconstructRknnYolov8(heads, input_height, input_width,
                                       static_cast<float*>(top_blobs[0]->GetHandle().base), top_count,
                                       adapter_error)) {
                return finish_output_error(Status(COSMO_NN_ERR_NET, adapter_error));
            }
        }
    } else {
        for (size_t index = 0; index < outputs.size(); ++index) {
            auto desc          = top_blobs[index]->GetBlobDesc();
            const size_t count = BlobElementCount(desc);
            if (!top_blobs[index]->GetHandle().base || desc.data_type != DATA_TYPE_FLOAT ||
                !outputs[index].buf || outputs[index].size != count * sizeof(float)) {
                return finish_output_error(
                    Status(COSMO_NN_ERR_NET, "RKNN output size does not match the graph blob"));
            }
            std::memcpy(top_blobs[index]->GetHandle().base, outputs[index].buf, outputs[index].size);
        }
    }
    GetInferencePipelineMetrics().RecordRknnOutputTransform(ElapsedNanoseconds(output_transform_started),
                                                            scope);
    result = release_outputs();
    if (result != RKNN_SUCC)
        return finish(RknnError("rknn_outputs_release", result));
    return finish(Status{COSMO_NN_OK});
}

}  // namespace cosmo::nn

#endif  // COSMO_NN_USE_RKNN_BACKEND
