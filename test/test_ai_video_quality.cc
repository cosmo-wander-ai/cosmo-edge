#include <algorithm>
#include <cstdint>
#include <memory>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"

#define private public
#include "flow/video/AiVideoQuality.h"
#include "flow/video/ChannelHealth.h"
#undef private
#include "flow/video/AiVideoQualityMng.h"
#include "mem/AllocatorCpu.h"
#include "mem/MemoryPoolMng.h"
#include "service/system/dto/SystemMsgTypes.h"
#include "util/dto/ActionCodes.h"

namespace {

class TestableAiVideoQuality final : public cosmo::AiVideoQuality {
public:
    using AiVideoQuality::AiVideoQuality;

    [[nodiscard]] cosmo::util::ErrorEnum Status() const {
        return action_status;
    }
};

cosmo::ActionNode MakeVideoQualityAction() {
    cosmo::ActionNode action;
    action.actionId     = std::string(cosmo::AAVideoDiagnosis_Code);
    action.actionName   = std::string(cosmo::AAVideoDiagnosis_Name);
    action.flowActionId = "video-quality-flow";
    return action;
}

}  // namespace

TEST_CASE("AiVideoQuality reports unsupported without an analyser backend", "[video-quality][unsupported]") {
    auto action = MakeVideoQualityAction();
    TestableAiVideoQuality video_quality("video-quality-task", action);

    CHECK_FALSE(video_quality.AiSdkInit());
    CHECK(video_quality.Status() == cosmo::util::ErrorEnum::NotImplement);

    CHECK_FALSE(video_quality.AiSdkInit());
    CHECK(video_quality.Status() == cosmo::util::ErrorEnum::NotImplement);
}

TEST_CASE("AiVideoQuality unsupported lifecycle remains restartable",
          "[video-quality][unsupported][lifecycle]") {
    auto action = MakeVideoQualityAction();
    TestableAiVideoQuality video_quality("video-quality-task", action);

    REQUIRE(video_quality.Start());
    CHECK(video_quality.Status() == cosmo::util::ErrorEnum::NotImplement);
    std::vector<cosmo::AlgActionDataQueueStatus> statuses;
    video_quality.QueueStatus(statuses);
    REQUIRE(statuses.size() == 1);
    CHECK(statuses.front().actionStatus == cosmo::util::ErrorEnum::NotImplement);
    video_quality.Stop();

    REQUIRE(video_quality.Start());
    CHECK(video_quality.Status() == cosmo::util::ErrorEnum::NotImplement);
    video_quality.Stop();
}

TEST_CASE("AiVideoQuality drops input without publishing a synthetic result",
          "[video-quality][unsupported][fail-closed]") {
    auto action = MakeVideoQualityAction();
    TestableAiVideoQuality video_quality("video-quality-task", action);

    cosmo::AlgTaskUnit downstream;
    downstream.channel_id   = "channel";
    downstream.task_id      = "downstream-task";
    downstream.actionId     = "downstream-action";
    downstream.flowActionId = "downstream-flow";
    downstream.fps          = -1.0f;
    downstream.dataType     = cosmo::AlgDataType::TaskDataAiVideoQuality;
    downstream.que = std::make_shared<cosmo::AlgDataQueue<cosmo::AlgDataPtr>>("video-quality-downstream");
    REQUIRE(video_quality.RegistTaskQueue(downstream));

    constexpr int width      = 16;
    constexpr int height     = 16;
    constexpr int frame_size = width * height * 3 / 2;
    cosmo::mem::MemoryPoolMng memory_pool(std::make_unique<cosmo::mem::AllocatorCpu>(), {frame_size});
    cosmo::mem::SetMemoryPoolContext(&memory_pool);
    struct PoolReset {
        ~PoolReset() {
            cosmo::mem::SetMemoryPoolContext(nullptr);
        }
    } pool_reset;

    auto frame = std::make_shared<cosmo::media::VideoFrame>(width, height,
                                                            cosmo::media::PixelFormat::PIXEL_I420, 42, 1000);
    REQUIRE(VideoFrameValid(frame));
    std::fill_n(frame->GetData(), frame->GetSize(), static_cast<std::uint8_t>(128));

    auto input                         = std::make_shared<cosmo::AlgData>();
    input->dataType                    = cosmo::AlgDataType::ChannelDataDec;
    input->chanDataDec.frame           = frame;
    input->chanDataDec.reportTimeStamp = 1000;
    video_quality.HandFrame(input);

    CHECK(video_quality.Status() == cosmo::util::ErrorEnum::NotImplement);
    CHECK(downstream.que->RestSize() == 0);
    CHECK_FALSE(input->bHaveClassify);
    CHECK(input->dataType == cosmo::AlgDataType::ChannelDataDec);
    CHECK(input->taskResults.empty());
    CHECK(input->chanDataDec.frame == frame);
    REQUIRE(video_quality.RemoveTaskQueue(downstream));
}

TEST_CASE("AiVideoQuality returns empty overview without service dependencies",
          "[video-quality][unsupported]") {
    auto action = MakeVideoQualityAction();
    TestableAiVideoQuality video_quality("video-quality-task", action);

    const auto overview = video_quality.GetOverviewInfo("channel", "video-quality-task");
    CHECK(overview.aiFrames.empty());
}

TEST_CASE("AiVideoQuality manager preserves unsupported action lifecycle",
          "[video-quality][unsupported][manager]") {
    auto action = MakeVideoQualityAction();
    cosmo::AiVideoQualityMng manager;

    const auto first  = manager.GetInst("video-quality-task", action);
    const auto second = manager.GetInst("video-quality-task", action);
    REQUIRE(first);
    CHECK(first == second);
    CHECK_FALSE(first->AiSdkInit());
    CHECK(manager.DeleteInst(first, "video-quality-task"));
}

TEST_CASE("Native video diagnosis shares a channel probe until its last subscriber leaves",
          "[video-health][video-quality]") {
    using namespace cosmo;
    video_health::ChannelHealth probe("cam");
    auto task = [](const std::string& id) {
        AlgTaskUnit unit;
        unit.channel_id   = "cam";
        unit.task_id      = id;
        unit.flowActionId = "video-quality-flow";
        unit.que          = std::make_shared<AlgDataQueue<AlgDataPtr>>(id);
        return unit;
    };
    auto a = task("A");
    auto b = task("B");
    probe.Begin();
    REQUIRE(probe.Subscribe(a));
    REQUIRE(probe.Subscribe(b));
    probe.Packet(4);
    probe.DecodeInput(4);
    CHECK_FALSE(probe.Decoded(3));
    CHECK(probe.Decoded(4));
    probe.Tick();
    auto first  = a.que->Pop();
    auto second = b.que->Pop();
    REQUIRE(first);
    REQUIRE(second);
    REQUIRE(first->videoHealth);
    CHECK(first->videoHealth == second->videoHealth);
    CHECK(first->videoHealth->decoded == 1);
    CHECK(first->videoHealth->stream == "waiting");
    CHECK(first->taskId == "A");
    CHECK(second->taskId == "B");
    auto action = MakeVideoQualityAction();
    TestableAiVideoQuality node("A", action, "cam");
    REQUIRE(node.AiSdkInit());
    node.HandFrame(second);
    CHECK(node.Status() == util::ErrorEnum::FlowDataInvalid);
    CHECK_FALSE(node.Snapshot());
    node.HandFrame(first);
    CHECK(node.Status() == util::ErrorEnum::Success);
    std::vector<AlgActionDataQueueStatus> statuses;
    node.QueueStatus(statuses);
    REQUIRE(statuses.size() == 1);
    CHECK(statuses.front().videoHealth == first->videoHealth);
    ActionStatus wire;
    nlohmann::json plain = wire;
    CHECK_FALSE(plain.contains("videoHealth"));
    wire.videoHealth       = node.Snapshot();
    nlohmann::json encoded = wire;
    CHECK(encoded.at("videoHealth").at("packets") == 1);
    auto decoded = encoded.get<ActionStatus>();
    REQUIRE(decoded.videoHealth);
    CHECK(decoded.videoHealth->streamIndex == 4);
    plain.get_to(decoded);
    CHECK_FALSE(decoded.videoHealth);
    node.ResetStateOnRestart();
    CHECK_FALSE(node.Snapshot());
    REQUIRE(probe.Unsubscribe(a));
    probe.Packet(5);
    probe.Tick();
    CHECK(a.que->RestSize() == 0);
    auto latest = b.que->Pop();
    REQUIRE(latest);
    CHECK(latest->videoHealth->packets == 2);
    CHECK(first->videoHealth->packets == 1);
    probe.End();
    auto end = b.que->Pop();
    REQUIRE(end);
    CHECK(end->videoHealth->stream == "idle");
    CHECK(probe.RemoveTask("B") == 1);
    probe.Begin();
    probe.Packet(6);
    CHECK_FALSE(probe.Decoded(6));
    probe.Tick();
    CHECK(b.que->RestSize() == 0);
}

TEST_CASE("Native video diagnosis rejects unsupported SDK options before starting", "[video-quality]") {
    auto action = MakeVideoQualityAction();
    cosmo::MsgDynamicKeyValue param;
    param.key   = "param.videoDiagnosisType";
    param.value = "1";
    action.configObject.params.push_back(param);
    TestableAiVideoQuality node("task", action, "cam");
    CHECK_FALSE(node.Start());
    CHECK(node.Status() == cosmo::util::ErrorEnum::NotImplement);
}

TEST_CASE("Channel sampling tolerates GOP jitter without catch-up bursts", "[video-health][video-quality]") {
    cosmo::video_health::ChannelHealth channel("cam");
    CHECK(channel.TakeSample(10000));
    CHECK_FALSE(channel.TakeSample(11000));
    CHECK(channel.TakeSample(11990));
    CHECK_FALSE(channel.TakeSample(13945));
    CHECK(channel.TakeSample(14003));
    CHECK(channel.TakeSample(16000));
    CHECK(channel.TakeSample(29000));
    CHECK_FALSE(channel.TakeSample(29001));
    CHECK_FALSE(channel.TakeSample(30000));
    CHECK(channel.TakeSample(31000));
}

TEST_CASE("Health events only close on observed recovery or explicit stop", "[video-quality]") {
    using namespace cosmo::video_health;
    Incident state;
    std::vector<Transition> events;
    int sequence{};
    auto observe = [&](std::string stream, std::string picture, int64_t now, bool accept = true) {
        cosmo::VideoHealthStatus s;
        s.stream  = stream;
        s.picture = picture;
        return state.Observe(
            s, 100000 - now, now,
            [&](auto event) {
                if (accept)
                    events.push_back(event);
                return accept;
            },
            [&] { return std::to_string(++sequence); });
    };
    CHECK(observe("waiting", "unknown", 1));
    CHECK_FALSE(observe("progressing", "black", 2, false));
    REQUIRE(events.empty());
    CHECK(observe("progressing", "black", 3));
    CHECK(observe("progressing", "black", 4));
    CHECK(observe("waiting", "unknown", 5));
    CHECK(observe("progressing", "unknown", 6));
    REQUIRE(events.size() == 1);
    CHECK(events[0].phase == "raised");
    CHECK_FALSE(observe("progressing", "no_finding", 7, false));
    CHECK(observe("progressing", "no_finding", 8));
    CHECK(observe("progressing", "no_finding", 9));
    REQUIRE(events.size() == 2);
    CHECK(events[1].incidentId == events[0].incidentId);
    CHECK(events[1].reason == "black");
    CHECK(events[1].durationMs == 5);
    CHECK(events[1].phase == "recovered");
    CHECK(observe("no_video_packets", "unknown", 10));
    CHECK(observe("decode_stalled", "unknown", 11));
    CHECK(observe("idle", "unknown", 12));
    CHECK(observe("idle", "unknown", 13));
    REQUIRE(events.size() == 6);
    CHECK(events[3].phase == "superseded");
    CHECK(events[3].incidentId == events[2].incidentId);
    CHECK(events[4].reason == "decode_stalled");
    CHECK(events[5].phase == "ended");
    CHECK(events[5].incidentId == events[4].incidentId);
}

TEST_CASE("Health mask updates validate both bounds and discard only stale samples", "[video-quality]") {
    cosmo::video_health::ChannelHealth channel("cam");
    auto option = [](std::string key, std::string value) {
        cosmo::MsgDynamicKeyValue item;
        item.key   = key;
        item.value = value;
        return item;
    };
    CHECK(
        channel.Configure({option("param.healthSensitivity", "3"), option("param.healthMaskBottom", "30")}));
    auto generation = channel.generation_;
    CHECK(channel.options_.maskBottom == 30);
    CHECK(channel.Configure({option("param.other", "1")}));
    CHECK(channel.generation_ == generation);
    CHECK(channel.Configure({option("param.healthReference", "1")}));
    CHECK(channel.generation_ == generation + 1);
    generation = channel.generation_;
    CHECK(channel.Configure({option("param.healthReference", "1")}));
    CHECK_FALSE(channel.Configure({option("param.healthReference", "2")}));
    CHECK_FALSE(channel.Configure({option("param.healthReference", "-1")}));
    CHECK_FALSE(
        channel.Configure({option("param.healthSensitivity", "1"), option("param.healthMaskTop", "31")}));
    CHECK_FALSE(channel.Configure({option("param.healthSensitivity", "0")}));
    CHECK_FALSE(channel.Configure({option("param.healthMaskTop", "1.5")}));
    CHECK_FALSE(channel.Configure({option("param.healthMaskTop", "-1")}));
    CHECK(channel.options_.sensitivity == 3);
    CHECK(channel.generation_ == generation);
    CHECK(channel.Configure({option("param.healthMaskTop", "15")}));
    CHECK(channel.generation_ == generation + 1);
}
