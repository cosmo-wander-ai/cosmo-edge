#pragma once

#include <memory>
#include <mutex>
#include <string>

#include "nn/core/status.h"
#include "nn/utils/net_utils.h"
#include "nn/utils/profiler.h"
#include "nn/utils/rect.h"
#include "util/InferenceInputSize.h"

namespace cosmo::nn {

class ModelPipeline;
struct PipelineConfig;

class PUBLIC DefaultComponent {
public:
    struct Options {
        IProfiler* profiler = nullptr;
        std::string tokenizer_path;
        std::string word_table_path;
        int device_id = 0;
        std::optional<InferenceInputSize> input_size;
        bool force_classification_crop = false;
    };

    DefaultComponent(const Options& options, std::string json_path, std::string model_path,
                     DeviceType device_type) noexcept(false);
    DefaultComponent(const Options& options, PipelineConfig config, std::string model_path,
                     DeviceType device_type);

    ~DefaultComponent();

    DefaultComponent(DefaultComponent const& other)             = delete;
    DefaultComponent& operator=(DefaultComponent const& other)  = delete;
    DefaultComponent(DefaultComponent const&& other)            = delete;
    DefaultComponent& operator=(DefaultComponent const&& other) = delete;

    Status Forward(std::initializer_list<std::vector<std::shared_ptr<Blob>>> inputs);

    template <typename T>
    Status ParseOutput(std::vector<std::vector<T>>& outputs);

    Status ParseDinoOutput(std::vector<std::vector<ObjectInfoV1>>& outputs, float text_threshold,
                           float box_threshold);

    Status PrepareText(const std::string& input, std::string& output);
    int GetMaxBatchSize() const;
    std::string GetModelType() const;
    bool NeedsImageAuxiliary() const;

    Status SetThreshold(int id, float threshold);
    Status SetThreshold(const std::string& label, float threshold);
    Status GetThreshold(int id, float* threshold);
    Status GetThreshold(const std::string& label, float* threshold);

    Status GetCategoryInfo(int class_id, CategoryInfo& info);
    Status GetCategoryInfo(const std::string& label, CategoryInfo& info);

    std::vector<float> GetScoreLevels() const;
    std::vector<std::string> GetSelectedClassnames() const;

private:
    static std::mutex mutex;
    std::unique_ptr<ModelPipeline> pipeline_;
};

}  // namespace cosmo::nn
