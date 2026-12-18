#include "catch_amalgamated.hpp"
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "infer/SecondaryClassifier.h"
#include "nn/core/blob.h"
#include "nn/node/yolo_e2e_decode_node.h"
#include "nn/utils/op.h"

namespace fs = std::filesystem;
using namespace cosmo;

namespace {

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

}  // namespace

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
}

TEST_CASE("LoadSecondaryClassifierConfig parses optional block and rejects traversal",
          "[secondary_classifier]") {
    const fs::path tmp_dir = fs::temp_directory_path() / "cosmo_test_secondary_classifier";
    fs::remove_all(tmp_dir);
    fs::create_directories(tmp_dir);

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

    // Reject path traversal
    {
        std::ofstream out(det_cfg);
        out << R"({"secondary_classifier":{"config_file":"../evil.cfg","model_file":"secondary.cenn"}})";
    }
    REQUIRE_FALSE(LoadSecondaryClassifierConfig(det_cfg.string(), err).has_value());
    REQUIRE_FALSE(err.empty());

    fs::remove_all(tmp_dir);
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
    std::vector<float> in_data{
        // Row 0: high-score box [10, 10, 50, 50], score=0.90, cls=0, attrs=[0.8, 0.2]
        10.f, 10.f, 50.f, 50.f, 0.90f, 0.f, 0.80f, 0.20f,
        // Row 1: heavily overlapping duplicate [12, 12, 52, 52], score=0.75 (IoU > 0.5 -> suppressed)
        12.f, 12.f, 52.f, 52.f, 0.75f, 0.f, 0.10f, 0.90f,
        // Row 2: distinct box [100, 100, 140, 140], score=0.60 -> kept
        100.f, 100.f, 140.f, 140.f, 0.60f, 0.f, 0.30f, 0.70f,
    };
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
}
