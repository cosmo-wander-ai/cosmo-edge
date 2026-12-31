// AiDetectorUnify — Unified detection engine wrapper.

#include "infer/AiDetectorUnify.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <exception>
#include <filesystem>
#include <iterator>
#include <nlohmann/json.hpp>
#include <utility>

#include "infer/DetectorBatchResults.h"
#include "nn/core/inference_pipeline_metrics.h"
#include "nn/pipeline/pipeline_utils.h"
#include "util/Log.h"
#include "util/NnBackendConstants.h"
#include "util/PathUtil.h"
#include "util/UuidUtil.h"

namespace cosmo {
namespace {
    using MetricsClock = std::chrono::steady_clock;

    uint64_t ElapsedNanoseconds(MetricsClock::time_point started_at) {
        return static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(MetricsClock::now() - started_at).count());
    }
}  // namespace

AiDetectorUnify::AiDetectorUnify(const std::string& atomic_code, const std::string& json_path,
                                 const std::string& model_path)
    : atomic_code_(atomic_code), cfg_path_(json_path), model_path_(model_path) {}

AiDetectorUnify::~AiDetectorUnify() {
    LOG_INFO("{}", "AiDetectorUnify Delete");
}

util::ErrorEnum AiDetectorUnify::Init() {
    return Init(std::nullopt);
}

util::ErrorEnum AiDetectorUnify::InitForVideo(std::optional<InferenceInputSize> input_size) {
    auto result = Init(input_size);
#ifdef COSMO_NN_USE_RKNN_BACKEND
    if (result == util::ErrorEnum::Success)
        video_slot_ = platform::RknnDetectorSlot::Acquire(platform::GetRockchipPerformance());
#endif
    return result;
}

util::ErrorEnum AiDetectorUnify::Init(std::optional<InferenceInputSize> input_size) {
    if (detector_) {
        LOG_WARN("{}", "Init SDK Detector Failed. Already Init");
        return util::ErrorEnum::Created;
    }

    try {
        // Both stages use the same snapshot, even if another task selects a different size.
        std::string content;
        auto status = nn::ModelInfoUtils::LoadJson(cfg_path_, content);
        if (!status)
            throw std::invalid_argument(status.description());
        auto doc = nlohmann::json::parse(content);
        std::string filename, error;
        if (!SelectInferenceInputVariant(doc, input_size, filename, error))
            throw std::invalid_argument(error);
        auto model_path = model_path_;
        if (!filename.empty()) {
            const auto dir  = std::filesystem::absolute(cfg_path_).parent_path();
            const auto file = dir / filename;
            if (file.extension() != util::kModelFileExt || std::filesystem::is_symlink(file) ||
                !path::ResolveExistingPathWithinRoot(dir.string(), file.string(),
                                                     path::PathEntryType::kRegularFile, model_path))
                throw std::invalid_argument("Missing or invalid detector weight: " + filename);
        }
        nn::PipelineConfig config;
        status = nn::pipeline_utils::ParsePipelineDocument(doc, config);
        if (!status)
            throw std::invalid_argument(status.description());
        auto secondary_cfg = ParseSecondaryClassifierConfig(doc, cfg_path_, error);
        if (!error.empty())
            throw std::invalid_argument(error);
        cosmo::nn::DefaultComponent::Options options;
        options.input_size = input_size;
        auto detector = std::make_unique<cosmo::nn::DefaultComponent>(options, std::move(config), model_path,
                                                                      GetDeviceType());
        std::unique_ptr<AiClassifierUnify> secondary;
        if (secondary_cfg) {
            secondary = std::make_unique<AiClassifierUnify>(atomic_code_, secondary_cfg->config_path,
                                                            secondary_cfg->model_path);
            if (secondary->Init(/*force_box_crop=*/true) != util::ErrorEnum::Success) {
                LOG_ERRO("Init Secondary Classifier Failed. CfgPath:{}", secondary_cfg->config_path);
                return util::ErrorEnum::Failed;
            }
            LOG_INFO(
                "Init Secondary Classifier Ok. target={} blend={} crop_scale={:.2f} CfgPath:{} ModelPath:{} "
                "min_score={:.2f} min_attr_score={:.2f}",
                secondary_cfg->target, secondary_cfg->blend_mode, secondary_cfg->crop_scale,
                secondary_cfg->config_path, secondary_cfg->model_path, secondary_cfg->min_score,
                secondary_cfg->min_attr_score);
        }

        // Publish both stages together so a failed initialization can be retried.
        model_path_              = std::move(model_path);
        max_batch_size_          = static_cast<size_t>(detector->GetMaxBatchSize());
        labels_                  = detector->GetSelectedClassnames();
        joint_person_attributes_ = detector->GetModelType() == "yolo26_person_attributes";
        secondary_cfg_           = std::move(secondary_cfg);
        secondary_classifier_    = std::move(secondary);
        detector_                = std::move(detector);
    } catch (const std::exception& e) {
        LOG_ERRO("Init SDK Detector Failed. CfgPath:{} ModelPath:{}, {}", cfg_path_, model_path_, e.what());
        return util::ErrorEnum::Failed;
    }
    LOG_INFO("Init SDK Detector Ok. CfgPath:{} ModelPath:{}", cfg_path_, model_path_);
    LOG_DEBUG("{} Detector Max Batch Size {}", model_path_, max_batch_size_);
    return util::ErrorEnum::Success;
}

util::ErrorEnum AiDetectorUnify::Detect(const std::vector<VideoFramePtr>& images,
                                        std::vector<AiConfidence> conf_thres,
                                        std::vector<std::vector<AiDetectRstEl>>& results) {
    return Detect(images, {}, std::move(conf_thres), results);
}

util::ErrorEnum AiDetectorUnify::Detect(const std::vector<VideoFramePtr>& images,
                                        const std::vector<media::NativeVideoBufferPtr>& native_buffers,
                                        std::vector<AiConfidence> conf_thres,
                                        std::vector<std::vector<AiDetectRstEl>>& results) {
    if (!detector_) {
        LOG_WARN("{}", "SDK Detector Not Init");
        return util::ErrorEnum::NotInit;
    }

#ifdef COSMO_NN_USE_RKNN_BACKEND
    const platform::ScopedRknnDetectorCore frame_core(video_slot_.get());
#endif

    std::for_each(conf_thres.begin(), conf_thres.end(),
                  [this](const auto& conf) { detector_->SetThreshold(conf.label, conf.confidence); });

    try {
        size_t image_num = images.size();
        std::vector<std::vector<AiDetectRstEl>> completeResults;
        std::vector<VideoFramePtr> inputs;
        std::vector<media::NativeVideoBufferPtr> native_inputs;
        for (size_t i = 0; i < image_num; i++) {
            inputs.push_back(images[i]);
            native_inputs.push_back(i < native_buffers.size() ? native_buffers[i] : nullptr);
            size_t input_size = inputs.size();
            if (input_size == max_batch_size_ || (i + 1) == image_num) {
                std::vector<std::vector<AiDetectRstEl>> outputs;
                auto ret = Forward(inputs, native_inputs, outputs);
                if (util::ErrorEnum::Success != ret) {
                    LOG_ERRO("Forward Failed. Ret:{}", ret);
                    return ret;
                }
                if (!infer_detail::AppendCompleteDetectorBatch(input_size, std::move(outputs),
                                                               completeResults)) {
                    LOG_ERRO("Detector output count does not match input batch:{}", input_size);
                    return util::ErrorEnum::AI_PARSE_OUTPUT_FAILED;
                }
                inputs.clear();
                native_inputs.clear();
            }
        }
        // Do not expose earlier partial batches if any later batch fails.
        results.insert(results.end(), std::make_move_iterator(completeResults.begin()),
                       std::make_move_iterator(completeResults.end()));
    } catch (const std::exception& e) {
        LOG_ERRO("Detect Exception. CfgPath:{} ModelPath:{} images:{} confThres:{} maxBatch:{}, {}",
                 cfg_path_, model_path_, images.size(), conf_thres.size(), max_batch_size_, e.what());
        return util::ErrorEnum::AI_FORWARD_FAILED;
    } catch (...) {
        LOG_ERRO("Detect non-std exception. CfgPath:{} ModelPath:{} images:{} confThres:{} maxBatch:{}",
                 cfg_path_, model_path_, images.size(), conf_thres.size(), max_batch_size_);
        return util::ErrorEnum::AI_FORWARD_FAILED;
    }
    return util::ErrorEnum::Success;
}

util::ErrorEnum AiDetectorUnify::Forward(const std::vector<VideoFramePtr>& images,
                                         const std::vector<media::NativeVideoBufferPtr>& native_buffers,
                                         std::vector<std::vector<AiDetectRstEl>>& results) {
    std::vector<std::shared_ptr<cosmo::nn::Blob>> image_blobs{};
    const auto blob_convert_started = MetricsClock::now();
    auto ret                        = ConvertImagesToBlobs(images, native_buffers, image_blobs);
    cosmo::nn::GetInferencePipelineMetrics().RecordBlobConvert(ElapsedNanoseconds(blob_convert_started),
                                                               static_cast<uint64_t>(image_blobs.size()));
    if (util::ErrorEnum::Success != ret) {
        LOG_ERRO("ConvertImagesToBlobs Failed. Ret:{}", ret);
        return ret;
    }
    if (image_blobs.size() != images.size()) {
        LOG_ERRO("Detector input conversion count:{} does not match input batch:{}", image_blobs.size(),
                 images.size());
        return util::ErrorEnum::InvalidImage;
    }
    const auto graph_forward_started = MetricsClock::now();
    try {
        auto status = detector_->Forward({image_blobs});
        if (!bool(status)) {
            cosmo::nn::GetInferencePipelineMetrics().RecordGraphForward(
                ElapsedNanoseconds(graph_forward_started), static_cast<uint64_t>(image_blobs.size()), false);
            LOG_ERRO("Forward Failed.({})", status.description());
            return util::ErrorEnum::AI_FORWARD_FAILED;
        }
    } catch (const std::exception& e) {
        cosmo::nn::GetInferencePipelineMetrics().RecordGraphForward(
            ElapsedNanoseconds(graph_forward_started), static_cast<uint64_t>(image_blobs.size()), false);
        LOG_ERRO("Forward Exception. CfgPath:{} ModelPath:{} inputBatch:{}, {}", cfg_path_, model_path_,
                 image_blobs.size(), e.what());
        return util::ErrorEnum::AI_FORWARD_FAILED;
    } catch (...) {
        cosmo::nn::GetInferencePipelineMetrics().RecordGraphForward(
            ElapsedNanoseconds(graph_forward_started), static_cast<uint64_t>(image_blobs.size()), false);
        LOG_ERRO("Forward non-std exception. CfgPath:{} ModelPath:{} inputBatch:{}", cfg_path_, model_path_,
                 image_blobs.size());
        return util::ErrorEnum::AI_FORWARD_FAILED;
    }
    cosmo::nn::GetInferencePipelineMetrics().RecordGraphForward(
        ElapsedNanoseconds(graph_forward_started), static_cast<uint64_t>(image_blobs.size()), true);

    std::vector<std::vector<cosmo::nn::ObjectInfoV1>> outputs;
    const auto result_parse_started = MetricsClock::now();
    try {
        auto status = detector_->ParseOutput<cosmo::nn::ObjectInfoV1>(outputs);
        if (!bool(status)) {
            cosmo::nn::GetInferencePipelineMetrics().RecordResultParse(
                ElapsedNanoseconds(result_parse_started), static_cast<uint64_t>(image_blobs.size()), false);
            LOG_ERRO("ParseOutput Failed.({})", status.description());
            return util::ErrorEnum::AI_PARSE_OUTPUT_FAILED;
        }
    } catch (const std::exception& e) {
        cosmo::nn::GetInferencePipelineMetrics().RecordResultParse(
            ElapsedNanoseconds(result_parse_started), static_cast<uint64_t>(image_blobs.size()), false);
        LOG_ERRO("ParseOutput Exception. CfgPath:{} ModelPath:{}, {}", cfg_path_, model_path_, e.what());
        return util::ErrorEnum::AI_PARSE_OUTPUT_FAILED;
    } catch (...) {
        cosmo::nn::GetInferencePipelineMetrics().RecordResultParse(
            ElapsedNanoseconds(result_parse_started), static_cast<uint64_t>(image_blobs.size()), false);
        LOG_ERRO("ParseOutput non-std exception. CfgPath:{} ModelPath:{}", cfg_path_, model_path_);
        return util::ErrorEnum::AI_PARSE_OUTPUT_FAILED;
    }
    if (outputs.size() != image_blobs.size()) {
        cosmo::nn::GetInferencePipelineMetrics().RecordResultParse(
            ElapsedNanoseconds(result_parse_started), static_cast<uint64_t>(image_blobs.size()), false);
        LOG_ERRO("ParseOutput size:{} does not match inputBatch:{}. CfgPath:{} ModelPath:{}", outputs.size(),
                 image_blobs.size(), cfg_path_, model_path_);
        return util::ErrorEnum::AI_PARSE_OUTPUT_FAILED;
    }
    cosmo::nn::GetInferencePipelineMetrics().RecordResultParse(
        ElapsedNanoseconds(result_parse_started), static_cast<uint64_t>(image_blobs.size()), true);
    for (size_t i = 0; i < outputs.size(); i++) {
        auto detects = outputs.at(i);
        auto desc    = image_blobs.at(i)->GetBlobDesc();
        auto dims    = desc.dims;
        std::vector<AiDetectRstEl> result;
        for (auto obj : detects) {
            AiDetectRstEl el;
            if (obj.oriented_corners) {
                const double max_x = dims.at(2) - 1.0;
                const double max_y = dims.at(1) - 1.0;
                if (max_x < 0 || max_y < 0 || obj.x2 < 0 || obj.y2 < 0 ||
                    static_cast<double>(obj.x1) > max_x || static_cast<double>(obj.y1) > max_y ||
                    !std::isfinite(obj.x1) || !std::isfinite(obj.y1) || !std::isfinite(obj.x2) ||
                    !std::isfinite(obj.y2))
                    continue;
                // Bound floating-point coordinates before converting to integer pixels.
                el.box.x = static_cast<int>(std::floor(std::clamp<double>(obj.x1, 0, max_x)));
                el.box.y = static_cast<int>(std::floor(std::clamp<double>(obj.y1, 0, max_y)));
                el.box.width =
                    static_cast<int>(std::ceil(std::clamp<double>(obj.x2, 0, max_x))) - el.box.x + 1;
                el.box.height =
                    static_cast<int>(std::ceil(std::clamp<double>(obj.y2, 0, max_y))) - el.box.y + 1;
            } else {
                el.box.x      = static_cast<int>(obj.x1);
                el.box.y      = static_cast<int>(obj.y1);
                el.box.width  = static_cast<int>(obj.x2) - static_cast<int>(obj.x1) + 1;
                el.box.height = static_cast<int>(obj.y2) - static_cast<int>(obj.y1) + 1;
                el.box &= util::Box(0, 0, dims.at(2) - 1, dims.at(1) - 1);
            }
            el.oriented_corners = obj.oriented_corners;
            if (el.box.width <= 0 || el.box.height <= 0) {
                continue;
            }
            el.hwRatio = static_cast<float>(el.box.height) / static_cast<float>(el.box.width);
            if (obj.infos.empty()) {
                continue;
            }
            el.confidence.confidence  = obj.infos.at(0).confidence;
            el.confidence.label       = obj.infos.at(0).class_name;
            el.confidence.atomic_code = atomic_code_;
            el.confidence.source      = AiAnnotationSource::Detection;
            el.classId                = obj.infos.at(0).class_id + 1;
            el.targetId               = util::GenerateUUID();
            if (joint_person_attributes_) {
                if (obj.infos.size() < 2 || obj.infos.front().class_id != 0 ||
                    obj.infos.front().class_name != "person") {
                    LOG_ERRO("Unexpected person and attribute output from {}", model_path_);
                    return util::ErrorEnum::AI_PARSE_OUTPUT_FAILED;
                }
                el.hasJointPersonAttributes = true;
                for (auto it = std::next(obj.infos.begin()); it != obj.infos.end(); ++it) {
                    AiConfidence score{it->class_name, atomic_code_, it->confidence,
                                       AiAnnotationSource::Classification, util::GenerateUUID()};
                    el.attrRst.push_back({score.label, score.label, score.atomic_code, score.confidence,
                                          score.source, score.measurementId});
                    el.classifyRst.push_back(std::move(score));
                }
            }
            result.push_back(std::move(el));
        }
        if (secondary_classifier_ && secondary_cfg_ && !result.empty()) {
            std::vector<size_t> candidate_indices;
            std::vector<AiDetectRstEl> probe_els;
            for (size_t idx = 0; idx < result.size(); ++idx) {
                if (ShouldRunSecondaryClassifier(result[idx], *secondary_cfg_)) {
                    candidate_indices.push_back(idx);
                    AiDetectRstEl probe;
                    probe.box = ExpandSecondaryCropBox(result[idx].box, static_cast<int>(dims.at(2)),
                                                       static_cast<int>(dims.at(1)), *secondary_cfg_);
                    probe_els.push_back(std::move(probe));
                }
            }
            if (!probe_els.empty()) {
                const media::NativeVideoBufferPtr native_buf =
                    i < native_buffers.size() ? native_buffers[i] : nullptr;
                const auto sret = secondary_classifier_->Classify(images[i], probe_els, true, native_buf);
                if (sret == util::ErrorEnum::Success) {
                    for (size_t k = 0; k < candidate_indices.size(); ++k) {
                        FuseSecondaryClassifierScores(result[candidate_indices[k]], probe_els[k].classifyRst,
                                                      *secondary_cfg_);
                    }
                    if (secondary_cfg_->target == "primary" && secondary_cfg_->min_output_score > 0.0f) {
                        result.erase(std::remove_if(result.begin(), result.end(),
                                                    [](const AiDetectRstEl& el) { return el.bFilter; }),
                                     result.end());
                    }
                } else {
                    LOG_WARN("Secondary Classifier Failed. Ret:{} candidates:{}", sret, probe_els.size());
                }
            }
        }
        results.push_back(result);
    }
    return util::ErrorEnum::Success;
}

util::ErrorEnum AiDetectorUnify::GetMaxBatchSize(size_t& value) {
    if (!detector_) {
        LOG_WARN("{}", "SDK Detector Not Init");
        return util::ErrorEnum::NotInit;
    }
    value = static_cast<size_t>(detector_->GetMaxBatchSize());
    return util::ErrorEnum::Success;
}
}  // namespace cosmo
