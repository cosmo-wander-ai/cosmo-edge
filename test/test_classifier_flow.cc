#include "catch_amalgamated.hpp"
#include "flow/classify/AiClassifier.h"
#include "flow/classify/AiClassifierAttr.h"
#include "flow/common/FlowTaskUtil.h"
#include "util/dto/ActionCodes.h"

#ifdef COSMO_NN_USE_SOPHON_BACKEND
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "flow/classify/AiClassifierArea.h"
#include "flow/classify/AiClassifierGroup.h"
#include "media/OsdTextRenderer.h"
#include "media/VideoFrameProcSophon.h"
#include "mem/DeviceContext.h"
#include "mock/MockAppInfoService.h"
#include "mock/MockConfigReadService.h"
#include "mock/MockModelService.h"
#include "service/infra/impl/MemoryPoolServiceImpl.h"
#include "support/ScopedServiceOverride.h"
#endif

namespace cosmo {
namespace {
    template <typename Action>
    struct ClassifierProbe : Action {
        using Action::Action;
        using Action::CheckFrame;
        using Action::PrepareTargetBatch;
    };

    AlgDataPtr MakeFrame(AlgDataType type) {
        auto data               = std::make_shared<AlgData>();
        data->dataType          = type;
        data->chanDataDec.frame = std::make_shared<media::VideoFrame>(
            320, 240, media::PixelFormat::PIXEL_I420, 17, 42, [] { return VideoFramePtr{}; });
        return data;
    }
}  // namespace

TEST_CASE("Branch and judgment custom parameters require two keys and preserve empty values",
          "[flow-custom]") {
    MsgDynamicKeyValue param, parsed;
    param.key   = "custom.detectLabels";
    param.value = "a,,b,";
    CHECK_FALSE(ParseCustomKey("task", param, parsed));
    param.keys = {"custom"};
    CHECK_FALSE(ParseCustomKey("task", param, parsed));
    param.keys = {"aiParam", "detectLabels"};
    CHECK_FALSE(ParseCustomKey("task", param, parsed));
    param.keys = {"custom", "detectLabels"};
    REQUIRE(ParseCustomKey("task", param, parsed));
    CHECK(parsed.key == param.key);
    CHECK(parsed.value == param.value);
    CHECK(parsed.values == std::vector<std::string>{"a", "", "b", ""});
}

TEST_CASE("Classification falls back to configured areas only without an upstream target source",
          "[classifier-flow]") {
    ActionNode action;
    action.flowActionId    = "classifier";
    action.preFlowActionId = "previous";
    ClassifierProbe<AiClassifier> classifier("task", action);
    std::vector<MsgTaskArea> areas(1), shielded;
    areas[0].areaId = "region";
    areas[0].points = {{0.25, 0.25}, {0.75, 0.75}};
    REQUIRE(classifier.SetArea("", "task", areas, shielded));

    auto data = MakeFrame(AlgDataType::ChannelDataDec);
    REQUIRE(classifier.CheckFrame(*data) == util::ErrorEnum::Success);
    auto batch = classifier.PrepareTargetBatch({data});
    REQUIRE(batch.outputs.size() == 1);
    REQUIRE(batch.targets.size() == 1);
    REQUIRE(batch.targets.front().size() == 1);
    const auto& box = batch.targets.front().front().box;
    CHECK(box.x == 80);
    CHECK(box.y == 60);
    CHECK(box.width == 160);
    CHECK(box.height == 120);
    CHECK(batch.outputs.front()->dataType == AlgDataType::TaskDataClassify);
    CHECK(batch.outputs.front()->bHaveClassify);
    CHECK(batch.results.front()->bHaveArea);
    CHECK(batch.results.front()->frameIndex == 17);
    CHECK(batch.results.front()->timestamp == 42);
    CHECK(batch.native_buffers.size() == 1);

    auto flow                           = std::make_shared<ActionAlg>();
    flow->workFlow                      = {ActionNode{}, action};
    flow->workFlow.front().flowActionId = "previous";
    flow->workFlow.front().actionId     = AADetect_Code;
    classifier.SetActionAlg(flow);
    const auto empty = classifier.PrepareTargetBatch({data});
    REQUIRE(empty.outputs.size() == 1);
    CHECK(empty.images.empty());
    CHECK(empty.outputs.front()->GetTaskResult(AlgDataType::TaskDataClassify)->targets.empty());
}

TEST_CASE("Attribute batches retain skipped frames, filtered targets and the source slot",
          "[classifier-flow]") {
    ActionNode action;
    ClassifierProbe<AiClassifierAttr> classifier("task", action);
    auto skipped                = MakeFrame(AlgDataType::TaskDataTrack);
    auto data                   = MakeFrame(AlgDataType::TaskDataLandmark);
    auto detection              = std::make_shared<DataDetTrackClassify>();
    detection->frameIndex       = 21;
    data->chanDataDetect.detRet = detection;
    auto input                  = std::make_shared<DataDetTrackClassify>();
    input->bHaveArea            = true;
    input->bHaveShieldedArea    = true;
    input->targets.resize(4);
    input->targets[0].bFilter = true;
    input->targets[1].areaSign.shielded_areas.emplace_back();
    input->targets[2].bForceClassify = true;
    input->targets[3].areaSign.areas.emplace_back();
    data->SetTaskResult(data->dataType, input);
    auto batch = classifier.PrepareTargetBatch({skipped, data});
    REQUIRE(batch.outputs.size() == 2);
    REQUIRE(batch.images.size() == 1);
    CHECK(batch.images[0] == data->chanDataDec.frame);
    CHECK(batch.native_buffers.empty());
    REQUIRE(batch.targets[0].size() == 2);
    CHECK(batch.targets[0][0].bForceClassify);
    batch.targets[0][1].classifyRst.emplace_back().label = "result";
    batch.MergeResults();
    CHECK(batch.outputs[0]->GetTaskResult(AlgDataType::TaskDataClassify)->targets.empty());
    CHECK(batch.outputs[1]->dataType == AlgDataType::TaskDataLandmark);
    CHECK_FALSE(batch.outputs[1]->bHaveClassify);
    auto result = batch.outputs[1]->GetTaskResult(AlgDataType::TaskDataClassify);
    REQUIRE(result);
    CHECK(result->frameIndex == 21);
    CHECK(result->bHaveShieldedArea);
    REQUIRE(result->targets.size() == 4);
    CHECK(result->targets[0].bFilter);
    CHECK_FALSE(result->targets[1].areaSign.shielded_areas.empty());
    REQUIRE(result->targets.back().classifyRst.size() == 1);
    CHECK(result->targets.back().classifyRst.front().label == "result");
    CHECK(input->targets.back().classifyRst.empty());
    data->chanDataDec.frame.reset();
    CHECK(classifier.CheckFrame(*data) == util::ErrorEnum::FrameDataInvalid);
}

#ifdef COSMO_NN_USE_SOPHON_BACKEND
TEST_CASE("Sophon flow classifiers preserve routing with real frames and models",
          "[.classifier-flow-device]") {
    const auto* model_dir  = std::getenv("COSMO_TEST_CLASSIFY_MODEL_DIR");
    const auto* image_path = std::getenv("COSMO_TEST_IMAGE_PATH");
    REQUIRE(model_dir);
    REQUIRE(image_path);
    const std::filesystem::path model(model_dir);
    std::ifstream image_file(image_path, std::ios::binary);
    REQUIRE(image_file.good());
    const std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(image_file)),
                                     std::istreambuf_iterator<char>());
    mem::DeviceContext context;
    test::ScopedServiceOverride<mem::IDeviceContext> device(context);
    service::MemoryPoolServiceImpl pool;
    media::OsdTextRenderer osd;
    media::VideoFrameProcSophon frames(context.GetMediaHandle(), osd);
    auto decoded = frames.DecodeJpeg(bytes);
    REQUIRE(VideoFrameValid(decoded));
    auto image = frames.I4202BGR(decoded);
    REQUIRE(VideoFrameValid(image));

    using trompeloeil::_;
    test::MockModelService mapping;
    test::MockConfigReadService config;
    test::MockAppInfoService overview;
    test::ScopedServiceOverride<service::IModelPathMapping> models(mapping);
    test::ScopedServiceOverride<service::IConfigReadService> settings(config);
    test::ScopedServiceOverride<service::IOverviewConfig> recording(overview);
    ALLOW_CALL(mapping, GetModelCfg(_, _, _))
        .LR_SIDE_EFFECT(_2 = (model / "config.json").string())
        .LR_SIDE_EFFECT(_3 = (model / "model.nn").string())
        .RETURN(true);
    ALLOW_CALL(config, GetActionSwitch(_)).RETURN(true);
    ALLOW_CALL(overview, GetOverviewStructureRecord()).RETURN(false);

    for (const auto code :
         {AAClassify_Code, AAClassifyAttr_Code, AAClassifyArea_Code, AAClassifyGroup_Code}) {
        CAPTURE(code);
        ActionNode node;
        node.actionId   = code;
        node.atomicCode = "fixture-classification";
        std::unique_ptr<AiClassifierBase> action;
        if (code == AAClassify_Code) {
            action = std::make_unique<AiClassifier>("task", node);
        } else if (code == AAClassifyAttr_Code) {
            action = std::make_unique<AiClassifierAttr>("task", node);
        } else if (code == AAClassifyArea_Code) {
            action = std::make_unique<AiClassifierArea>("task", node);
        } else {
            action = std::make_unique<AiClassifierGroup>("task", node);
        }
        REQUIRE(action->AiSdkInit());
        std::vector<MsgTaskArea> areas(1), shielded;
        areas[0].areaId = "region";
        areas[0].points = {{0, 0}, {1, 1}};
        AreaToLocalBox(areas[0]);
        REQUIRE(action->SetArea("", "task", areas, shielded));
        AlgTaskUnit sink;
        sink.que = std::make_shared<AlgDataQueue<AlgDataPtr>>("classified");
        REQUIRE(action->RegistTaskQueue(sink));
        const bool group = code == AAClassifyGroup_Code;
        const bool attr  = code == AAClassifyAttr_Code;
        // A track packet without a result must not discard the next valid group in its batch.
        if (group) {
            REQUIRE(action->GetQueue()->Insert(MakeFrame(AlgDataType::TaskDataTrack)));
        }
        const int count = group ? 3 : (attr ? 2 : 1);
        for (int i = 0; i < count; ++i) {
            auto data               = std::make_shared<AlgData>();
            data->chanDataDec.frame = image;
            data->dataType = group || attr ? AlgDataType::TaskDataTrack : AlgDataType::ChannelDataDec;
            auto input     = std::make_shared<DataDetTrackClassify>();
            if ((group || attr) && i == 0) {
                for (int id = 0; id < (group ? 2 : 1); ++id) {
                    auto& target                                 = input->targets.emplace_back();
                    target.trackId                               = id;
                    target.box.width                             = static_cast<int>(image->GetWidth());
                    target.box.height                            = static_cast<int>(image->GetHeight());
                    target.areaSign.areas.emplace_back().area_id = "region";
                }
            }
            data->SetTaskResult(AlgDataType::TaskDataTrack, input);
            REQUIRE(action->GetQueue()->Insert(data));
        }
        REQUIRE(action->Start());
        std::vector<AlgDataPtr> received;
        for (int i = 0; i < count && sink.que->WaitForData(15000); ++i) {
            received.push_back(sink.que->Pop());
        }
        action->Stop();
        REQUIRE(action->RemoveTaskQueue(sink));
        REQUIRE(received.size() == static_cast<size_t>(count));
        const auto& output = received.front();
        REQUIRE(output);
        CHECK(output->dataType == (attr    ? AlgDataType::TaskDataTrack
                                   : group ? AlgDataType::TaskDataGroupClassify
                                           : AlgDataType::TaskDataClassify));
        const auto result = output->GetTaskResult(AlgDataType::TaskDataClassify);
        REQUIRE(result);
        REQUIRE(result->targets.size() == 1);
        const auto& target = result->targets.front();
        REQUIRE_FALSE(target.classifyRst.empty());
        if (attr) {
            REQUIRE(result == output->GetTaskResult(AlgDataType::TaskDataTrack));
            // Compare with the model's own category lookup. Plain classifiers can
            // return labels without providing any attribute category mapping.
            AiClassifierUnify reference(node.atomicCode, (model / "config.json").string(),
                                        (model / "model.nn").string());
            REQUIRE(reference.Init() == util::ErrorEnum::Success);
            AiDetectRstEl expected;
            expected.classifyRst = target.classifyRst;
            const auto status    = reference.GetAttributeCategory(expected);
            if (status == util::ErrorEnum::Success) {
                REQUIRE_FALSE(expected.attrRst.empty());
            } else {
                WARN(
                    "The supplied classifier has no usable category mapping; only label passthrough is "
                    "verified");
            }
            REQUIRE(target.attrRst.size() == expected.attrRst.size());
            for (size_t i = 0; i < expected.attrRst.size(); ++i) {
                CHECK(target.attrRst[i].category == expected.attrRst[i].category);
                CHECK(target.attrRst[i].measurementId == expected.attrRst[i].measurementId);
            }
        }
        if (group) {
            CHECK(result->targets.front().groupTargets == std::vector<int>{0, 1});
            REQUIRE(received.back());
            const auto last = received.back()->GetTaskResult(AlgDataType::TaskDataClassify);
            REQUIRE(last);
            CHECK(last->targets.empty());
        }
    }
}
#endif

}  // namespace cosmo
