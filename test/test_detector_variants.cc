#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <nlohmann/json.hpp>

#include "catch_amalgamated.hpp"
#include "infer/AiDetectorUnify.h"
#include "mem/MemoryPoolMng.h"
#ifdef COSMO_NN_USE_SOPHON_BACKEND
#include "bmlib_runtime.h"
#include "mem/AllocatorSophon.h"
#include "mem/DeviceContext.h"
#include "support/ScopedServiceOverride.h"
#else
#include "mem/AllocatorCpu.h"
#endif

namespace cosmo {
namespace {
    class VariantFrames {
    public:
        explicit VariantFrames(int bytes)
#ifdef COSMO_NN_USE_SOPHON_BACKEND
            : registration_(device_), pool_(std::make_unique<mem::AllocatorSophon>(device_), {bytes}) {
#else
            : pool_(std::make_unique<mem::AllocatorCpu>(), {bytes}) {
#endif
            mem::SetMemoryPoolContext(&pool_);
        }
        ~VariantFrames() {
            mem::SetMemoryPoolContext(nullptr);
        }

        VideoFramePtr Load(const std::filesystem::path& path, int width, int height) {
            auto frame = std::make_shared<media::VideoFrame>(width, height, media::PixelFormat::PIXEL_BGR8);
            REQUIRE(frame->Active());
            std::vector<uint8_t> pixels(frame->GetSize());
            REQUIRE(std::filesystem::file_size(path) == pixels.size());
            std::ifstream stream(path, std::ios::binary);
            REQUIRE(stream.read(reinterpret_cast<char*>(pixels.data()), pixels.size()).good());
#ifdef COSMO_NN_USE_SOPHON_BACKEND
            auto* memory = reinterpret_cast<bm_device_mem_t*>(frame->GetData());
            REQUIRE(memory != nullptr);
            REQUIRE(bm_memcpy_s2d_partial(reinterpret_cast<bm_handle_t>(device_.GetMediaHandle()), *memory,
                                          pixels.data(),
                                          static_cast<unsigned int>(pixels.size())) == BM_SUCCESS);
#else
            std::copy(pixels.begin(), pixels.end(), frame->GetData());
#endif
            return frame;
        }

    private:
#ifdef COSMO_NN_USE_SOPHON_BACKEND
        mem::DeviceContext device_;
        test::ScopedServiceOverride<mem::IDeviceContext> registration_;
#endif
        mem::MemoryPoolMng pool_;
    };

    std::vector<AiDetectRstEl> DetectFrame(AiDetectorUnify& detector, const VideoFramePtr& image) {
        std::vector<std::vector<AiDetectRstEl>> results;
        REQUIRE(detector.Detect({image}, {}, results) == util::ErrorEnum::Success);
        REQUIRE(results.size() == 1);
        return std::move(results.front());
    }

    void CompareScores(const AiConfidence& actual, const AiConfidence& baseline) {
        CHECK(actual.label == baseline.label);
        CHECK(std::isfinite(actual.confidence));
        CHECK(actual.confidence == Catch::Approx(baseline.confidence).margin(1e-4f));
    }
}  // namespace

// The private manifest pairs each packaged variant with its independent, fixed-size reference.
TEST_CASE("Detector presets reproduce standalone inference on the same frames", "[.detector-variants]") {
    const auto* file = std::getenv("COSMO_TEST_VARIANTS");
    REQUIRE(file != nullptr);
    const auto root = std::filesystem::absolute(file).parent_path();
    std::ifstream stream(file);
    const auto manifest = nlohmann::json::parse(stream);
    const int width     = manifest.at("width");
    const int height    = manifest.at("height");
    REQUIRE(width > 0);
    REQUIRE(width <= 8192);
    REQUIRE(height > 0);
    REQUIRE(height <= 8192);
    VariantFrames frames(width * height * 3);
    REQUIRE_FALSE(manifest.at("models").empty());
    for (const auto& model : manifest.at("models")) {
        const auto dir  = root / model.at("directory").get<std::string>();
        const auto code = model.at("code").get<std::string>();
        REQUIRE(model.at("references").size() == 4);
        REQUIRE_FALSE(model.at("images").empty());
        size_t detections = 0;
        for (const auto& ref : model.at("references")) {
            const auto value = ref.at("size").get<std::string>();
            CAPTURE(code, value);
            InferenceInputSize size;
            REQUIRE(ParseInferenceInputSize(value, size));
            AiDetectorUnify candidate(code, (dir / "config.json").string(), dir.string());
            AiDetectorUnify baseline(code, (root / ref.at("config").get<std::string>()).string(),
                                     (root / ref.at("file").get<std::string>()).string());
            REQUIRE(candidate.Init(size) == util::ErrorEnum::Success);
            REQUIRE(baseline.Init() == util::ErrorEnum::Success);
            for (const auto& path : model.at("images")) {
                auto image          = frames.Load(root / path.get<std::string>(), width, height);
                const auto actual   = DetectFrame(candidate, image);
                const auto expected = DetectFrame(baseline, image);
                REQUIRE(actual.size() == expected.size());
                detections += actual.size();
                for (size_t i = 0; i < actual.size(); ++i) {
                    const auto& a = actual[i];
                    const auto& b = expected[i];
                    CHECK(a.box.x == b.box.x);
                    CHECK(a.box.y == b.box.y);
                    CHECK(a.box.width == b.box.width);
                    CHECK(a.box.height == b.box.height);
                    CompareScores(a.confidence, b.confidence);
                    REQUIRE(a.classifyRst.size() == b.classifyRst.size());
                    for (size_t j = 0; j < a.classifyRst.size(); ++j)
                        CompareScores(a.classifyRst[j], b.classifyRst[j]);
                }
            }
        }
        REQUIRE(detections > 0);
    }
}
}  // namespace cosmo
