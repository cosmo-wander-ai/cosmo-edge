#include "catch_amalgamated.hpp"
#include "media/AxeraStreamBufferPolicy.h"

using cosmo::media::SelectAxeraStreamBuffers;

TEST_CASE("AX native H.264 gets the cached stream pool without benchmark flags", "[axera][vdec]") {
    const auto standard = SelectAxeraStreamBuffers(true, true, nullptr, nullptr);
    REQUIRE(standard.reuse);
    REQUIRE(standard.cached);
    const auto deployed = SelectAxeraStreamBuffers(true, true, "1", "1");
    REQUIRE(deployed.reuse == standard.reuse);
    REQUIRE(deployed.cached == standard.cached);

    const auto uncached = SelectAxeraStreamBuffers(true, true, nullptr, "0");
    REQUIRE(uncached.reuse);
    REQUIRE_FALSE(uncached.cached);
    const auto unpooled = SelectAxeraStreamBuffers(true, true, "0", "1");
    REQUIRE_FALSE(unpooled.reuse);
    REQUIRE_FALSE(unpooled.cached);
}

TEST_CASE("AX host and unwitnessed inputs retain their stream-buffer policy", "[axera][vdec]") {
    const auto host = SelectAxeraStreamBuffers(false, false, "1", "1");
    REQUIRE_FALSE(host.reuse);
    REQUIRE_FALSE(host.cached);
    const auto packet = SelectAxeraStreamBuffers(true, false, nullptr, nullptr);
    REQUIRE_FALSE(packet.reuse);
    REQUIRE_FALSE(packet.cached);
    const auto reused = SelectAxeraStreamBuffers(true, false, "1", "1");
    REQUIRE(reused.reuse);
    REQUIRE_FALSE(reused.cached);
}
