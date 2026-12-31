#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"
#include "infer/SecondaryClassifier.h"
#include "nn/core/blob.h"
#include "nn/node/yolo_e2e_decode_node.h"
#include "nn/utils/op.h"
#include "util/UuidUtil.h"

#ifdef COSMO_NN_USE_CPU_BACKEND
#include "infer/AiDetectorUnify.h"
#include "onnxruntime_cxx_api.h"
#include "support/ScopedFrameMemoryPool.h"
#endif

namespace fs = std::filesystem;
using namespace cosmo;

namespace {

struct ModelDirectory {
    fs::path path = fs::temp_directory_path() / util::GenerateUUID();
    ModelDirectory() {
        REQUIRE(fs::create_directory(path));
    }
    ~ModelDirectory() {
        std::error_code ec;
        fs::remove_all(path, ec);
    }
};

AiDetectRstEl MakeSecondaryTarget(float primary_conf, const std::vector<std::pair<std::string, float>>& attrs,
                                  const std::string& code = "9000001") {
    AiDetectRstEl el;
    el.hasJointPersonAttributes = true;
    el.confidence               = {"class_0", code, primary_conf, AiAnnotationSource::Detection, "det-1"};
    for (const auto& [label, conf] : attrs) {
        el.classifyRst.push_back({label, code, conf, AiAnnotationSource::Classification, "cls-" + label});
        el.attrRst.push_back({label, label, code, conf, AiAnnotationSource::Classification, "cls-" + label});
    }
    return el;
}

float FindScore(const std::vector<AiConfidence>& scores, const std::string& label) {
    for (const auto& s : scores) {
        if (s.label == label) {
            return s.confidence;
        }
    }
    return -1.0f;
}

float FindAttrScore(const std::vector<AiAttribute>& attrs, const std::string& label) {
    for (const auto& a : attrs) {
        if (a.label == label) {
            return a.confidence;
        }
    }
    return -1.0f;
}

#ifdef COSMO_NN_USE_CPU_BACKEND
// The verifier exposes the first normalized pixel as its score and returns three padding rows.
void WriteTestNetwork(const fs::path& path, bool verifier, int detector_size = 32, float score = .81f) {
    Ort::Env env(ORT_LOGGING_LEVEL_WARNING, "secondary-classifier-test");
    Ort::Graph graph;
    const int size                   = verifier ? 2 : detector_size;
    const std::vector<int64_t> shape = verifier ? std::vector<int64_t>{4, 3} : std::vector<int64_t>{1, 4, 6};
    const Ort::TensorTypeAndShapeInfo input_type(ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, {1, 3, size, size});
    const Ort::TensorTypeAndShapeInfo output_type(ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, shape);
    std::vector<Ort::ValueInfo> inputs, outputs;
    inputs.emplace_back("images", Ort::TypeInfo::CreateTensorInfo(input_type.GetConst()).GetConst());
    outputs.emplace_back("output", Ort::TypeInfo::CreateTensorInfo(output_type.GetConst()).GetConst());
    graph.SetInputs(inputs);
    graph.SetOutputs(outputs);
    Ort::AllocatorWithDefaultOptions allocator;
    if (verifier) {
        const int64_t rank = 2;
        auto dims          = Ort::Value::CreateTensor<int64_t>(allocator, &rank, 1);
        std::copy(shape.begin(), shape.end(), dims.GetTensorMutableData<int64_t>());
        graph.AddInitializer("shape", dims, false);
        Ort::Node reshape("Reshape", "", "scores", {"images", "shape"}, {"output"});
        graph.AddNode(reshape);
    } else {
        // Two eligible boxes, an unrelated label and a box below the stage-two gate.
        const float boxes[] = {4, 4,  9, 9,  score, 0, 20, 4,  25, 9,  .81f, 0,
                               4, 16, 9, 21, .2f,   1, 20, 16, 25, 21, .12f, 0};
        auto rows           = Ort::Value::CreateTensor<float>(allocator, shape.data(), shape.size());
        std::copy(std::begin(boxes), std::end(boxes), rows.GetTensorMutableData<float>());
        graph.AddInitializer("output", rows, false);
    }
    Ort::Model model({{"", 13}});
    model.AddGraph(graph);
    Ort::SessionOptions options;
    options.SetGraphOptimizationLevel(ORT_DISABLE_ALL);
    options.SetIntraOpNumThreads(1).SetOptimizedModelFilePath(path.c_str());
    Ort::Session session(env, model, options);
}
#endif

}  // namespace

#ifdef COSMO_NN_USE_CPU_BACKEND
TEST_CASE("Detector loads only the selected static ONNX file and leaves other instances intact",
          "[nn][input-sizes]") {
    ModelDirectory directory;
    auto path = directory.path / "config.json";
    std::ofstream(path) << R"({
        "model_type":"yolo26_det","models":[{"inputs":[{"name":"images","shape":[1,3,32,32]}],
        "outputs":[{"name":"output","shape":[1,4,6]}],"params":{"input_size":[32,32],
        "input_variants":[{"input_size":[64,64],"file_name":"large.onnx"},
                          {"input_size":[32,32],"file_name":"default.onnx"},
                          {"input_size":[48,48],"file_name":"missing.onnx"},
                          {"input_size":[96,96],"file_name":"invalid.onnx"}],
        "confidence_threshold":0.1}}],
        "labels":[{"id":"0","name":"target","threshold":[0.1]},{"id":"1","name":"other","threshold":[0.1]}]
    })";
    WriteTestNetwork(directory.path / "default.onnx", false, 32, .91f);
    WriteTestNetwork(directory.path / "large.onnx", false, 64, .97f);
    std::ofstream(directory.path / "invalid.onnx") << "invalid";
    test::ScopedFrameMemoryPool pool;
    AiDetectorUnify normal("test", path.string(), directory.path.string());
    AiDetectorUnify large("test", path.string(), directory.path.string());
    AiDetectorUnify missing("test", path.string(), directory.path.string());
    REQUIRE(normal.Init() == util::ErrorEnum::Success);
    REQUIRE(large.Init(InferenceInputSize{64, 64}) == util::ErrorEnum::Success);
    CHECK(missing.Init(InferenceInputSize{48, 48}) == util::ErrorEnum::Failed);
    CHECK(missing.Init(InferenceInputSize{96, 96}) == util::ErrorEnum::Failed);
    auto image = std::make_shared<media::VideoFrame>(32, 32, media::PixelFormat::PIXEL_BGR8);
    REQUIRE(image->Active());
    std::fill_n(image->GetData(), 32 * 32 * 3, 128);
    for (auto* detector : {&normal, &large, &normal}) {
        std::vector<std::vector<AiDetectRstEl>> results;
        REQUIRE(detector->Detect({image}, {}, results) == util::ErrorEnum::Success);
        REQUIRE(results.size() == 1);
        REQUIRE_FALSE(results[0].empty());
        CHECK(results[0][0].confidence.confidence == Catch::Approx(detector == &large ? .97f : .91f));
    }
}

TEST_CASE("Secondary classifier retries initialization and filters only fused ROIs with padded outputs",
          "[secondary_classifier]") {
    ModelDirectory directory;
    const auto& dir = directory.path;
    std::ofstream(dir / "config.json") << R"({
        "model_type":"yolo26_det","models":[{"inputs":[{"name":"images","shape":[1,3,32,32]}],
        "outputs":[{"name":"output","shape":[1,4,6]}],"params":{"input_size":[32,32],"confidence_threshold":0.1}}],
        "labels":[{"id":"0","name":"target","threshold":[0.1]},{"id":"1","name":"other","threshold":[0.1]}],
        "secondary_classifier":{"target":"primary","target_labels":["target"],"min_score":0.15,
        "min_output_score":0.25,"crop_scale":2.0,"blend_mode":"geometric","blend_weights":{"target":0.5}}
    })";
    std::ofstream(dir / "secondary_config.cfg") << R"({
        "model_type":"classify","models":[{"max_batch":4,"inputs":[{"name":"images","shape":[1,3,2,2]}],
        "outputs":[{"name":"output","shape":[4,3]}],"params":{"input_size":[2,2],"normalize_scale":0.00392156862745098}}],
        "labels":[{"id":"0","name":"target","threshold":[0]}]
    })";
    WriteTestNetwork(dir / "model.onnx", false);
    std::ofstream(dir / "secondary.cenn") << "invalid model";
    AiDetectorUnify detector("test", (dir / "config.json").string(), (dir / "model.onnx").string());
    REQUIRE(detector.Init() == util::ErrorEnum::Failed);
    size_t batch = 0;
    REQUIRE(detector.GetMaxBatchSize(batch) == util::ErrorEnum::NotInit);
    WriteTestNetwork(dir / "secondary.cenn", true);
    REQUIRE(detector.Init() == util::ErrorEnum::Success);

    test::ScopedFrameMemoryPool pool;
    auto image = std::make_shared<media::VideoFrame>(32, 32, media::PixelFormat::PIXEL_BGR8);
    REQUIRE(image->Active());
    for (int y = 0; y < 32; ++y) {
        auto* row = image->GetData() + y * 32 * 3;
        std::fill_n(row, 16 * 3, 0);
        std::fill_n(row + 16 * 3, 16 * 3, 255);
    }
    std::vector<std::vector<AiDetectRstEl>> results;
    REQUIRE(detector.Detect({image}, {}, results) == util::ErrorEnum::Success);
    REQUIRE(results.size() == 1);
    const auto& kept = results.front();
    REQUIRE(kept.size() == 3);
    CHECK(kept[0].box.x == 20);
    CHECK(kept[0].confidence.confidence == Catch::Approx(.90f).margin(1e-5f));
    CHECK(kept[1].confidence.label == "other");
    CHECK(kept[1].confidence.confidence == Catch::Approx(.20f));
    CHECK(kept[2].confidence.confidence == Catch::Approx(.12f));
}
#endif

TEST_CASE("SecondaryClassifier secondary-target gating enforces score and label thresholds",
          "[secondary_classifier]") {
    SecondaryClassifierConfig cfg;
    cfg.enabled        = true;
    cfg.target         = "secondary";
    cfg.min_score      = 0.25f;
    cfg.min_attr_score = 0.10f;
    cfg.target_labels  = {"attr_0", "attr_1"};

    auto low_primary = MakeSecondaryTarget(0.20f, {{"attr_0", 0.50f}});
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(low_primary, cfg));

    auto low_attr = MakeSecondaryTarget(0.80f, {{"attr_0", 0.05f}, {"attr_2", 0.90f}});
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(low_attr, cfg));

    auto hit = MakeSecondaryTarget(0.60f, {{"attr_0", 0.12f}, {"attr_2", 0.85f}});
    REQUIRE(ShouldRunSecondaryClassifier(hit, cfg));

    cfg.target_labels.clear();
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.8f, {}), cfg));
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.8f, {{"other", 0.09f}}), cfg));
    REQUIRE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.8f, {{"other", 0.10f}}), cfg));
}

TEST_CASE("SecondaryClassifier blends secondary scores linearly with blend_min_score gate",
          "[secondary_classifier]") {
    SecondaryClassifierConfig cfg;
    cfg.enabled         = true;
    cfg.target          = "secondary";
    cfg.blend_mode      = "linear";
    cfg.blend_min_score = 0.10f;
    cfg.blend_weights   = {{"attr_0", 0.60f}, {"attr_1", 0.35f}, {"attr_2", 0.55f}};

    auto target = MakeSecondaryTarget(
        0.90f, {{"attr_0", 0.50f}, {"attr_1", 0.08f}, {"attr_2", 0.40f}, {"attr_3", 0.30f}});
    std::vector<AiConfidence> stage2{
        {"attr_0", "9000001", 0.10f, AiAnnotationSource::Classification, "v0"},
        {"attr_1", "9000001", 0.90f, AiAnnotationSource::Classification, "v1"},
        {"attr_2", "9000001", 0.80f, AiAnnotationSource::Classification, "v2"},
        {"attr_3", "9000001", 0.95f, AiAnnotationSource::Classification, "v3"},
    };

    FuseSecondaryClassifierScores(target, stage2, cfg);

    // attr_0: 0.40*0.50 + 0.60*0.10 = 0.26
    REQUIRE(FindScore(target.classifyRst, "attr_0") == Catch::Approx(0.26f).margin(1e-5f));
    REQUIRE(FindAttrScore(target.attrRst, "attr_0") == Catch::Approx(0.26f).margin(1e-5f));
    // attr_1: s1=0.08 < 0.10 -> untouched
    REQUIRE(FindScore(target.classifyRst, "attr_1") == Catch::Approx(0.08f).margin(1e-5f));
    REQUIRE(FindAttrScore(target.attrRst, "attr_1") == Catch::Approx(0.08f).margin(1e-5f));
    // attr_2: 0.45*0.40 + 0.55*0.80 = 0.62
    REQUIRE(FindScore(target.classifyRst, "attr_2") == Catch::Approx(0.62f).margin(1e-5f));
    // attr_3: no weight -> untouched
    REQUIRE(FindScore(target.classifyRst, "attr_3") == Catch::Approx(0.30f).margin(1e-5f));
}

TEST_CASE("SecondaryClassifier primary-target mode supports ROI scale and geometric blending",
          "[secondary_classifier]") {
    SecondaryClassifierConfig cfg;
    cfg.enabled          = true;
    cfg.target           = "primary";
    cfg.blend_mode       = "geometric";
    cfg.min_score        = 0.15f;
    cfg.target_labels    = {"label_a", "label_b"};
    cfg.crop_scale       = 2.0f;
    cfg.min_output_score = 0.25f;
    cfg.blend_weights    = {{"label_a", 0.50f}, {"label_b", 0.30f}};

    const util::Box inner(100, 100, 40, 20);
    const util::Box expanded = ExpandSecondaryCropBox(inner, 1920, 1080, cfg);
    REQUIRE(expanded.x == 80);
    REQUIRE(expanded.y == 90);
    REQUIRE(expanded.width == 80);
    REQUIRE(expanded.height == 40);

    const util::Box edge(5, 5, 40, 40);
    const util::Box clamped = ExpandSecondaryCropBox(edge, 100, 100, cfg);
    REQUIRE(clamped.x == 0);
    REQUIRE(clamped.y == 0);
    REQUIRE(clamped.width == 65);
    REQUIRE(clamped.height == 65);

    AiDetectRstEl neg;
    neg.confidence = {"label_a", "9000002", 0.81f, AiAnnotationSource::Detection, "m1"};
    REQUIRE(ShouldRunSecondaryClassifier(neg, cfg));
    std::vector<AiConfidence> s2_neg{
        {"label_a", "9000002", 0.04f, AiAnnotationSource::Classification, "v1"},
        {"label_b", "9000002", 0.01f, AiAnnotationSource::Classification, "v2"},
        {"bg", "9000002", 0.95f, AiAnnotationSource::Classification, "v3"},
    };
    FuseSecondaryClassifierScores(neg, s2_neg, cfg);
    REQUIRE(neg.confidence.confidence == Catch::Approx(0.18f).margin(1e-4f));
    REQUIRE(neg.bFilter);

    AiDetectRstEl unmatched;
    unmatched.confidence = {"label_a", "9000002", 0.20f, AiAnnotationSource::Detection, "m3"};
    FuseSecondaryClassifierScores(unmatched, {s2_neg.back()}, cfg);
    REQUIRE_FALSE(unmatched.bFilter);
    cfg.blend_min_score = 0.30f;
    FuseSecondaryClassifierScores(unmatched, s2_neg, cfg);
    REQUIRE_FALSE(unmatched.bFilter);

    AiDetectRstEl pos;
    pos.confidence = {"label_b", "9000002", 0.80f, AiAnnotationSource::Detection, "m2"};
    REQUIRE(ShouldRunSecondaryClassifier(pos, cfg));
    std::vector<AiConfidence> s2_pos{
        {"label_a", "9000002", 0.02f, AiAnnotationSource::Classification, "v1"},
        {"label_b", "9000002", 0.90f, AiAnnotationSource::Classification, "v2"},
        {"bg", "9000002", 0.08f, AiAnnotationSource::Classification, "v3"},
    };
    FuseSecondaryClassifierScores(pos, s2_pos, cfg);
    const float expected = std::pow(0.80f, 0.70f) * std::pow(0.90f, 0.30f);
    REQUIRE(pos.confidence.confidence == Catch::Approx(expected).margin(1e-4f));
    REQUIRE_FALSE(pos.bFilter);
}

TEST_CASE("LoadSecondaryClassifierConfig parses optional block and rejects traversal",
          "[secondary_classifier]") {
    ModelDirectory directory;
    const auto& tmp_dir = directory.path;

    const fs::path det_cfg = tmp_dir / "config.json";
    {
        std::ofstream out(det_cfg);
        out << R"({"model_type":"yolo26_det"})";
    }
    std::string err;
    REQUIRE_FALSE(LoadSecondaryClassifierConfig(det_cfg.string(), err).has_value());
    REQUIRE(err.empty());

    {
        std::ofstream out(tmp_dir / "secondary_config.cfg");
        out << R"({"model_type":"classify"})";
    }
    {
        std::ofstream out(tmp_dir / "secondary.cenn");
        out << "CENN";
    }
    {
        std::ofstream out(det_cfg);
        out << R"({
            "model_type": "yolo26_det",
            "secondary_classifier": {
                "enabled": true,
                "target": "primary",
                "blend_mode": "geometric",
                "config_file": "secondary_config.cfg",
                "model_file": "secondary.cenn",
                "crop_scale": 2.0,
                "min_score": 0.15,
                "min_output_score": 0.25,
                "target_labels": ["label_a", "label_b"],
                "blend_weights": {"label_a": 0.50, "label_b": 0.30}
            }
        })";
    }

    auto loaded = LoadSecondaryClassifierConfig(det_cfg.string(), err);
    REQUIRE(loaded.has_value());
    REQUIRE(err.empty());
    REQUIRE(loaded->target == "primary");
    REQUIRE(loaded->blend_mode == "geometric");
    REQUIRE(loaded->crop_scale == Catch::Approx(2.0f));
    REQUIRE(loaded->blend_weights.at("label_a") == Catch::Approx(0.50f));
    REQUIRE(loaded->blend_weights.at("label_b") == Catch::Approx(0.30f));

    std::ofstream(det_cfg) << R"({"secondary_classifier":{"blend_mode":"logit"}})";
    loaded = LoadSecondaryClassifierConfig(det_cfg.string(), err);
    REQUIRE(loaded.has_value());
    REQUIRE(err.empty());
    REQUIRE(loaded->blend_mode == "logit");

    // Reject path traversal
    {
        std::ofstream out(det_cfg);
        out << R"({"secondary_classifier":{"config_file":"../evil.cfg","model_file":"secondary.cenn"}})";
    }
    REQUIRE_FALSE(LoadSecondaryClassifierConfig(det_cfg.string(), err).has_value());
    REQUIRE_FALSE(err.empty());

    for (const auto* invalid : {R"({"secondary_classifier":{"config_file":42}})",
                                R"({"secondary_classifier":{"model_file":null}})"}) {
        std::ofstream(det_cfg) << invalid;
        REQUIRE_FALSE(LoadSecondaryClassifierConfig(det_cfg.string(), err).has_value());
        REQUIRE_FALSE(err.empty());
    }
}

TEST_CASE("YoloE2EDecodeNode applies optional IoU NMS for multi-column decode", "[secondary_classifier]") {
    using namespace cosmo::nn;
    YoloE2EDecodeNode node;
    YoloPost op("yolo26_person_attributes_postprocess");
    op.nms_detection_conf       = 0.25f;
    op.top_k                    = 10;
    op.raw_output               = false;
    op.nms_threshold            = 0.50f;
    op.person_attribute_columns = 8;
    node.LoadParam(&op);
    node.SetMaxBatch(1);

    BlobDesc in_desc;
    in_desc.device_type = DEVICE_CPU;
    in_desc.data_type   = DATA_TYPE_FLOAT;
    in_desc.dims        = {1, 3, 8};
    // Two overlapping boxes with different attributes, followed by an independent box.
    std::vector<float> in_data{10.f,  10.f,  50.f,  50.f,  0.90f, 0.f, 0.80f, 0.20f,
                               12.f,  12.f,  52.f,  52.f,  0.75f, 0.f, 0.10f, 0.90f,
                               100.f, 100.f, 140.f, 140.f, 0.60f, 0.f, 0.30f, 0.70f};
    BlobHandle in_handle;
    in_handle.base = in_data.data();
    auto in_blob   = std::make_shared<Blob>(in_desc, in_handle);

    BlobDesc out_desc;
    out_desc.device_type = DEVICE_CPU;
    out_desc.data_type   = DATA_TYPE_FLOAT;
    out_desc.dims        = {1, 10, 8};
    std::vector<float> out_data(80, 0.f);
    BlobHandle out_handle;
    out_handle.base = out_data.data();
    auto out_blob   = std::make_shared<Blob>(out_desc, out_handle);

    std::vector<std::shared_ptr<Blob>> bottoms{in_blob};
    std::vector<std::shared_ptr<Blob>> tops{out_blob};
    REQUIRE(bool(node.Forward(bottoms, tops)));

    // Only 2 boxes kept: row 0 (cx=30, cy=30, score=0.90) and row 2 (cx=120, cy=120, score=0.60)
    REQUIRE(out_data[0 * 8 + 0] == Catch::Approx(30.f));
    REQUIRE(out_data[0 * 8 + 4] == Catch::Approx(0.90f));
    REQUIRE(out_data[0 * 8 + 6] == Catch::Approx(0.80f));
    REQUIRE(out_data[1 * 8 + 0] == Catch::Approx(120.f));
    REQUIRE(out_data[1 * 8 + 4] == Catch::Approx(0.60f));
    REQUIRE(out_data[2 * 8 + 4] == Catch::Approx(0.0f));

    YoloPost defaults("yolo26_person_attributes_postprocess");
    defaults.top_k                    = 10;
    defaults.person_attribute_columns = 8;
    node.LoadParam(&defaults);
    std::swap_ranges(in_data.begin(), in_data.begin() + 8, in_data.begin() + 8);
    REQUIRE(bool(node.Forward(bottoms, tops)));
    REQUIRE(out_data[4] == Catch::Approx(0.75f));
    REQUIRE(out_data[8 + 4] == Catch::Approx(0.90f));
    REQUIRE(out_data[16 + 4] == Catch::Approx(0.60f));
    REQUIRE(YoloPost().nms_threshold == Catch::Approx(0.35f));
}

TEST_CASE("SecondaryClassifier blends scores in logit space", "[secondary_classifier]") {
    SecondaryClassifierConfig cfg;
    cfg.enabled         = true;
    cfg.target          = "secondary";
    cfg.blend_mode      = "logit";
    cfg.blend_min_score = 0.02f;
    cfg.blend_weights   = {{"attr_0", 0.75f}};

    auto target = MakeSecondaryTarget(0.85f, {{"attr_0", 0.20f}});
    std::vector<AiConfidence> stage2{{"attr_0", "9000001", 0.80f, AiAnnotationSource::Classification, "v0"}};
    FuseSecondaryClassifierScores(target, stage2, cfg);

    // The weighted logit is 0.25 * (-ln(4)) + 0.75 * ln(4) = ln(2), so the probability is 2/3.
    const float expected = 2.0f / 3.0f;
    REQUIRE(FindScore(target.classifyRst, "attr_0") == Catch::Approx(expected).margin(1e-5f));
    REQUIRE(FindAttrScore(target.attrRst, "attr_0") == Catch::Approx(expected).margin(1e-5f));

    cfg.blend_min_score = 0.0f;
    for (const float probability : {0.0f, 1.0f}) {
        auto endpoint             = MakeSecondaryTarget(0.85f, {{"attr_0", probability}});
        stage2.front().confidence = probability;
        FuseSecondaryClassifierScores(endpoint, stage2, cfg);
        const float clamped = probability == 0.0f ? 1e-4f : 1.0f - 1e-4f;
        REQUIRE(FindScore(endpoint.classifyRst, "attr_0") == Catch::Approx(clamped).margin(1e-6f));
    }
}

TEST_CASE("SecondaryClassifier parses and validates attribute score-range gates", "[secondary_classifier]") {
    ModelDirectory dir;
    std::ofstream(dir.path / "secondary_config.cfg") << "{}";
    std::ofstream(dir.path / "secondary.cenn") << "stub";

    auto load_from = [&](const std::string& json_body, std::string& err) {
        const fs::path cfg_path = dir.path / "config.json";
        std::ofstream(cfg_path) << json_body;
        return LoadSecondaryClassifierConfig(cfg_path.string(), err);
    };

    std::string err;
    const auto valid = load_from(R"({
        "secondary_classifier": {
            "enabled": true,
            "target": "secondary",
            "min_score": 0.2,
            "min_attr_score": 0.3,
            "max_attr_score": 0.7,
            "attr_score_gates": {
                "attr_0": [0.3, 0.7],
                "attr_1": [0.4, 0.6]
            }
        }
    })",
                                 err);
    REQUIRE(valid.has_value());
    REQUIRE(err.empty());
    REQUIRE(valid->min_attr_score == Catch::Approx(0.3f));
    REQUIRE(valid->max_attr_score == Catch::Approx(0.7f));
    REQUIRE(valid->attr_score_gates.size() == 2);
    REQUIRE(valid->attr_score_gates.at("attr_1")[0] == Catch::Approx(0.4f));
    REQUIRE(valid->attr_score_gates.at("attr_1")[1] == Catch::Approx(0.6f));

    REQUIRE_FALSE(load_from(R"({
        "secondary_classifier": {
            "enabled": true,
            "min_attr_score": 0.8,
            "max_attr_score": 0.3
        }
    })",
                            err)
                      .has_value());
    REQUIRE_FALSE(err.empty());

    REQUIRE_FALSE(load_from(R"({
        "secondary_classifier": {
            "enabled": true,
            "attr_score_gates": {
                "attr_0": [0.7, 0.3]
            }
        }
    })",
                            err)
                      .has_value());
    REQUIRE_FALSE(err.empty());

    REQUIRE_FALSE(load_from(R"({
        "secondary_classifier": {
            "enabled": true,
            "attr_score_gates": {
                "attr_0": [0.2]
            }
        }
    })",
                            err)
                      .has_value());
    REQUIRE_FALSE(err.empty());
}

TEST_CASE("SecondaryClassifier gates secondary attributes by global and per-label score ranges",
          "[secondary_classifier]") {
    SecondaryClassifierConfig cfg;
    cfg.enabled          = true;
    cfg.target           = "secondary";
    cfg.min_score        = 0.25f;
    cfg.min_attr_score   = 0.30f;
    cfg.max_attr_score   = 0.70f;
    cfg.target_labels    = {"attr_0", "attr_1"};
    cfg.attr_score_gates = {{"attr_1", {0.40f, 0.60f}}};

    // Below lower bound or above upper bound -> skipped.
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.80f, {{"attr_0", 0.29f}}), cfg));
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.80f, {{"attr_0", 0.71f}}), cfg));

    // Inside global [0.30, 0.70] -> triggered (including boundaries).
    REQUIRE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.80f, {{"attr_0", 0.30f}}), cfg));
    REQUIRE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.80f, {{"attr_0", 0.50f}}), cfg));
    REQUIRE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.80f, {{"attr_0", 0.70f}}), cfg));

    // Per-label override [0.40, 0.60] for attr_1 narrows the band.
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.80f, {{"attr_1", 0.35f}}), cfg));
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.80f, {{"attr_1", 0.65f}}), cfg));
    REQUIRE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.80f, {{"attr_1", 0.45f}}), cfg));

    // Unlisted label is still excluded by target_labels even if score is in range.
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.80f, {{"attr_other", 0.50f}}), cfg));

    // Primary detection score gate still applies.
    REQUIRE_FALSE(ShouldRunSecondaryClassifier(MakeSecondaryTarget(0.20f, {{"attr_0", 0.50f}}), cfg));
}
