#include <algorithm>
#include <chrono>
#include <cmath>
#include <memory>
#include <set>
#include <utility>

#include "infer/AiDetectorUnify.h"
#include "infer/AxeraCascadeModel.h"
#include "nn/core/inference_pipeline_metrics.h"
#include "nn/device/axera/E24NativeRunner.h"
#include "nn/device/axera/axera_route_identity.h"
#include "nn/node/yolo_e2e_decode_node.h"
#include "nn/utils/net_utils.h"
#include "nn/utils/op.h"
#include "util/Log.h"

namespace cosmo {
namespace {
    using Clock    = std::chrono::steady_clock;
    using Input    = nn::axera::E24NativeInput;
    using Pool     = nn::axera::E24NativeInputPool;
    using Prepared = nn::axera::E24NativePrepareResult;
    using Error    = util::ErrorEnum;

    std::uint64_t Nanoseconds(Clock::time_point start) {
        return std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - start).count();
    }

    bool ReadLabels(const nlohmann::json& config, std::vector<std::string>& labels) {
        const auto& items = config.at("labels");
        if (!items.is_array() || items.empty())
            return false;
        for (const auto& item : items) {
            auto name = item.at("name").get<std::string>();
            if (name.empty() || item.at("id") != std::to_string(labels.size()) ||
                std::find(labels.begin(), labels.end(), name) != labels.end())
                return false;
            labels.push_back(std::move(name));
        }
        return true;
    }

    struct Stage {
        nn::axera::E24NativeRunner runner;
        std::unique_ptr<Pool> pool;
        std::vector<int> shape;
        int width{}, height{};

        bool Open(const nlohmann::json& model, const AxeraCascadeModel::Bytes& bytes, bool primary) {
            const auto& params = model.at("params");
            const auto size    = params.at("input_size").get<std::vector<int>>();
            if (size.size() != 2 || model.at("max_batch") != 1 || params.value("is_bgr", false))
                return false;
            height = size[0];
            width  = size[1];
            if (width < 16 || height < 16 || width > 4096 || height > 4096 || width % 16 || height % 2 ||
                model.at("inputs").at(0).at("shape") != nlohmann::json::array({1, 3, height, width}))
                return false;
            // Native VDEC frames are 16:9. Only the active picture goes through
            // VPP. The fixed letterbox bands are initialized once per pool slot.
            const int active = primary ? width * 9 / 16 : height;
            if (active > height || (height - active) % 4)
                return false;
            shape = model.at("outputs").at(0).at("shape").get<std::vector<int>>();
            if (!runner.LoadTensor(bytes, width, height, shape))
                return false;
            pool = std::make_unique<Pool>(1, width, height, active);
            return true;
        }
    };
}  // namespace

struct AxeraCascade {
    Stage primary, secondary;
    SecondaryClassifierConfig review;
    std::vector<std::string> labels, attributes, review_labels;
    bool stretch = false;
    float threshold{};
    float coordinate_scale{1.f};
    int top_k{};
    nn::YoloE2EDecodeNode decoder;
    std::vector<float> decoded;
    std::uint64_t frames{}, crops{}, ivps_ns{}, npu_ns{}, parse_ns{}, review_ns{};

    bool Open(const AxeraCascadeModel& model) {
        const auto& detector   = model.detector;
        const auto& classifier = model.classifier;
        const auto& first      = detector.at("models").at(0);
        const auto& second     = classifier.at("models").at(0);
        const auto& params     = first.at("params");
        const auto& crop       = second.at("params");
        const bool joint       = detector.at("model_type") == "yolo26_person_attributes";
        if ((!joint && detector.at("model_type") != "yolo26_det") ||
            classifier.at("model_type") != "classify" || !params.value("topk_on_host", false) ||
            params.value("raw_output", false) || !ReadLabels(detector, labels) ||
            !ReadLabels(classifier, review_labels))
            return false;
        review           = model.review;
        coordinate_scale = model.coordinate_scale;
        if (joint)
            attributes = detector.at("attributes").get<std::vector<std::string>>();
        if ((joint &&
             (labels != std::vector<std::string>{"person"} || attributes.empty() ||
              std::set<std::string>(attributes.begin(), attributes.end()).size() != attributes.size() ||
              review.target != "secondary")) ||
            (!joint && (labels.size() != 2 || review.target != "primary")))
            return false;
        const auto& targets = joint ? attributes : labels;
        for (const auto& entry : review.blend_weights) {
            if (std::find(targets.begin(), targets.end(), entry.first) == targets.end() ||
                std::find(review_labels.begin(), review_labels.end(), entry.first) == review_labels.end())
                return false;
        }
        threshold = params.at("confidence_threshold").get<float>();
        top_k     = params.at("top_k").get<int>();
        // IVPS supports either a stretched ROI or a centered letterbox. Do
        // not silently substitute it for a requested software resampler.
        const auto resize_mode = crop.value("resize_mode", std::string{});
        if (crop.contains("crop_interpolation") ||
            (!resize_mode.empty() && resize_mode != "stretch" && resize_mode != "letterbox"))
            return false;
        stretch = resize_mode == "stretch";
        if (!std::isfinite(threshold) || threshold <= 0.f || threshold > 1.f || top_k <= 0 || top_k > 4096 ||
            (!stretch && crop.value("gravity", 0) != 1) || !primary.Open(first, model.primary, true) ||
            !secondary.Open(second, model.secondary, false))
            return false;
        const int cols = 6 + static_cast<int>(attributes.size());
        if (primary.shape.size() != 3 || primary.shape[1] < top_k || primary.shape[2] != cols ||
            secondary.shape != std::vector<int>{1, static_cast<int>(review_labels.size())})
            return false;
        nn::YoloPost post(joint ? "yolo26_person_attributes_postprocess" : "yolo26_postprocess");
        post.top_k                    = top_k;
        post.topk_on_host             = true;
        post.nms_detection_conf       = threshold;
        post.nms_threshold            = params.at("nms_threshold").get<float>();
        post.person_attribute_columns = cols;
        decoder.LoadParam(&post);
        decoder.SetMaxBatch(1);
        decoded.resize(static_cast<std::size_t>(top_k) * cols);
        return decoder.SetDenseProbabilityStep(model.probability_step) && bool(decoder.InferTopShapes());
    }

    bool Decode(float* rows, nn::Size image, std::vector<std::vector<nn::ObjectInfoV1>>& out) {
        const auto blob = [](const std::vector<int>& shape, float* data) {
            nn::BlobDesc desc;
            desc.device_type = nn::DEVICE_CPU;
            desc.data_type   = nn::DATA_TYPE_FLOAT;
            desc.dims        = shape;
            nn::BlobHandle handle;
            handle.base = data;
            return std::make_shared<nn::Blob>(desc, handle);
        };
        std::vector<std::shared_ptr<nn::Blob>> raw{blob(primary.shape, rows)};
        std::vector<std::shared_ptr<nn::Blob>> top{blob({1, top_k, primary.shape[2]}, decoded.data())};
        if (!decoder.Forward(raw, top))
            return false;
        // A dense quantized head can store coordinates and probabilities
        // in the same numeric range. NMS is invariant to a uniform scale.
        // Restore only the selected boxes, without touching borrowed AX memory.
        if (coordinate_scale != 1.f) {
            const size_t stride = primary.shape[2];
            for (size_t i = 0; i < decoded.size() && decoded[i + 4] > 0.f; i += stride)
                for (size_t k = 0; k < 4; ++k)
                    decoded[i + k] *= coordinate_scale;
        }
        const nn::Size input{primary.width, primary.height};
        if (!attributes.empty())
            return bool(nn::NetUtils::ParsePersonAttributesOutput(top, {image}, input, threshold, "person",
                                                                  out, attributes));
        return bool(nn::NetUtils::ParseDetectionOutput(top, {image}, input, {0, 1}, {threshold, threshold},
                                                       labels, out));
    }

    bool Refine(const media::NativeVideoBufferPtr& source, std::vector<AiDetectRstEl>& detections) {
        std::vector<AiConfidence> scores;
        for (auto& el : detections) {
            if (!ShouldRunSecondaryClassifier(el, review))
                continue;
            const auto box = SecondaryClassifierCrop(el, source->width, source->height, review);
            const Pool::Crop crop{box.x, box.y, box.width, box.height, stretch};
            std::shared_ptr<Input> input;
            if (secondary.pool->Prepare(source, input, nullptr, &crop) != Prepared::Ready)
                return false;
            float* probs = nullptr;
            if (!secondary.runner.ForwardTensor(input, probs))
                return false;
            scores.clear();
            for (std::size_t i = 0; i < review_labels.size(); ++i) {
                if (!std::isfinite(probs[i]) || probs[i] < -0.001f || probs[i] > 1.001f)
                    return false;
                scores.push_back({review_labels[i],
                                  el.confidence.atomic_code,
                                  std::clamp(probs[i], 0.f, 1.f),
                                  AiAnnotationSource::Classification,
                                  {}});
            }
            FuseSecondaryClassifierScores(el, scores, review);
            ++crops;
        }
        if (review.target == "primary" && review.min_output_score > 0.f)
            detections.erase(std::remove_if(detections.begin(), detections.end(),
                                            [](const auto& el) { return el.bFilter; }),
                             detections.end());
        return true;
    }
};

std::shared_ptr<const NativeFaceRegistration> AiDetectorUnify::PrepareNativeCascade(
    const AxeraCascadeModel& model, std::shared_ptr<AlgDataQueue<AlgDataPtr>> queue,
    std::shared_ptr<AlgDataQueueDistributor> output, std::uint64_t generation, const std::string& scene) {
    if (detector_ || native_registration_ || !queue || !output || !generation ||
        nn::axera::route_identity::CascadeForScene(scene) != atomic_code_)
        return {};
    auto identity     = std::make_shared<int>(0);
    auto registration = std::shared_ptr<const NativeFaceRegistration>(
        new NativeFaceRegistration(NativeFaceRegistration::E24{}, identity, queue, output, scene));
    if (!registration->queue_lifecycle_.running || !registration->queue_lifecycle_.generation)
        return {};
    auto candidate = std::make_shared<AxeraCascade>();
    if (!candidate->Open(model)) {
        LOG_WARN("AX cascade model contract mismatch for scene {}", scene);
        return {};
    }
    LOG_INFO("AX cascade ready model:{} input:{}x{} top_k:{} threshold:{} coordinate_scale:{} review:{}x{}",
             atomic_code_, candidate->primary.width, candidate->primary.height, candidate->top_k,
             candidate->threshold, candidate->coordinate_scale, candidate->secondary.width,
             candidate->secondary.height);
    labels_                  = candidate->labels;
    joint_person_attributes_ = !candidate->attributes.empty();
    cascade_                 = std::move(candidate);
    max_batch_size_          = 1;
    native_identity_         = std::move(identity);
    native_registration_     = registration;
    return registration;
}

util::ErrorEnum AiDetectorUnify::DetectNativeCascade(const media::NativeVideoBufferPtr& source,
                                                     const std::string& channel,
                                                     std::vector<AiDetectRstEl>& results) {
    auto& run  = *cascade_;
    auto start = Clock::now();
    std::shared_ptr<Input> input;
    if (run.primary.pool->Prepare(source, input) != Prepared::Ready)
        return Error::AI_FORWARD_FAILED;
    run.ivps_ns += Nanoseconds(start);
    start              = Clock::now();
    float* rows        = nullptr;
    const bool ok      = run.primary.runner.ForwardTensor(input, rows);
    const auto elapsed = Nanoseconds(start);
    nn::GetInferencePipelineMetrics().RecordGraphForward(elapsed, 1, ok);
    if (!ok)
        return Error::AI_FORWARD_FAILED;
    run.npu_ns += elapsed;
    start = Clock::now();
    std::vector<std::vector<nn::ObjectInfoV1>> outputs;
    const bool parsed = run.Decode(rows, {source->width, source->height}, outputs) && outputs.size() == 1;
    nn::GetInferencePipelineMetrics().RecordResultParse(Nanoseconds(start), 1, parsed);
    if (!parsed || ConvertResults(outputs.front(), source->width, source->height, results) != Error::Success)
        return Error::AI_PARSE_OUTPUT_FAILED;
    run.parse_ns += Nanoseconds(start);
    start = Clock::now();
    if (!run.Refine(source, results)) {
        LOG_WARN("AX cascade review failed for model {}", atomic_code_);
        return Error::AI_FORWARD_FAILED;
    }
    run.review_ns += Nanoseconds(start);
    ++run.frames;
    if (run.frames == 1 || run.frames % 128 == 0)
        LOG_INFO(
            "AX cascade model:{} channel:{} frames:{} crops:{} IVPS us:{} NPU us:{} parse us:{} review us:{}",
            atomic_code_, channel, run.frames, run.crops, run.ivps_ns / run.frames / 1000,
            run.npu_ns / run.frames / 1000, run.parse_ns / run.frames / 1000,
            run.review_ns / run.frames / 1000);
    return Error::Success;
}
}  // namespace cosmo
