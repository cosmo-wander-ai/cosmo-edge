#include <cstdint>
#include <memory>
#include <vector>

#include "catch_amalgamated.hpp"
#include "nn/pipeline/advanced_pipeline.h"

#ifdef COSMO_NN_USE_SOPHON_BACKEND
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "infer/Sam2SegmenterUnify.h"
#include "media/OsdTextRenderer.h"
#include "media/VideoFrameProcSophon.h"
#include "mem/DeviceContext.h"
#include "service/infra/impl/MemoryPoolServiceImpl.h"
#include "support/ScopedServiceOverride.h"
#endif

namespace cosmo::nn {

TEST_CASE("Both segmentation pipelines retain their model identity and reject missing graph data",
          "[segmentation-output]") {
    const std::string type = GENERATE("SAM2", "segmentation");
    std::unique_ptr<ModelPipeline> pipeline(ModelPipelineRegistry::Instance().Create(type));
    REQUIRE(pipeline);
    CHECK(pipeline->GetModelType() == type);
    CHECK(pipeline->GetOutputCategory() == OutputCategory::SEGMENTATION);
    CHECK_FALSE(bool(pipeline->Forward({})));
    std::vector<std::vector<uint8_t>> masks{{42}};
    CHECK_FALSE(bool(pipeline->ParseSegmentationOutput(masks)));
    CHECK(masks.empty());
}

TEST_CASE("Segmentation keeps one byte per pixel for batched label maps", "[segmentation-output]") {
    BlobDesc desc;
    desc.data_type   = DATA_TYPE_UINT8;
    desc.dims        = {2, 1, 2};
    uint8_t labels[] = {0, 255, 7, 8};
    auto blob        = std::make_shared<Blob>(desc, BlobHandle{labels});

    std::vector<std::vector<uint8_t>> output;
    REQUIRE(bool(DecodeSegmentationMasks({blob}, {{2, 1}, {2, 2}}, output)));
    REQUIRE(output.size() == 2);
    CHECK(output[0] == std::vector<uint8_t>{0, 255});
    CHECK(output[1] == std::vector<uint8_t>{7, 8, 7, 8});
}

TEST_CASE("Segmentation reduces NCHW scores before scaling each image", "[segmentation-output]") {
    BlobDesc desc;
    desc.data_type = DATA_TYPE_FLOAT;
    desc.dims      = {2, 3, 2, 2};
    // The last pixel of the first image ties, so the first winning class must be kept.
    float scores[] = {5, 0, 0, 3, 0, 5, 0, 3, 0, 1, 4, 2, -9, -4, -2, -1, -3, -1, -5, -9, -1, -2, -8, 0};
    auto blob      = std::make_shared<Blob>(desc, BlobHandle{scores});

    std::vector<std::vector<uint8_t>> output;
    REQUIRE(bool(DecodeSegmentationMasks({blob}, {{2, 2}, {1, 2}}, output)));
    REQUIRE(output.size() == 2);
    CHECK(output[0] == std::vector<uint8_t>{0, 1, 2, 0});
    CHECK(output[1] == std::vector<uint8_t>{2, 0});
}

TEST_CASE("Segmentation rejects invalid tensors without returning stale masks", "[segmentation-output]") {
    BlobDesc desc;
    desc.data_type = DATA_TYPE_FLOAT;
    desc.dims      = {1, 1, 1, 1};
    float score    = 1.0f;
    auto blob      = std::make_shared<Blob>(desc, BlobHandle{&score});
    std::vector<std::vector<uint8_t>> output{{42}};
    CHECK_FALSE(bool(DecodeSegmentationMasks({blob}, {}, output)));
    CHECK(output.empty());
    CHECK_FALSE(bool(DecodeSegmentationMasks({blob}, {{0, 1}}, output)));
    blob->GetBlobDesc().dims = {1, 0, 1, 1};
    CHECK_FALSE(bool(DecodeSegmentationMasks({blob}, {{1, 1}}, output)));
    blob->GetBlobDesc().dims = {1, 257, 1, 1};
    CHECK_FALSE(bool(DecodeSegmentationMasks({blob}, {{1, 1}}, output)));
    blob->GetBlobDesc().dims = {1, 1, 1};
    CHECK_FALSE(bool(DecodeSegmentationMasks({blob}, {{1, 1}}, output)));
    blob->GetBlobDesc().data_type = DATA_TYPE_UINT8;
    blob->ClearHandle();
    CHECK_FALSE(bool(DecodeSegmentationMasks({blob}, {{1, 1}}, output)));
}

#ifdef COSMO_NN_USE_SOPHON_BACKEND
TEST_CASE("Sophon SAM2 returns one binary mask at the original image size", "[.sam2-device]") {
    const auto* model_dir  = std::getenv("COSMO_TEST_SAM2_MODEL_DIR");
    const auto* image_path = std::getenv("COSMO_TEST_IMAGE_PATH");
    REQUIRE(model_dir != nullptr);
    REQUIRE(image_path != nullptr);
    const std::filesystem::path model(model_dir);
    std::ifstream file(image_path, std::ios::binary);
    REQUIRE(file.good());
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)),
                                     std::istreambuf_iterator<char>());

    mem::DeviceContext context;
    test::ScopedServiceOverride<mem::IDeviceContext> registration(context);
    service::MemoryPoolServiceImpl pool;
    media::OsdTextRenderer osd;
    media::VideoFrameProcSophon frames(context.GetMediaHandle(), osd);
    auto decoded = frames.DecodeJpeg(bytes);
    REQUIRE(VideoFrameValid(decoded));
    auto image = frames.I4202BGR(decoded);
    REQUIRE(VideoFrameValid(image));

    Sam2SegmenterUnify segmenter("sam2", (model / "config.json").string(), (model / "model.nn").string());
    REQUIRE(segmenter.Init() == util::ErrorEnum::Success);
    Sam2PromptInput prompt;
    prompt.coords = {0.f, 0.f, static_cast<float>(image->GetWidth()), static_cast<float>(image->GetHeight())};
    std::vector<AiDetectRstEl> result;
    REQUIRE(segmenter.Segment({image}, {prompt}, result) == util::ErrorEnum::Success);
    REQUIRE(result.size() == 1);
    const auto& mask = result.front().mask;
    CHECK(mask.width == static_cast<int>(image->GetWidth()));
    CHECK(mask.height == static_cast<int>(image->GetHeight()));
    REQUIRE(mask.data.size() == image->GetWidth() * image->GetHeight());
    CHECK(std::all_of(mask.data.begin(), mask.data.end(),
                      [](uint8_t pixel) { return pixel == 0 || pixel == 255; }));
}
#endif

}  // namespace cosmo::nn
