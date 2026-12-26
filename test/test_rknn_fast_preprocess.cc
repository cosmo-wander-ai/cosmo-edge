#include "catch_amalgamated.hpp"

#if defined(COSMO_NN_USE_RKNN_BACKEND) && defined(COSMO_MEDIA_USE_ROCKCHIP_BACKEND)

#include <rockchip/mpp_buffer.h>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <numeric>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nn/core/inference_pipeline_metrics.h"
#include "nn/core/shared_resource.h"
#include "nn/device/rknn/rknn_device.h"
#include "nn/device/rknn/rknn_grid_sample.h"
#include "nn/device/rknn/rknn_net_node.h"
#include "nn/device/rknn/rknn_preprocess_node.h"
#include "nn/utils/op.h"

namespace {

class ScopedEnvironment {
public:
    ScopedEnvironment(const char* name, const char* value) : name_(name) {
        if (const char* current = std::getenv(name))
            previous_ = current;
        setenv(name, value, 1);
    }
    ~ScopedEnvironment() {
        if (previous_)
            setenv(name_.c_str(), previous_->c_str(), 1);
        else
            unsetenv(name_.c_str());
    }

private:
    std::string name_;
    std::optional<std::string> previous_;
};

class StubBoundInputProvider final : public cosmo::nn::RknnBoundInputProvider {
public:
    bool EnsureRgaBoundInput(int /*height*/, int /*width*/, std::string& reason) override {
        reason.clear();
        return true;
    }
};

cosmo::nn::BlobDesc PackedImageDesc(int height, int width, cosmo::nn::ImageFormat format,
                                    cosmo::nn::DataType type = cosmo::nn::DATA_TYPE_UINT8) {
    cosmo::nn::BlobDesc desc;
    desc.device_type  = cosmo::nn::DEVICE_NAIVE;
    desc.data_type    = type;
    desc.data_format  = cosmo::nn::DATA_FORMAT_NHWC;
    desc.image_format = format;
    desc.dims         = {1, height, width, 3};
    return desc;
}

}  // namespace

TEST_CASE("DINO grid samples retain heads and channels with zero padding", "[nn][rknn][dino-grid]") {
    // Two independent attention heads, each with two 2x2 feature planes.
    const std::array<float, 16> input{1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16};
    const std::array<float, 16> grid{0, 0, -0.5f, -0.5f, -1, -1, 2, 2, 0.5f, 0.5f, 0, 0, 1, 1, -2, -2};
    std::array<float, 16> output{};
    cosmo::nn::SampleDinoGrid(input.data(), grid.data(), output.data(), 2, 2, 2, 2, 4);
    const std::array<float, 16> expected{2.5f, 1,     0.25f, 0, 6.5f, 5,     1.25f, 0,
                                         12,   10.5f, 3,     0, 16,   14.5f, 4,     0};
    CHECK(output == expected);
}

TEST_CASE("DINO grid samples retain zero padding on rectangular features", "[nn][rknn][dino-grid]") {
    const std::array<float, 12> input{1, 2, 3, 4, 5, 6, 10, 20, 30, 40, 50, 60};
    const float nan = std::numeric_limits<float>::quiet_NaN();
    const float inf = std::numeric_limits<float>::infinity();
    const std::array<float, 22> grid{
        0, 0, -1, 0, 1, 0, 0, -1, 0, 1, -1, 1, 1, -1, 2, 0, nan, 0, 0, inf, -inf, 0,
    };
    std::array<float, 22> output{};
    cosmo::nn::SampleDinoGrid(input.data(), grid.data(), output.data(), 1, 2, 2, 3, grid.size() / 2);
    const std::array<float, 22> expected{
        3.5f, 1.25f, 2.25f, 1, 2.5f, 1, 0.75f, 0, 0, 0, 0, 35, 12.5f, 22.5f, 10, 25, 10, 7.5f, 0, 0, 0, 0,
    };
    CHECK(output == expected);
}

TEST_CASE("RKNN multi-input token IDs keep their integral type and element order",
          "[nn][rknn][tensor-input]") {
    cosmo::nn::BlobDesc desc;
    desc.data_type = cosmo::nn::DATA_TYPE_INT32;
    desc.dims      = {1, 256};
    rknn_tensor_attr attr{};
    attr.type    = RKNN_TENSOR_INT32;
    attr.fmt     = RKNN_TENSOR_UNDEFINED;
    attr.n_dims  = 2;
    attr.dims[0] = 1;
    attr.dims[1] = 256;
    CHECK(cosmo::nn::IsRknnInt32InputCompatible(attr, desc));
    attr.n_dims  = 4;
    attr.fmt     = RKNN_TENSOR_NHWC;
    attr.dims[2] = attr.dims[3] = 1;
    CHECK(cosmo::nn::IsRknnInt32InputCompatible(attr, desc));
    attr.fmt = RKNN_TENSOR_NC1HWC2;
    CHECK_FALSE(cosmo::nn::IsRknnInt32InputCompatible(attr, desc));
    attr.fmt  = RKNN_TENSOR_NHWC;
    attr.type = RKNN_TENSOR_INT8;
    CHECK_FALSE(cosmo::nn::IsRknnInt32InputCompatible(attr, desc));
    attr.type    = RKNN_TENSOR_INT32;
    attr.dims[1] = 128;
    attr.dims[3] = 2;
    CHECK_FALSE(cosmo::nn::IsRknnInt32InputCompatible(attr, desc));
}

TEST_CASE("RKNN prompt tensors accept inserted singleton axes only", "[nn][rknn][tensor-input]") {
    using cosmo::nn::MatchesRknnPaddedTensorShape;
    CHECK(MatchesRknnPaddedTensorShape({1, 6, 2}, {1, 6, 1, 2}));
    CHECK(MatchesRknnPaddedTensorShape({1, 6}, {1, 1, 1, 6}));
    CHECK(MatchesRknnPaddedTensorShape({1}, {1, 1, 1, 1}));
    CHECK_FALSE(MatchesRknnPaddedTensorShape({1, 6, 2}, {1, 2, 1, 6}));
    CHECK_FALSE(MatchesRknnPaddedTensorShape({1, 12}, {1, 6, 1, 2}));
    CHECK_FALSE(MatchesRknnPaddedTensorShape({1, 1, 6}, {1, 6, 1, 1}));
    CHECK_FALSE(MatchesRknnPaddedTensorShape({}, {1, 1, 1, 1}));
}

TEST_CASE("RKNN native normalization is independent of model size", "[nn][rknn][fast-preprocess]") {
    using namespace cosmo::nn;
    CHECK(IsRknnNativeNormalizeContract({0.0f, 0.0f, 0.0f}, {}, 0.00392157f, {1, 640, 640, 3}));
    CHECK_FALSE(IsRknnNativeNormalizeContract({1.0f, 0.0f, 0.0f}, {}, 0.00392157f, {1, 640, 640, 3}));
    CHECK(IsRknnNativeNormalizeContract({0.0f, 0.0f, 0.0f}, {}, 0.00392157f, {1, 224, 224, 3}));

    const std::array<uint8_t, 6> rgb{0, 127, 255, 255, 1, 128};
    std::array<int8_t, 6> native{};
    MapPackedU8ToNativeInt8(rgb.data(), native.data(), 2, false);
    CHECK((native == std::array<int8_t, 6>{-128, -1, 127, 127, -127, 0}));
    MapPackedU8ToNativeInt8(rgb.data(), native.data(), 2, true);
    CHECK((native == std::array<int8_t, 6>{127, -1, -128, 0, -127, 127}));
}

TEST_CASE("RKNN native input contract requires the model quantization identity",
          "[nn][rknn][fast-preprocess]") {
    using namespace cosmo::nn;
    rknn_tensor_attr attr{};
    attr.n_dims     = 4;
    attr.dims[0]    = 1;
    attr.dims[1]    = 640;
    attr.dims[2]    = 640;
    attr.dims[3]    = 3;
    attr.fmt        = RKNN_TENSOR_NHWC;
    attr.type       = RKNN_TENSOR_INT8;
    attr.qnt_type   = RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC;
    attr.zp         = -128;
    attr.scale      = 0.00392157f;
    const auto desc = PackedImageDesc(640, 640, IMAGE_RGB, DATA_TYPE_INT8);
    CHECK(IsRknnNativeInt8InputCompatible(attr, desc));
    attr.zp = 0;
    CHECK_FALSE(IsRknnNativeInt8InputCompatible(attr, desc));
}

TEST_CASE("RKNN bound input validates native stride and copies packed rows", "[nn][rknn][bound-input]") {
    using namespace cosmo::nn;
    rknn_tensor_attr attr{};
    attr.n_dims           = 4;
    attr.dims[0]          = 1;
    attr.dims[1]          = 2;
    attr.dims[2]          = 2;
    attr.dims[3]          = 3;
    attr.fmt              = RKNN_TENSOR_NHWC;
    attr.type             = RKNN_TENSOR_INT8;
    attr.qnt_type         = RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC;
    attr.zp               = -128;
    attr.scale            = 0.00392157f;
    attr.w_stride         = 4;
    attr.size             = 12;
    attr.size_with_stride = 24;
    const auto desc       = PackedImageDesc(2, 2, IMAGE_RGB, DATA_TYPE_INT8);
    std::string reason;
    CHECK(IsRknnBoundInt8InputCompatible(attr, desc, &reason));
    CHECK(reason.empty());

    const std::array<int8_t, 12> source{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
    std::array<int8_t, 24> destination{};
    destination.fill(-1);
    REQUIRE(CopyRknnPackedInt8Input(source.data(), source.size(), destination.data(), destination.size(), 2,
                                    2, 3, 4, &reason));
    CHECK(std::equal(source.begin(), source.begin() + 6, destination.begin()));
    CHECK(std::equal(source.begin() + 6, source.end(), destination.begin() + 12));
    CHECK(std::all_of(destination.begin() + 6, destination.begin() + 12,
                      [](int8_t value) { return value == -1; }));

    std::array<int8_t, 12> compact{};
    REQUIRE(CopyRknnPackedInt8Input(source.data(), source.size(), compact.data(), compact.size(), 2, 2, 3, 0,
                                    &reason));
    CHECK(compact == source);

    attr.w_stride = 1;
    CHECK_FALSE(IsRknnBoundInt8InputCompatible(attr, desc, &reason));
    CHECK(reason.find("stride") != std::string::npos);
    CHECK_FALSE(
        CopyRknnPackedInt8Input(source.data(), source.size(), destination.data(), 8, 2, 2, 3, 2, &reason));
    CHECK(reason.find("smaller") != std::string::npos);
}

TEST_CASE("RKNN RGA bound input validates the native tensor and DMA-BUF target stride",
          "[nn][rknn][bound-input][rga]") {
    using namespace cosmo::nn;
    CHECK(IsRknnRgbUint8InputContract(kRknnRgbUint8InputContract));
    CHECK_FALSE(IsRknnRgbUint8InputContract("host-normalized-int8"));

    rknn_tensor_attr attr{};
    attr.n_dims           = 4;
    attr.dims[0]          = 1;
    attr.dims[1]          = 2;
    attr.dims[2]          = 2;
    attr.dims[3]          = 3;
    attr.fmt              = RKNN_TENSOR_NHWC;
    attr.type             = RKNN_TENSOR_INT8;
    attr.qnt_type         = RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC;
    attr.zp               = -128;
    attr.scale            = 0.00392157f;
    attr.w_stride         = 4;
    attr.size             = 12;
    attr.size_with_stride = 24;
    std::string reason;
    CHECK(IsRknnRgaBoundInputCompatible(attr, 2, 2, &reason));

    auto incompatible = attr;
    incompatible.zp   = 0;
    CHECK_FALSE(IsRknnRgaBoundInputCompatible(incompatible, 2, 2, &reason));
    CHECK(reason.find("quantization") != std::string::npos);
    auto native_uint8 = attr;
    native_uint8.type = RKNN_TENSOR_UINT8;
    CHECK_FALSE(IsRknnRgaBoundInputCompatible(native_uint8, 2, 2, &reason));
    native_uint8.zp = 0;
    CHECK(IsRknnRgaBoundInputCompatible(native_uint8, 2, 2, &reason));
    CHECK_FALSE(IsRknnRgaBoundInputCompatible(native_uint8, 4, 2, &reason));
    native_uint8.scale = 1.f;
    CHECK_FALSE(IsRknnRgaBoundInputCompatible(native_uint8, 2, 2, &reason));

    StubBoundInputProvider provider;
    uint8_t storage[24]{};
    RknnBoundInputTarget target;
    target.owner           = &provider;
    target.virtual_address = storage;
    target.fd              = 3;
    target.bytes           = sizeof(storage);
    target.height          = 2;
    target.width           = 2;
    target.channels        = 3;
    target.width_stride    = 4;
    CHECK(target.Matches(2, 2));
    target.bytes = 23;
    CHECK_FALSE(target.Matches(2, 2));
}

TEST_CASE("RKNN RGA bound input requantizes UINT8 pixels in place without touching stride padding",
          "[nn][rknn][bound-input][rga]") {
    using namespace cosmo::nn;
    std::array<uint8_t, 24> pixels{};
    pixels.fill(99);
    const std::array<uint8_t, 12> packed{0, 1, 127, 128, 254, 255, 255, 128, 127, 126, 1, 0};
    std::copy(packed.begin(), packed.begin() + 6, pixels.begin());
    std::copy(packed.begin() + 6, packed.end(), pixels.begin() + 12);
    std::string reason;
    REQUIRE(RequantizeRknnPackedUint8ToInt8InPlace(pixels.data(), pixels.size(), 2, 2, 3, 4, &reason));
    CHECK((std::array<uint8_t, 6>{pixels[0], pixels[1], pixels[2], pixels[3], pixels[4], pixels[5]}) ==
          std::array<uint8_t, 6>{128, 129, 255, 0, 126, 127});
    CHECK((std::array<uint8_t, 6>{pixels[12], pixels[13], pixels[14], pixels[15], pixels[16], pixels[17]}) ==
          std::array<uint8_t, 6>{127, 0, 255, 254, 129, 128});
    CHECK(std::all_of(pixels.begin() + 6, pixels.begin() + 12, [](uint8_t value) { return value == 99; }));
    CHECK(std::all_of(pixels.begin() + 18, pixels.end(), [](uint8_t value) { return value == 99; }));
    CHECK(reason.empty());

    std::array<uint8_t, 128> vector_sized{};
    std::iota(vector_sized.begin(), vector_sized.end(), uint8_t{0});
    auto expected = vector_sized;
    std::transform(expected.begin(), expected.end(), expected.begin(),
                   [](uint8_t value) { return static_cast<uint8_t>(value ^ 0x80); });
    REQUIRE(RequantizeRknnPackedUint8ToInt8InPlace(vector_sized.data(), vector_sized.size(), 1, 128, 1, 128,
                                                   &reason));
    CHECK(vector_sized == expected);
    CHECK(std::string(RknnRgaBoundRequantizeImplementation()).find("xor-sign-bit") != std::string::npos);

    CHECK_FALSE(RequantizeRknnPackedUint8ToInt8InPlace(pixels.data(), 8, 2, 2, 3, 2, &reason));
    CHECK(reason.find("smaller") != std::string::npos);
}

TEST_CASE("RKNN UINT8 model contract restores raw pixels for FP16 runtime input",
          "[nn][rknn][input-contract]") {
    using namespace cosmo::nn;
    const std::array<int8_t, 12> native{-128, -127, -1, 0, 126, 127, 127, 0, -1, -2, -127, -128};
    std::array<uint8_t, 24> restored{};
    restored.fill(99);
    std::string reason;
    REQUIRE(CopyRknnPackedNativeInt8ToUint8(native.data(), native.size(), restored.data(), restored.size(), 2,
                                            2, 3, 4, &reason));
    CHECK((std::array<uint8_t, 6>{restored[0], restored[1], restored[2], restored[3], restored[4],
                                  restored[5]}) == std::array<uint8_t, 6>{0, 1, 127, 128, 254, 255});
    CHECK((std::array<uint8_t, 6>{restored[12], restored[13], restored[14], restored[15], restored[16],
                                  restored[17]}) == std::array<uint8_t, 6>{255, 128, 127, 126, 1, 0});
    CHECK(
        std::all_of(restored.begin() + 6, restored.begin() + 12, [](uint8_t value) { return value == 99; }));
    CHECK(std::all_of(restored.begin() + 18, restored.end(), [](uint8_t value) { return value == 99; }));
    CHECK(reason.empty());

    const std::array<float, 6> normalized{0.0f, 1.0f / 255.0f, 0.5f, 1.0f, -0.1f, 1.1f};
    std::array<uint8_t, 6> pixels{};
    REQUIRE(ConvertRknnNormalizedFloatToUint8(normalized.data(), normalized.size(), pixels.data(),
                                              pixels.size(), &reason));
    CHECK((pixels == std::array<uint8_t, 6>{0, 1, 128, 255, 0, 255}));
    CHECK(reason.empty());
}

TEST_CASE("RKNN bound input switch defaults on and supports explicit rollback", "[nn][rknn][bound-input]") {
    using namespace cosmo::nn;
    {
        ScopedEnvironment enabled("COSMO_RKNN_BOUND_INPUT", "1");
        CHECK(RknnBoundInputEnabled());
    }
    {
        ScopedEnvironment disabled("COSMO_RKNN_BOUND_INPUT", "0");
        CHECK_FALSE(RknnBoundInputEnabled());
    }
}

TEST_CASE("RKNN core scheduling maps explicit and split modes deterministically",
          "[nn][rknn][core-scheduling]") {
    using namespace cosmo::nn;
    CHECK(ResolveRknnCoreMask(RknnCoreMode::Auto, 7) == RKNN_NPU_CORE_AUTO);
    CHECK(ResolveRknnCoreMask(RknnCoreMode::Core0, 7) == RKNN_NPU_CORE_0);
    CHECK(ResolveRknnCoreMask(RknnCoreMode::Core1, 7) == RKNN_NPU_CORE_1);
    CHECK(ResolveRknnCoreMask(RknnCoreMode::Core2, 7) == RKNN_NPU_CORE_2);
    CHECK(ResolveRknnCoreMask(RknnCoreMode::Core01, 7) == RKNN_NPU_CORE_0_1);
    CHECK(ResolveRknnCoreMask(RknnCoreMode::Core012, 7) == RKNN_NPU_CORE_0_1_2);
    CHECK(ResolveRknnCoreMask(RknnCoreMode::Split, 0) == RKNN_NPU_CORE_0);
    CHECK(ResolveRknnCoreMask(RknnCoreMode::Split, 1) == RKNN_NPU_CORE_1);
    CHECK(ResolveRknnCoreMask(RknnCoreMode::Split, 2) == RKNN_NPU_CORE_0);
    CHECK_FALSE(ShouldConfigureRknnCoreMask(RknnCoreMode::Auto));
    CHECK(ShouldConfigureRknnCoreMask(RknnCoreMode::Core0));
    CHECK(ShouldConfigureRknnCoreMask(RknnCoreMode::Core1));
    CHECK(ShouldConfigureRknnCoreMask(RknnCoreMode::Core2));
    CHECK(ShouldConfigureRknnCoreMask(RknnCoreMode::Core01));
    CHECK(ShouldConfigureRknnCoreMask(RknnCoreMode::Core012));
    CHECK(ShouldConfigureRknnCoreMask(RknnCoreMode::Split));
    CHECK(std::string(RknnCoreModeName(RknnCoreMode::Core01)) == "core0_1");
    CHECK(std::string(RknnCoreModeName(RknnCoreMode::Core2)) == "core2");
}

TEST_CASE("RKNN MPP DMA-BUF switch defaults on and supports explicit rollback", "[nn][rknn][mpp-dmabuf]") {
    using namespace cosmo::nn;
    {
        ScopedEnvironment enabled("COSMO_RKNN_MPP_DMABUF", "1");
        CHECK(RknnMppDmaBufEnabled());
    }
    {
        ScopedEnvironment disabled("COSMO_RKNN_MPP_DMABUF", "0");
        CHECK_FALSE(RknnMppDmaBufEnabled());
    }
    {
        ScopedEnvironment forced("COSMO_RKNN_MPP_DMABUF_FORCE_FAIL", "1");
        CHECK(RknnForceMppDmaBufFailure());
    }

    BlobHandle handle;
    handle.native_image.fd            = 7;
    handle.native_image.bytes         = 1920 * 1088 * 3 / 2;
    handle.native_image.width         = 1920;
    handle.native_image.height        = 1080;
    handle.native_image.width_stride  = 1920;
    handle.native_image.height_stride = 1088;
    handle.native_image.format        = IMAGE_NV12;
    CHECK(handle.native_image.Valid());
    handle.native_image.width_stride = 1919;
    CHECK_FALSE(handle.native_image.Valid());
}

TEST_CASE("RKNN native output capability excludes FP16 and malformed YOLOv8 heads",
          "[nn][rknn][fast-output][fp16]") {
    using namespace cosmo::nn;
    const std::array<std::array<uint32_t, 4>, 6> shapes{{
        {{1, 64, 80, 80}},
        {{1, 80, 80, 80}},
        {{1, 64, 40, 40}},
        {{1, 80, 40, 40}},
        {{1, 64, 20, 20}},
        {{1, 80, 20, 20}},
    }};
    std::vector<rknn_tensor_attr> attrs(shapes.size());
    for (size_t index = 0; index < attrs.size(); ++index) {
        auto& attr    = attrs[index];
        attr.index    = static_cast<uint32_t>(index);
        attr.n_dims   = 4;
        attr.fmt      = RKNN_TENSOR_NCHW;
        attr.type     = RKNN_TENSOR_INT8;
        attr.qnt_type = RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC;
        attr.zp       = index % 2 == 0 ? -61 : 114;
        attr.scale    = index % 2 == 0 ? 0.11488f : 0.113557f;
        size_t count  = 1;
        for (size_t dim = 0; dim < shapes[index].size(); ++dim) {
            attr.dims[dim] = shapes[index][dim];
            count *= shapes[index][dim];
        }
        attr.n_elems = static_cast<uint32_t>(count);
        attr.size    = static_cast<uint32_t>(count);
    }

    std::string reason;
    CHECK(IsRknnNativeYolov8OutputCompatible(attrs, &reason));
    CHECK(reason.empty());

    auto fp16    = attrs;
    fp16[0].type = RKNN_TENSOR_FLOAT16;
    fp16[0].size *= 2;
    CHECK_FALSE(IsRknnNativeYolov8OutputCompatible(fp16, &reason));
    CHECK(reason.find("FP16") != std::string::npos);

    auto wrong_format   = attrs;
    wrong_format[0].fmt = RKNN_TENSOR_NHWC;
    CHECK_FALSE(IsRknnNativeYolov8OutputCompatible(wrong_format));
    auto wrong_size = attrs;
    wrong_size[0].size += 1;
    CHECK_FALSE(IsRknnNativeYolov8OutputCompatible(wrong_size));
    auto wrong_quantization     = attrs;
    wrong_quantization[0].scale = 0.0f;
    CHECK_FALSE(IsRknnNativeYolov8OutputCompatible(wrong_quantization));

    const std::array<std::array<uint32_t, 4>, 9> score_sum_shapes{{
        {{1, 64, 80, 80}},
        {{1, 80, 80, 80}},
        {{1, 1, 80, 80}},
        {{1, 64, 40, 40}},
        {{1, 80, 40, 40}},
        {{1, 1, 40, 40}},
        {{1, 64, 20, 20}},
        {{1, 80, 20, 20}},
        {{1, 1, 20, 20}},
    }};
    std::vector<rknn_tensor_attr> score_sum_attrs(score_sum_shapes.size());
    for (size_t index = 0; index < score_sum_attrs.size(); ++index) {
        auto& attr    = score_sum_attrs[index];
        attr.index    = static_cast<uint32_t>(index);
        attr.n_dims   = 4;
        attr.fmt      = RKNN_TENSOR_NCHW;
        attr.type     = RKNN_TENSOR_INT8;
        attr.qnt_type = RKNN_TENSOR_QNT_AFFINE_ASYMMETRIC;
        attr.zp       = 0;
        attr.scale    = index % 3 == 0 ? 0.1f : 0.01f;
        size_t count  = 1;
        for (size_t dim = 0; dim < score_sum_shapes[index].size(); ++dim) {
            attr.dims[dim] = score_sum_shapes[index][dim];
            count *= score_sum_shapes[index][dim];
        }
        attr.n_elems = static_cast<uint32_t>(count);
        attr.size    = static_cast<uint32_t>(count);
    }
    CHECK(IsRknnNativeYolov8OutputCompatible(score_sum_attrs, &reason));
    auto score_sum_fp16    = score_sum_attrs;
    score_sum_fp16[4].type = RKNN_TENSOR_FLOAT16;
    score_sum_fp16[4].size *= 2;
    CHECK_FALSE(IsRknnNativeYolov8OutputCompatible(score_sum_fp16, &reason));
    CHECK(reason.find("FP16") != std::string::npos);
}

TEST_CASE("RKNN native output switch defaults on and supports explicit rollback", "[nn][rknn][fast-output]") {
    using namespace cosmo::nn;
    {
        ScopedEnvironment enabled("COSMO_RKNN_FAST_OUTPUT", "1");
        CHECK(RknnFastOutputEnabled());
    }
    {
        ScopedEnvironment disabled("COSMO_RKNN_FAST_OUTPUT", "0");
        CHECK_FALSE(RknnFastOutputEnabled());
    }
    {
        ScopedEnvironment enabled("COSMO_RKNN_DIRECT_CANDIDATES", "1");
        CHECK(RknnDirectCandidatesEnabled());
    }
    {
        ScopedEnvironment disabled("COSMO_RKNN_DIRECT_CANDIDATES", "0");
        CHECK_FALSE(RknnDirectCandidatesEnabled());
    }
}

TEST_CASE("RKNN classifier-sized normalization uses the shared native INT8 layout",
          "[nn][rknn][fast-preprocess]") {
    using namespace cosmo::nn;
    Normalize normalize;
    normalize.mean   = {0.0f, 0.0f, 0.0f};
    normalize.scale  = 0.00392157f;
    normalize.is_bgr = false;
    SharedResource resource;
    RknnNormalizeNode node;
    node.SetSharedResource(&resource);
    node.LoadParam(&normalize);
    REQUIRE(bool(node.InferTopShapesWithBottoms({{1, 224, 224, 3}}, {DATA_TYPE_UINT8})));
    CHECK(node.GetTopBlobDataTypes().front() == DATA_TYPE_INT8);
    CHECK((node.GetTopBlobShapes().front() == DimsVector{1, 224, 224, 3}));
    CHECK(resource.rknn_bound_input_preprocess_compatible);

    auto bottom_desc = PackedImageDesc(224, 224, IMAGE_BGR);
    auto bottom      = std::make_shared<Blob>(bottom_desc, true);
    BlobDesc top_desc;
    top_desc.device_type = DEVICE_NAIVE;
    top_desc.data_type   = DATA_TYPE_INT8;
    top_desc.data_format = DATA_FORMAT_NHWC;
    top_desc.dims        = {1, 224, 224, 3};
    auto top             = std::make_shared<Blob>(top_desc, true);
    auto* input          = static_cast<uint8_t*>(bottom->GetHandle().base);
    for (size_t pixel = 0; pixel < static_cast<size_t>(224) * 224; ++pixel) {
        input[pixel * 3]     = 10;
        input[pixel * 3 + 1] = 20;
        input[pixel * 3 + 2] = 30;
    }
    std::vector<std::shared_ptr<Blob>> bottoms{bottom};
    std::vector<std::shared_ptr<Blob>> tops{top};
    REQUIRE(bool(node.Forward(bottoms, tops)));
    const auto* output = static_cast<const int8_t*>(top->GetHandle().base);
    CHECK(output[0] == -98);
    CHECK(output[1] == -108);
    CHECK(output[2] == -118);
}

TEST_CASE("RKNN normalize bypasses host mapping for an RGA-bound frame", "[nn][rknn][bound-input][rga]") {
    using namespace cosmo::nn;
    Normalize normalize;
    normalize.mean   = {0.0f, 0.0f, 0.0f};
    normalize.scale  = 0.00392157f;
    normalize.is_bgr = false;
    SharedResource resource;
    StubBoundInputProvider provider;
    resource.rknn_bound_input_provider = &provider;
    RknnNormalizeNode node;
    node.SetSharedResource(&resource);
    node.LoadParam(&normalize);
    REQUIRE(bool(node.InferTopShapesWithBottoms({{1, 640, 640, 3}}, {DATA_TYPE_UINT8})));

    auto bottom = std::make_shared<Blob>(PackedImageDesc(640, 640, IMAGE_RGB), true);
    BlobDesc top_desc;
    top_desc.device_type = DEVICE_NAIVE;
    top_desc.data_type   = node.GetTopBlobDataTypes().front();
    top_desc.data_format = DATA_FORMAT_NHWC;
    top_desc.dims        = node.GetTopBlobShapes().front();
    auto top             = std::make_shared<Blob>(top_desc, true);
    auto* output         = static_cast<int8_t*>(top->GetHandle().base);
    const size_t bytes   = static_cast<size_t>(640) * 640 * 3;
    std::fill(output, output + bytes, static_cast<int8_t>(42));

    auto& target           = resource.rknn_bound_input_target;
    target.owner           = &provider;
    target.virtual_address = bottom->GetHandle().base;
    target.fd              = 3;
    target.bytes           = bytes;
    target.height          = 640;
    target.width           = 640;
    target.channels        = 3;
    target.width_stride    = 640;
    target.generation      = 1;
    target.frame_ready     = true;

    const auto before = GetInferencePipelineMetrics().Snapshot();
    std::vector<std::shared_ptr<Blob>> bottoms{bottom};
    std::vector<std::shared_ptr<Blob>> tops{top};
    REQUIRE(bool(node.Forward(bottoms, tops)));
    const auto after = GetInferencePipelineMetrics().Snapshot();
    CHECK(after.rknn_rga_bound_input_normalize_bypasses ==
          before.rknn_rga_bound_input_normalize_bypasses + 1);
    CHECK(after.rknn_native_input_map_calls == before.rknn_native_input_map_calls);
    CHECK(target.frame_ready);
    CHECK(output[0] == 42);
    CHECK(output[bytes - 1] == 42);
}

TEST_CASE("RKNN RGA preprocessing performs centered RGB letterbox on host buffers",
          "[nn][rknn][rga][fast-preprocess]") {
    using namespace cosmo::nn;
    ScopedEnvironment enable("COSMO_RKNN_FAST_PREPROCESS", "1");
    ScopedEnvironment no_force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "0");

    Resize resize;
    resize.dsize   = {640, 640};
    resize.gravity = 1;
    resize.color   = {114, 114, 114};
    SharedResource resource;
    RknnResizeNode node;
    node.SetSharedResource(&resource);
    node.LoadParam(&resize);
    REQUIRE(bool(node.InferTopShapes()));

    auto bottom = std::make_shared<Blob>(PackedImageDesc(720, 1280, IMAGE_BGR), true);
    BlobDesc top_desc;
    top_desc.device_type = DEVICE_NAIVE;
    top_desc.data_type   = node.GetTopBlobDataTypes().front();
    top_desc.dims        = node.GetTopBlobShapes().front();
    auto top             = std::make_shared<Blob>(top_desc, true);
    auto* source         = static_cast<uint8_t*>(bottom->GetHandle().base);
    for (size_t pixel = 0; pixel < static_cast<size_t>(720) * 1280; ++pixel) {
        source[pixel * 3]     = 10;
        source[pixel * 3 + 1] = 20;
        source[pixel * 3 + 2] = 30;
    }

    const auto before = GetInferencePipelineMetrics().Snapshot();
    std::vector<std::shared_ptr<Blob>> bottoms{bottom};
    std::vector<std::shared_ptr<Blob>> tops{top};
    REQUIRE(bool(node.Forward(bottoms, tops)));
    const auto after = GetInferencePipelineMetrics().Snapshot();
    CHECK(after.rknn_rga_fill_calls + after.rknn_cpu_host_padding_calls ==
          before.rknn_rga_fill_calls + before.rknn_cpu_host_padding_calls + 1);
    CHECK(after.rknn_rga_resize_color_calls == before.rknn_rga_resize_color_calls + 1);
    CHECK(after.rknn_rga_failures == before.rknn_rga_failures);
    CHECK(after.rknn_cpu_resize_fallback_calls == before.rknn_cpu_resize_fallback_calls);
    CHECK(top->GetBlobDesc().image_format == IMAGE_RGB);
    CHECK(top->GetBlobDesc().data_format == DATA_FORMAT_NHWC);
    const auto* output = static_cast<const uint8_t*>(top->GetHandle().base);
    CHECK(output[(10 * 640 + 320) * 3] == 114);
    const size_t center = (static_cast<size_t>(320) * 640 + 320) * 3;
    CHECK(output[center] == 30);
    CHECK(output[center + 1] == 20);
    CHECK(output[center + 2] == 10);
}

TEST_CASE("RKNN classifier crop-resize stages extreme scaling in RGA and emits packed RGB",
          "[nn][rknn][rga][crop-resize]") {
    using namespace cosmo::nn;
    ScopedEnvironment no_force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "0");
    CropResize crop;
    crop.h_top_crop    = {0.0f};
    crop.h_bottom_crop = {0.0f};
    crop.w_left_crop   = {0.0f};
    crop.w_right_crop  = {0.0f};
    crop.dsize         = {224, 224};
    crop.gravity       = 0;
    crop.color         = {114, 114, 114};

    SharedResource resource;
    RknnCropResizeNode node;
    node.SetSharedResource(&resource);
    node.LoadParam(&crop);
    REQUIRE(bool(node.InferTopShapes()));

    // Keep the crop and both outputs large enough for RK3588 RGA3.
    auto image   = std::make_shared<Blob>(PackedImageDesc(128, 2048, IMAGE_BGR), true);
    auto* pixels = static_cast<uint8_t*>(image->GetHandle().base);
    for (size_t pixel = 0; pixel < 128 * 2048; ++pixel) {
        pixels[pixel * 3]     = 10;
        pixels[pixel * 3 + 1] = 20;
        pixels[pixel * 3 + 2] = 30;
    }
    BlobDesc rect_desc;
    rect_desc.device_type = DEVICE_NAIVE;
    rect_desc.data_type   = DATA_TYPE_INT32;
    rect_desc.dims        = {1, 4};
    auto rect             = std::make_shared<Blob>(rect_desc, true);
    auto* rect_data       = static_cast<int32_t*>(rect->GetHandle().base);
    const std::array<int32_t, 4> crop_rect{64, 0, 1920, 128};
    std::copy(crop_rect.begin(), crop_rect.end(), rect_data);

    BlobDesc top_desc;
    top_desc.device_type = DEVICE_NAIVE;
    top_desc.data_type   = DATA_TYPE_UINT8;
    top_desc.data_format = DATA_FORMAT_NHWC;
    top_desc.dims        = node.GetTopBlobShapes().front();
    auto top             = std::make_shared<Blob>(top_desc, true);
    const auto before    = GetInferencePipelineMetrics().Snapshot();
    std::vector<std::shared_ptr<Blob>> images{image};
    std::vector<std::shared_ptr<Blob>> rects{rect};
    std::vector<std::shared_ptr<Blob>> tops{top};
    REQUIRE(bool(node.Forward(images, rects, tops)));
    const auto after = GetInferencePipelineMetrics().Snapshot();
    CHECK(after.rknn_rga_crop_resize_calls == before.rknn_rga_crop_resize_calls + 2);
    CHECK(after.rknn_rga_crop_resize_failures == before.rknn_rga_crop_resize_failures);
    CHECK(after.rknn_rga_crop_host_fallbacks == before.rknn_rga_crop_host_fallbacks + 1);
    CHECK(after.rknn_cpu_crop_resize_fallback_calls == before.rknn_cpu_crop_resize_fallback_calls);
    CHECK(top->GetBlobDesc().image_format == IMAGE_RGB);
    const auto* output = static_cast<const uint8_t*>(top->GetHandle().base);
    CHECK(output[0] == 30);
    CHECK(output[1] == 20);
    CHECK(output[2] == 10);
}

TEST_CASE("RKNN packed resize runs RGA across model sizes and padding modes", "[nn][rknn][rga][resize]") {
    using namespace cosmo::nn;
    ScopedEnvironment force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "0");
    const auto width  = GENERATE(112, 224, 320, 640);
    const int height  = width == 640 ? GENERATE(384, 640) : width;
    const int gravity = GENERATE(0, 1, 2);
    const auto format = GENERATE(IMAGE_BGR, IMAGE_RGB);
    CAPTURE(width, height, gravity, format);

    Resize resize;
    resize.dsize   = {height, width};
    resize.gravity = gravity;
    resize.color   = {10, 20, 30};
    SharedResource resource;
    RknnResizeNode node;
    node.SetSharedResource(&resource);
    node.LoadParam(&resize);
    REQUIRE(bool(node.InferTopShapes()));
    auto source  = std::make_shared<Blob>(PackedImageDesc(320, 640, format), true);
    auto target  = std::make_shared<Blob>(PackedImageDesc(height, width, IMAGE_UNKNOWN), true);
    auto* pixels = static_cast<uint8_t*>(source->GetHandle().base);
    const std::array<uint8_t, 3> color =
        format == IMAGE_RGB ? std::array<uint8_t, 3>{30, 20, 10} : std::array<uint8_t, 3>{10, 20, 30};
    for (size_t pixel = 0; pixel < 640 * 320; ++pixel)
        std::copy(color.begin(), color.end(), pixels + pixel * 3);
    std::vector<std::shared_ptr<Blob>> inputs{source}, outputs{target};
    const auto before = GetInferencePipelineMetrics().Snapshot();
    REQUIRE(bool(node.Forward(inputs, outputs)));
    const auto after = GetInferencePipelineMetrics().Snapshot();
    CHECK(after.rknn_rga_resize_color_calls == before.rknn_rga_resize_color_calls + 1);
    CHECK(after.rknn_rga_failures == before.rknn_rga_failures);
    CHECK(after.rknn_cpu_resize_fallback_calls == before.rknn_cpu_resize_fallback_calls);
    CHECK(after.rknn_rga_fill_calls + after.rknn_cpu_host_padding_calls ==
          before.rknn_rga_fill_calls + before.rknn_cpu_host_padding_calls + (gravity == 0 ? 0 : 1));
    CHECK(target->GetBlobDesc().image_format == IMAGE_RGB);
    const auto* output     = static_cast<const uint8_t*>(target->GetHandle().base);
    const int start_row    = gravity == 1 ? (height - width / 2) / 2 : 0;
    const int image_height = gravity == 0 ? height : width / 2;
    const auto check_row   = [&](int row, std::array<uint8_t, 3> expected) {
        const auto offset = (static_cast<size_t>(row) * width + width / 2) * 3;
        CHECK(std::equal(expected.begin(), expected.end(), output + offset));
    };
    check_row(start_row, {30, 20, 10});
    check_row(start_row + image_height - 1, {30, 20, 10});
    if (gravity == 1)
        check_row(start_row - 1, {10, 10, 10});
    if (gravity != 0)
        check_row(start_row + image_height, {10, 10, 10});
}

TEST_CASE("RKNN crop falls back for one unaligned source and continues in order",
          "[nn][rknn][rga][crop-resize]") {
    using namespace cosmo::nn;
    ScopedEnvironment force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "0");
    CropResize crop;
    crop.dsize      = {112, 112};
    crop.h_top_crop = crop.h_bottom_crop = crop.w_left_crop = crop.w_right_crop = {0.f};
    SharedResource resource;
    RknnCropResizeNode node;
    node.SetSharedResource(&resource);
    node.SetMaxBatch(3);
    node.LoadParam(&crop);
    REQUIRE(bool(node.InferTopShapes()));

    std::vector<std::shared_ptr<Blob>> images;
    std::vector<std::shared_ptr<Blob>> rects;
    for (const int width : {256, 129, 256}) {
        auto image   = std::make_shared<Blob>(PackedImageDesc(128, width, IMAGE_BGR), true);
        auto* pixels = static_cast<uint8_t*>(image->GetHandle().base);
        for (size_t pixel = 0; pixel < static_cast<size_t>(width) * 128; ++pixel) {
            pixels[pixel * 3]     = 40;
            pixels[pixel * 3 + 1] = 50;
            pixels[pixel * 3 + 2] = 60 + 10 * images.size();
        }
        images.push_back(image);
        BlobDesc desc;
        desc.data_type = DATA_TYPE_INT32;
        desc.dims      = {1, 4};
        auto rect      = std::make_shared<Blob>(desc, true);
        const std::array<int32_t, 4> roi{0, 0, 128, 128};
        std::copy(roi.begin(), roi.end(), static_cast<int32_t*>(rect->GetHandle().base));
        rects.push_back(rect);
    }

    auto desc    = PackedImageDesc(112, 112, IMAGE_UNKNOWN);
    desc.dims[0] = 3;
    auto output  = std::make_shared<Blob>(desc, true);
    std::vector<std::shared_ptr<Blob>> outputs{output};
    const auto before = GetInferencePipelineMetrics().Snapshot();
    REQUIRE(bool(node.Forward(images, rects, outputs)));
    const auto after = GetInferencePipelineMetrics().Snapshot();
    CHECK(after.rknn_rga_crop_resize_calls == before.rknn_rga_crop_resize_calls + 2);
    CHECK(after.rknn_cpu_crop_resize_fallback_calls == before.rknn_cpu_crop_resize_fallback_calls + 1);
    CHECK(output->GetBlobDesc().image_format == IMAGE_RGB);
    const auto* bytes = static_cast<const uint8_t*>(output->GetHandle().base);
    for (size_t roi = 0; roi < images.size(); ++roi) {
        const auto* first = bytes + roi * 112 * 112 * 3;
        CHECK(first[0] == 60 + 10 * roi);
        CHECK(first[1] == 50);
        CHECK(first[2] == 40);
    }
}

TEST_CASE("RKNN resize keeps Full HD downscaling to classification or feature sizes on RGA",
          "[nn][rknn][rga][resize]") {
    using namespace cosmo::nn;
    ScopedEnvironment force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "0");
    const int size = GENERATE(112, 224);
    Resize resize;
    resize.dsize = {size, size};
    SharedResource resource;
    RknnResizeNode node;
    node.SetSharedResource(&resource);
    node.LoadParam(&resize);
    REQUIRE(bool(node.InferTopShapes()));
    auto source = std::make_shared<Blob>(PackedImageDesc(1080, 1920, IMAGE_BGR), true);
    auto target = std::make_shared<Blob>(PackedImageDesc(size, size, IMAGE_UNKNOWN), true);
    std::fill_n(static_cast<uint8_t*>(source->GetHandle().base), 1920 * 1080 * 3, 77);
    std::vector<std::shared_ptr<Blob>> inputs{source}, outputs{target};

    const auto before = GetInferencePipelineMetrics().Snapshot();
    REQUIRE(bool(node.Forward(inputs, outputs)));
    const auto after = GetInferencePipelineMetrics().Snapshot();
    CHECK(after.rknn_rga_resize_color_calls > before.rknn_rga_resize_color_calls);
    CHECK(after.rknn_cpu_resize_fallback_calls == before.rknn_cpu_resize_fallback_calls);
    const auto* output = static_cast<const uint8_t*>(target->GetHandle().base);
    CHECK(std::all_of(output, output + size * size * 3, [](uint8_t value) { return value == 77; }));
}

TEST_CASE("RKNN rejects a bad bound target and retries the same frame into RGB",
          "[nn][rknn][rga][bound-input]") {
    using namespace cosmo::nn;
    ScopedEnvironment force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "0");
    ScopedEnvironment binding("COSMO_RKNN_RGA_BOUND_INPUT", "1");
    struct TestBuffer {
        MppBufferGroup group{nullptr};
        MppBuffer buffer{nullptr};
        ~TestBuffer() {
            if (buffer)
                mpp_buffer_put(buffer);
            if (group)
                mpp_buffer_group_put(group);
        }
    } dma;
    const uint32_t stride = 321;
    const size_t bytes    = stride * 320 * 3;
    REQUIRE(mpp_buffer_group_get_internal(&dma.group, MPP_BUFFER_TYPE_DRM) == MPP_OK);
    REQUIRE(mpp_buffer_get(dma.group, &dma.buffer, bytes) == MPP_OK);

    StubBoundInputProvider provider;
    SharedResource resource;
    resource.rknn_bound_input_provider              = &provider;
    resource.rknn_bound_input_preprocess_compatible = true;
    auto& bound                                     = resource.rknn_bound_input_target;
    bound.owner                                     = &provider;
    bound.virtual_address                           = mpp_buffer_get_ptr(dma.buffer);
    bound.fd                                        = mpp_buffer_get_fd(dma.buffer);
    bound.bytes                                     = bytes;
    bound.height = bound.width = 320;
    bound.channels             = 3;
    bound.width_stride         = stride;
    bound.generation           = 1;
    bound.frame_ready          = true;
    REQUIRE(bound.Matches(320, 320));

    Resize resize;
    resize.dsize = {320, 320};
    RknnResizeNode node;
    node.SetSharedResource(&resource);
    node.LoadParam(&resize);
    REQUIRE(bool(node.InferTopShapes()));
    auto image  = std::make_shared<Blob>(PackedImageDesc(320, 640, IMAGE_RGB), true);
    auto output = std::make_shared<Blob>(PackedImageDesc(320, 320, IMAGE_RGB), true);
    std::vector<std::shared_ptr<Blob>> inputs{image}, outputs{output};
    const auto before = GetInferencePipelineMetrics().Snapshot();
    for (const uint8_t value : {59, 131}) {
        std::fill_n(static_cast<uint8_t*>(image->GetHandle().base), 640 * 320 * 3, value);
        REQUIRE(bool(node.Forward(inputs, outputs)));
        CHECK_FALSE(bound.frame_ready);
        CHECK(static_cast<const uint8_t*>(output->GetHandle().base)[0] == value);
    }
    const auto after = GetInferencePipelineMetrics().Snapshot();
    CHECK(after.rknn_cpu_resize_fallback_calls == before.rknn_cpu_resize_fallback_calls);
    CHECK(after.rknn_rga_resize_color_calls >= before.rknn_rga_resize_color_calls + 2);
}

TEST_CASE("RKNN classifier crop-resize keeps an exact CPU fallback", "[nn][rknn][rga][crop-resize]") {
    using namespace cosmo::nn;
    ScopedEnvironment force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "1");
    CropResize crop;
    crop.h_top_crop    = {0.0f};
    crop.h_bottom_crop = {0.0f};
    crop.w_left_crop   = {0.0f};
    crop.w_right_crop  = {0.0f};
    crop.dsize         = {4, 4};
    crop.gravity       = 0;

    SharedResource resource;
    RknnCropResizeNode node;
    node.SetSharedResource(&resource);
    node.LoadParam(&crop);
    REQUIRE(bool(node.InferTopShapes()));
    auto image   = std::make_shared<Blob>(PackedImageDesc(4, 4, IMAGE_BGR), true);
    auto* pixels = static_cast<uint8_t*>(image->GetHandle().base);
    for (size_t pixel = 0; pixel < 16; ++pixel) {
        pixels[pixel * 3]     = 10;
        pixels[pixel * 3 + 1] = 20;
        pixels[pixel * 3 + 2] = 30;
    }
    int host_requests = 0;
    BlobHandle deferred_handle;
    deferred_handle.host_data_provider = [image, &host_requests]() {
        ++host_requests;
        return image->GetHandle().base;
    };
    auto deferred_image = std::make_shared<Blob>(image->GetBlobDesc(), deferred_handle);
    BlobDesc rect_desc;
    rect_desc.device_type = DEVICE_NAIVE;
    rect_desc.data_type   = DATA_TYPE_INT32;
    rect_desc.dims        = {1, 4};
    auto rect             = std::make_shared<Blob>(rect_desc, true);
    auto* rect_data       = static_cast<int32_t*>(rect->GetHandle().base);
    rect_data[0]          = 0;
    rect_data[1]          = 0;
    rect_data[2]          = 4;
    rect_data[3]          = 4;
    BlobDesc top_desc;
    top_desc.device_type = DEVICE_NAIVE;
    top_desc.data_type   = DATA_TYPE_UINT8;
    top_desc.dims        = node.GetTopBlobShapes().front();
    auto top             = std::make_shared<Blob>(top_desc, true);

    const auto before = GetInferencePipelineMetrics().Snapshot();
    std::vector<std::shared_ptr<Blob>> images{deferred_image};
    std::vector<std::shared_ptr<Blob>> rects{rect};
    std::vector<std::shared_ptr<Blob>> tops{top};
    REQUIRE(bool(node.Forward(images, rects, tops)));
    CHECK(host_requests > 0);
    const auto after = GetInferencePipelineMetrics().Snapshot();
    CHECK(after.rknn_rga_crop_resize_failures == before.rknn_rga_crop_resize_failures + 1);
    CHECK(after.rknn_cpu_crop_resize_fallback_calls == before.rknn_cpu_crop_resize_fallback_calls + 1);
    for (int frame = 0; frame < 5; ++frame)
        REQUIRE(bool(node.Forward(images, rects, tops)));
    const auto repeated = GetInferencePipelineMetrics().Snapshot();
    CHECK(repeated.rknn_rga_crop_resize_failures == after.rknn_rga_crop_resize_failures);
    CHECK(repeated.rknn_cpu_crop_resize_fallback_calls == after.rknn_cpu_crop_resize_fallback_calls + 5);
    CHECK(top->GetBlobDesc().data_format == DATA_FORMAT_NHWC);
    CHECK(top->GetBlobDesc().image_format == IMAGE_RGB);
    const auto* output = static_cast<const uint8_t*>(top->GetHandle().base);
    CHECK(output[0] == 30);
    CHECK(output[1] == 20);
    CHECK(output[2] == 10);
}

TEST_CASE("RKNN native input failure is bounded while host RGA keeps processing frames",
          "[nn][rknn][rga][mpp-dmabuf]") {
    using namespace cosmo::nn;
    ScopedEnvironment enable_native("COSMO_RKNN_MPP_DMABUF", "1");
    ScopedEnvironment no_force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "0");
    // Exercise both deterministic import failure and real full-range BT.709
    // CSC. Some supported runtimes accept CSC; others must fall back only once.
    const bool force_import_failure = GENERATE(true, false);
    ScopedEnvironment native_failure("COSMO_RKNN_MPP_DMABUF_FORCE_FAIL", force_import_failure ? "1" : "0");
    struct NativeBuffer {
        MppBufferGroup group{nullptr};
        MppBuffer buffer{nullptr};
        ~NativeBuffer() {
            if (buffer)
                mpp_buffer_put(buffer);
            if (group)
                mpp_buffer_group_put(group);
        }
    } native;
    constexpr int width    = 640;
    constexpr int height   = 320;
    constexpr size_t bytes = width * height * 3 / 2;
    REQUIRE(mpp_buffer_group_get_internal(&native.group, MPP_BUFFER_TYPE_DRM) == MPP_OK);
    REQUIRE(mpp_buffer_get(native.group, &native.buffer, bytes) == MPP_OK);
    REQUIRE(mpp_buffer_sync_begin(native.buffer) == MPP_OK);
    auto* yuv = static_cast<uint8_t*>(mpp_buffer_get_ptr(native.buffer));
    REQUIRE(yuv != nullptr);
    std::fill(yuv, yuv + bytes, 128);
    REQUIRE(mpp_buffer_sync_end(native.buffer) == MPP_OK);

    auto host   = std::make_shared<Blob>(PackedImageDesc(height, width, IMAGE_RGB), true);
    auto handle = host->GetHandle();
    std::fill_n(static_cast<uint8_t*>(handle.base), width * height * 3, 128);
    handle.native_image       = {mpp_buffer_get_fd(native.buffer),
                                 bytes,
                                 width,
                                 height,
                                 width,
                                 height,
                                 IMAGE_NV12,
                                 NativeImageColorSpace::Bt709,
                                 NativeImageColorRange::Full};
    int host_requests         = 0;
    handle.base               = nullptr;
    handle.host_data_provider = [host, &host_requests]() {
        ++host_requests;
        return host->GetHandle().base;
    };
    auto image = std::make_shared<Blob>(host->GetBlobDesc(), handle);
    SharedResource resource;
    RknnResizeNode resize_node;
    RknnCropResizeNode crop_node;
    BlobDesc rect_desc;
    rect_desc.device_type = DEVICE_NAIVE;
    rect_desc.data_type   = DATA_TYPE_INT32;
    rect_desc.dims        = {1, 4};
    auto rect             = std::make_shared<Blob>(rect_desc, true);
    const std::array<int32_t, 4> bounds{0, 0, width, height};
    std::copy(bounds.begin(), bounds.end(), static_cast<int32_t*>(rect->GetHandle().base));
    bool crop_test = false;
    SECTION("detector letterbox") {
        Resize param;
        param.dsize   = {640, 640};
        param.gravity = 1;
        param.color   = {114, 114, 114};
        resize_node.SetSharedResource(&resource);
        resize_node.LoadParam(&param);
        REQUIRE(bool(resize_node.InferTopShapes()));
    }
    SECTION("classifier crop") {
        crop_test = true;
        CropResize param;
        param.h_top_crop = param.h_bottom_crop = param.w_left_crop = param.w_right_crop = {0.0f};
        param.dsize                                                                     = {384, 384};
        param.gravity                                                                   = 0;
        crop_node.SetSharedResource(&resource);
        crop_node.LoadParam(&param);
        REQUIRE(bool(crop_node.InferTopShapes()));

        constexpr std::string_view chip = COSMO_RKNN_TARGET_CHIP;
        const int roi_width = (chip == "rk3576" || chip == "rk3588") ? GENERATE(640, 623, 68, 64, 55) : width;
        CAPTURE(roi_width, force_import_failure);
        if (roi_width != width) {
            // Vertical and horizontal stripes reveal a one-pixel shift on either axis.
            // The ROI ends exactly at the bottom right corner of the NV12 source.
            const int y = roi_width == 64 ? 10 : 9;
            const std::array<int32_t, 4> roi{width - roi_width, y, roi_width, height - y};
            std::copy(roi.begin(), roi.end(), static_cast<int32_t*>(rect->GetHandle().base));
            auto* rgb = static_cast<uint8_t*>(host->GetHandle().base);
            REQUIRE(mpp_buffer_sync_begin(native.buffer) == MPP_OK);
            for (int i = 0; i < width * height; ++i) {
                const bool white = (i < width * height / 2 ? i : i / width) % 2 == 0;
                yuv[i]           = white ? 235 : 16;
                std::fill_n(rgb + 3 * i, 3, white ? 255 : 0);
            }
            REQUIRE(mpp_buffer_sync_end(native.buffer) == MPP_OK);
            handle.native_image.color_space = NativeImageColorSpace::Bt601;
            handle.native_image.color_range = NativeImageColorRange::Limited;
            image->SetHandle(handle);
            const auto desc = PackedImageDesc(384, 384, IMAGE_RGB);
            std::vector<std::shared_ptr<Blob>> reference{std::make_shared<Blob>(desc, true)};
            std::vector<std::shared_ptr<Blob>> actual{std::make_shared<Blob>(desc, true)};
            std::vector<std::shared_ptr<Blob>> packed{host}, borrowed{image}, rects{rect};
            REQUIRE(bool(crop_node.Forward(packed, rects, reference)));
            const auto before = GetInferencePipelineMetrics().Snapshot();
            REQUIRE(bool(crop_node.Forward(borrowed, rects, actual)));
            const auto after = GetInferencePipelineMetrics().Snapshot();
            CHECK(host_requests == (force_import_failure ? 1 : 0));
            CHECK(after.rknn_rga_crop_dmabuf_frames - before.rknn_rga_crop_dmabuf_frames ==
                  (force_import_failure ? 0 : 1));
            CHECK(after.rknn_rga_crop_host_fallbacks - before.rknn_rga_crop_host_fallbacks <=
                  (force_import_failure ? 1 : 0));
            if (!force_import_failure) {
                const bool narrow = chip == "rk3588" && roi_width < 68;
                CHECK(after.rknn_cpu_crop_resize_fallback_calls -
                          before.rknn_cpu_crop_resize_fallback_calls ==
                      static_cast<uint64_t>(narrow));
            }
            const auto* expected = static_cast<const uint8_t*>(reference[0]->GetHandle().base);
            const auto* result   = static_cast<const uint8_t*>(actual[0]->GetHandle().base);
            CHECK(std::equal(expected, expected + 384 * 384 * 3, result,
                             [](int a, int b) { return std::abs(a - b) <= 2; }));
            return;
        }
    }
    BlobDesc top_desc = PackedImageDesc(crop_test ? 384 : 640, crop_test ? 384 : 640, IMAGE_RGB);
    auto top          = std::make_shared<Blob>(top_desc, true);
    std::vector<std::shared_ptr<Blob>> images{image}, rects{rect}, tops{top};
    const auto before = GetInferencePipelineMetrics().Snapshot();
    for (int frame = 0; frame < 6; ++frame) {
        REQUIRE(bool(crop_test ? crop_node.Forward(images, rects, tops) : resize_node.Forward(images, tops)));
        const auto* output  = static_cast<const uint8_t*>(top->GetHandle().base);
        const size_t center = crop_test ? (192 * 384 + 192) * 3 : (320 * 640 + 320) * 3;
        for (int channel = 0; channel < 3; ++channel)
            CHECK(std::abs(static_cast<int>(output[center + channel]) - 128) <= 2);
    }
    const auto after     = GetInferencePipelineMetrics().Snapshot();
    const auto fallbacks = after.rknn_mpp_dmabuf_fallbacks - before.rknn_mpp_dmabuf_fallbacks;
    CHECK(fallbacks <= 1);
    if (force_import_failure)
        CHECK(fallbacks == 1);
    if (fallbacks > 0)
        CHECK(host_requests > 0);
    else
        CHECK(host_requests == 0);
    CHECK(after.rknn_cpu_resize_fallback_calls == before.rknn_cpu_resize_fallback_calls);
    CHECK(after.rknn_cpu_crop_resize_fallback_calls == before.rknn_cpu_crop_resize_fallback_calls);
}

TEST_CASE("RKNN RGA failure falls back once to CPU while preserving native input mapping",
          "[nn][rknn][rga][fast-preprocess]") {
    using namespace cosmo::nn;
    ScopedEnvironment force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "1");
    Resize resize;
    resize.dsize   = {640, 640};
    resize.gravity = 1;
    resize.color   = {114, 114, 114};
    SharedResource resource;
    RknnResizeNode resize_node;
    resize_node.SetSharedResource(&resource);
    resize_node.LoadParam(&resize);
    REQUIRE(bool(resize_node.InferTopShapes()));

    auto bottom = std::make_shared<Blob>(PackedImageDesc(320, 640, IMAGE_BGR), true);
    BlobDesc resized_desc;
    resized_desc.device_type = DEVICE_NAIVE;
    resized_desc.data_type   = resize_node.GetTopBlobDataTypes().front();
    resized_desc.dims        = resize_node.GetTopBlobShapes().front();
    auto resized             = std::make_shared<Blob>(resized_desc, true);
    auto* source             = static_cast<uint8_t*>(bottom->GetHandle().base);
    std::fill(source, source + static_cast<size_t>(320) * 640 * 3, 128);

    int host_requests = 0;
    BlobHandle deferred_handle;
    deferred_handle.host_data_provider = [bottom, &host_requests]() {
        ++host_requests;
        return bottom->GetHandle().base;
    };
    auto deferred_bottom = std::make_shared<Blob>(bottom->GetBlobDesc(), deferred_handle);

    const auto before = GetInferencePipelineMetrics().Snapshot();
    std::vector<std::shared_ptr<Blob>> resize_bottoms{deferred_bottom};
    std::vector<std::shared_ptr<Blob>> resize_tops{resized};
    REQUIRE(bool(resize_node.Forward(resize_bottoms, resize_tops)));
    CHECK(host_requests > 0);
    const auto resized_metrics = GetInferencePipelineMetrics().Snapshot();
    CHECK(resized_metrics.rknn_rga_failures == before.rknn_rga_failures + 1);
    CHECK(resized_metrics.rknn_cpu_resize_fallback_calls == before.rknn_cpu_resize_fallback_calls + 1);

    // A frame-local fallback used to retry the failed RGA path on every frame.
    // Keep processing frames while verifying that hardware attempts stop.
    for (int frame = 0; frame < 5; ++frame)
        REQUIRE(bool(resize_node.Forward(resize_bottoms, resize_tops)));
    const auto repeated_metrics = GetInferencePipelineMetrics().Snapshot();
    CHECK(repeated_metrics.rknn_rga_failures == resized_metrics.rknn_rga_failures);
    CHECK(repeated_metrics.rknn_cpu_resize_fallback_calls ==
          resized_metrics.rknn_cpu_resize_fallback_calls + 5);

    Normalize normalize;
    normalize.mean   = {0.0f, 0.0f, 0.0f};
    normalize.scale  = 0.00392157f;
    normalize.is_bgr = false;
    RknnNormalizeNode normalize_node;
    normalize_node.SetSharedResource(&resource);
    normalize_node.LoadParam(&normalize);
    REQUIRE(bool(normalize_node.InferTopShapesWithBottoms({resized->GetBlobDesc().dims},
                                                          {resized->GetBlobDesc().data_type})));
    BlobDesc native_desc;
    native_desc.device_type = DEVICE_NAIVE;
    native_desc.data_type   = normalize_node.GetTopBlobDataTypes().front();
    native_desc.dims        = normalize_node.GetTopBlobShapes().front();
    auto native             = std::make_shared<Blob>(native_desc, true);
    std::vector<std::shared_ptr<Blob>> normalize_bottoms{resized};
    std::vector<std::shared_ptr<Blob>> normalize_tops{native};
    REQUIRE(bool(normalize_node.Forward(normalize_bottoms, normalize_tops)));
    CHECK(native->GetBlobDesc().data_type == DATA_TYPE_INT8);
    CHECK(native->GetBlobDesc().data_format == DATA_FORMAT_NHWC);
    CHECK(static_cast<const int8_t*>(native->GetHandle().base)[(320 * 640 + 320) * 3] == 0);
}

TEST_CASE("RKNN fallback rejects unavailable deferred pixels before reading a batch",
          "[nn][rknn][fast-preprocess][deferred-host]") {
    using namespace cosmo::nn;
    ScopedEnvironment force_fail("COSMO_RKNN_RGA_FORCE_FAIL", "1");
    BlobHandle failed_handle;
    int host_requests                = 0;
    failed_handle.host_data_provider = [&]() -> void* {
        ++host_requests;
        return nullptr;
    };
    auto image = std::make_shared<Blob>(PackedImageDesc(4, 4, IMAGE_BGR), failed_handle);
    SharedResource resource;
    SECTION("detector resize") {
        Resize param;
        param.dsize   = {640, 640};
        param.gravity = 1;
        param.color   = {114, 114, 114};
        RknnResizeNode node;
        node.SetSharedResource(&resource);
        node.LoadParam(&param);
        REQUIRE(bool(node.InferTopShapes()));
        auto top = std::make_shared<Blob>(PackedImageDesc(640, 640, IMAGE_RGB), true);
        std::vector<std::shared_ptr<Blob>> images{image}, tops{top};
        CHECK_FALSE(bool(node.Forward(images, tops)));
    }
    SECTION("later classifier image") {
        CropResize param;
        param.h_top_crop = param.h_bottom_crop = param.w_left_crop = param.w_right_crop = {0.0f};
        param.dsize                                                                     = {4, 4};
        param.gravity                                                                   = 0;
        RknnCropResizeNode node;
        node.SetMaxBatch(2);
        node.SetSharedResource(&resource);
        node.LoadParam(&param);
        REQUIRE(bool(node.InferTopShapes()));
        auto available = std::make_shared<Blob>(PackedImageDesc(4, 4, IMAGE_BGR), true);
        BlobDesc rect_desc;
        rect_desc.device_type = DEVICE_NAIVE;
        rect_desc.data_type   = DATA_TYPE_INT32;
        rect_desc.dims        = {1, 4};
        auto rect             = std::make_shared<Blob>(rect_desc, true);
        const std::array<int32_t, 4> bounds{0, 0, 4, 4};
        std::copy(bounds.begin(), bounds.end(), static_cast<int32_t*>(rect->GetHandle().base));
        auto top_desc    = PackedImageDesc(4, 4, IMAGE_BGR);
        top_desc.dims[0] = 2;
        auto top         = std::make_shared<Blob>(top_desc, true);
        auto* output     = static_cast<uint8_t*>(top->GetHandle().base);
        std::fill_n(output, 2 * 4 * 4 * 3, uint8_t{91});
        std::vector<std::shared_ptr<Blob>> images{available, image}, rects{rect, rect}, tops{top};
        CHECK_FALSE(bool(node.Forward(images, rects, tops)));
        CHECK(std::all_of(output, output + 2 * 4 * 4 * 3, [](uint8_t value) { return value == 91; }));
    }
    CHECK(host_requests > 0);
}

#endif
