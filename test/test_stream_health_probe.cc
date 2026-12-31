#include "catch_amalgamated.hpp"
#include "flow/video/StreamHealthProbe.h"

namespace {
using namespace cosmo::video_health;

TEST_CASE("Packet outage can be detected without any picture callbacks", "[video-health][stream]") {
    StreamHealthProbe probe;
    CHECK(probe.Poll(0) == StreamState::kIdle);
    probe.Start(0);
    CHECK(probe.Poll(4999) == StreamState::kWaiting);
    CHECK(probe.Poll(5000) == StreamState::kNoVideoPackets);
    probe.OnVideoPacket(5500);
    probe.OnDecodeInput(5501);
    probe.OnDecodedFrame(5502);
    probe.OnValidSample(5503);
    CHECK(probe.Poll(5503) == StreamState::kProgressing);
    CHECK(probe.Poll(10500) == StreamState::kNoVideoPackets);
    probe.OnVideoPacket(11000);
    CHECK(probe.Poll(11000) == StreamState::kWaiting);
    probe.Stop();
    probe.OnVideoPacket(12000);
    CHECK(probe.Poll(99999) == StreamState::kIdle);
}

TEST_CASE("Repeated decoder submissions cannot postpone the first blocked output", "[video-health][stream]") {
    StreamHealthProbe probe;
    probe.Start(0);
    for (int i = 0; i <= 8; ++i) {
        probe.OnVideoPacket(i * 1000);
        probe.OnDecodeInput(i * 1000);
        if (i < 8) {
            CHECK(probe.Poll(i * 1000) == StreamState::kWaiting);
        }
    }
    CHECK(probe.Poll(8000) == StreamState::kDecodeStalled);
    probe.OnDecodedFrame(8100);
    CHECK(probe.Poll(8100) == StreamState::kWaiting);
    probe.OnValidSample(8101);
    CHECK(probe.Poll(8101) == StreamState::kProgressing);
    probe.Start(8400);
    probe.OnValidSample(8500);
    CHECK(probe.Poll(8500) == StreamState::kWaiting);
}

TEST_CASE("Intentional I-frame sampling and missed samples are distinct from decoder stalls",
          "[video-health][stream]") {
    StreamHealthProbe probe;
    probe.Start(0);
    for (int i = 0; i <= 15; ++i) {
        probe.OnVideoPacket(i * 1000);
    }
    CHECK(probe.Poll(15000) == StreamState::kSampleMissing);
    probe.OnDecodeInput(15000);
    probe.OnDecodedFrame(15001);
    probe.OnValidSample(15002);
    CHECK(probe.Poll(15002) == StreamState::kProgressing);
    for (int i = 16; i <= 31; ++i) {
        probe.OnVideoPacket(i * 1000);
        probe.OnDecodeInput(i * 1000);
        probe.OnDecodedFrame(i * 1000);
    }
    CHECK(probe.Poll(31000) == StreamState::kSampleMissing);
    probe.OnValidSample(31000);
    CHECK(probe.Poll(31000) == StreamState::kProgressing);
}

TEST_CASE("A late first packet starts a new evidence window after a long outage", "[video-health][stream]") {
    StreamHealthProbe probe;
    probe.Start(0);
    CHECK(probe.Poll(20000) == StreamState::kNoVideoPackets);
    probe.OnVideoPacket(20001);
    CHECK(probe.Poll(20001) == StreamState::kWaiting);
    probe.OnDecodeInput(20002);
    probe.OnDecodedFrame(20003);
    probe.OnValidSample(20004);
    probe.OnDecodeInput(20005);
    probe.OnVideoPacket(24000);
    probe.OnVideoPacket(28000);
    CHECK(probe.Poll(28005) == StreamState::kDecodeStalled);
    probe.OnDecodedFrame(28006);
    CHECK(probe.Poll(28006) == StreamState::kWaiting);
    probe.OnValidSample(28007);
    CHECK(probe.Poll(28007) == StreamState::kProgressing);
}
}  // namespace

TEST_CASE("RTSP startup grace and recovery confirmation are independent", "[video-health][stream]") {
    using namespace cosmo::video_health;
    StreamHealthProbe probe({5000, 8000, 15000, 12000, true});
    probe.Start(0);
    CHECK(probe.Poll(6100) == StreamState::kWaiting);
    CHECK(probe.OnVideoPacket(6200, true));
    probe.OnDecodeInput(6201);
    probe.OnDecodedFrame(6202);
    probe.OnValidSample(6203);
    CHECK(probe.Poll(6203) == StreamState::kProgressing);
    CHECK(probe.Poll(11200) == StreamState::kNoVideoPackets);
    REQUIRE(probe.OnVideoPacket(11450));
    probe.OnDecodeInput(11451);
    probe.OnDecodedFrame(11452);
    probe.OnValidSample(11453);
    CHECK(probe.Poll(11453) == StreamState::kNoVideoPackets);
    CHECK(probe.Poll(16450) == StreamState::kNoVideoPackets);
    REQUIRE(probe.OnVideoPacket(17000, true));
    CHECK(probe.Poll(17000) == StreamState::kNoVideoPackets);
    CHECK_FALSE(probe.OnVideoPacket(17250));
    CHECK(probe.Poll(17250) == StreamState::kWaiting);
    probe.OnDecodeInput(17251);
    probe.OnDecodedFrame(17252);
    probe.OnValidSample(17253);
    CHECK(probe.Poll(17253) == StreamState::kProgressing);
    probe.Start(18000);
    CHECK(probe.Poll(29999) == StreamState::kWaiting);
    CHECK(probe.Poll(30000) == StreamState::kNoVideoPackets);
    probe.OnVideoPacket(30100, true);
    CHECK(probe.Poll(30100) == StreamState::kNoVideoPackets);
    probe.Stop();
    CHECK(probe.Poll(30200) == StreamState::kIdle);
}
