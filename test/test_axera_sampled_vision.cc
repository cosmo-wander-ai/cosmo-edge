#include "catch_amalgamated.hpp"
#include "flow/channel/NativeFaceReservation.h"
#include "flow/channel/SampledVision.h"

using cosmo::NativeFaceReservation;
namespace sampled = cosmo::sampled_vision;

TEST_CASE("AX sampled video consumers cannot claim native buffers", "[axera][sampled-vision]") {
    REQUIRE(sampled::IsVideoAction(cosmo::DAQwen3VL_Code));
    REQUIRE(sampled::IsVideoAction(cosmo::DADinoDetect_Code));
    REQUIRE_FALSE(sampled::IsVideoAction(cosmo::PDAQwen3VL_Code));
    REQUIRE_FALSE(sampled::IsVideoAction(cosmo::PDADino_Code));
    REQUIRE_FALSE(sampled::IsVideoAction(cosmo::AADetect_Code));
    REQUIRE_FALSE(sampled::IsVideoAction(cosmo::BAStreamChannel_Code));
    REQUIRE_FALSE(sampled::IsVideoAction("DA_00003x"));

    NativeFaceReservation r;
    std::vector<std::string> tasks{"c-ChannelTask", "c_74470", "c_60581", "c_vlm", "c_dino"};
    auto person = std::make_shared<int>(1);
    auto face   = std::make_shared<int>(2);
    REQUIRE(r.Reserve(false, tasks, person, tasks[1], tasks[0]));
    REQUIRE_FALSE(r.CanJoin(tasks[3], true));
    REQUIRE_FALSE(r.AllowsTask(tasks[3]));
    REQUIRE_FALSE(r.AllowsTask(tasks[4]));
    REQUIRE(r.CanDetachTask(tasks[3]));
    REQUIRE_FALSE(r.CanDetachTask(tasks[0]));
    REQUIRE_FALSE(r.CanDetachTask(tasks[1]));
    REQUIRE_FALSE(r.CanJoin(tasks[2], false));
    REQUIRE(r.CanJoin(tasks[2], true));
    REQUIRE(r.Reserve(true, tasks, face, tasks[2], tasks[0]));
    REQUIRE_FALSE(r.CanJoin(tasks[3], true));
    REQUIRE(r.Release(true, face));
    REQUIRE_FALSE(r.Release(true, person));
    REQUIRE_FALSE(r.Release(true, face, true));
    REQUIRE(r.Release(true, person, true));
    REQUIRE(r.Active());
    REQUIRE_FALSE(r.AllowsTask(tasks[1]));
    REQUIRE(r.CanDetachTask(tasks[1]));
    REQUIRE(r.IsCameraMetadataTask(tasks[0]));
    REQUIRE(r.CanJoin(tasks[1], false));
    REQUIRE(r.Reserve(true, tasks, person, tasks[1], tasks[0]));
    REQUIRE(r.AllowsTask(tasks[1]));
    REQUIRE_FALSE(r.AllowsTask(tasks[4]));
    REQUIRE(r.Release(true, person, true));
    r.WorkersStopped();
    REQUIRE_FALSE(r.Active());
    REQUIRE_FALSE(r.IsCameraMetadataTask(tasks[0]));
    REQUIRE(r.Reserve(false, tasks, person, tasks[1], tasks[0]));
    REQUIRE(r.Release(false, person));
}

TEST_CASE("AX host-only stream promotes once and restores its original mode on failure",
          "[axera][sampled-vision]") {
    using sampled::StreamMode;
    std::string history;
    const auto stop = [&]() {
        history += 's';
        return true;
    };
    const auto start = [&](bool native) {
        history += native ? 'N' : 'H';
        return true;
    };
    REQUIRE(sampled::Promote(stop, start) == StreamMode::Native);
    REQUIRE(history == "sN");
    history.clear();
    REQUIRE(sampled::Promote(stop, [&](bool native) { return start(native) && !native; }) ==
            StreamMode::Host);
    REQUIRE(history == "sNsH");
    history.clear();
    REQUIRE(sampled::Promote([]() { return false; }, start) == StreamMode::Failed);
    REQUIRE(history.empty());
    REQUIRE(sampled::Promote(stop, [](bool) { return false; }) == StreamMode::Failed);
}

TEST_CASE("Distinct catalog cascades share one channel with independent lifetimes", "[axera][cascade]") {
    NativeFaceReservation r([](const std::string& scene) -> std::string {
        if (scene == "a" || scene == "alias")
            return "one";
        if (scene == "b" || scene == "c")
            return scene;
        return {};
    });
    std::vector<std::string> tasks{"cam_a", "cam_b", "cam_c", "cam_alias", "cam_74470", "other_b"};
    auto a = std::make_shared<int>(1);
    auto b = std::make_shared<int>(2);
    auto c = std::make_shared<int>(3);
    REQUIRE(r.Reserve(false, tasks, a, tasks[0]));
    CHECK_FALSE(r.CanJoin(tasks[3], true));
    CHECK_FALSE(r.CanJoin(tasks[4], true));
    CHECK_FALSE(r.CanJoin(tasks[5], true));
    CHECK_FALSE(r.CanJoin(tasks[1], false));
    REQUIRE(r.CanJoin(tasks[1], true));
    REQUIRE(r.Reserve(true, tasks, b, tasks[1]));
    REQUIRE(r.CanJoin(tasks[2], true));
    REQUIRE(r.Reserve(true, tasks, c, tasks[2]));
    REQUIRE(r.AllowsTask(tasks[2]));
    CHECK_FALSE(r.CanJoin(tasks[2], true));
    CHECK_FALSE(r.CanJoin("cam_unknown", true));
    REQUIRE(r.Release(true, b));
    REQUIRE_FALSE(r.AllowsTask(tasks[1]));
    REQUIRE(r.AllowsTask(tasks[0]));
    REQUIRE(r.CanJoin(tasks[1], true));
    REQUIRE(r.Release(true, a));
    REQUIRE_FALSE(r.Release(true, c));
    REQUIRE(r.Release(false, c));
    REQUIRE_FALSE(r.Active());
}
