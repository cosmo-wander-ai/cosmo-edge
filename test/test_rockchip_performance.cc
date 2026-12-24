#include <filesystem>
#include <fstream>
#include <future>
#include <string>

#include "catch_amalgamated.hpp"
#include "platform/RknnDetectorCores.h"
#include "platform/RockchipPerformance.h"
#include "util/RuntimeIsolation.h"
#include "util/UuidUtil.h"

namespace cosmo::platform {
namespace {
    namespace fs = std::filesystem;

    struct RockchipFiles {
        fs::path root       = fs::temp_directory_path() / ("cosmo-rockchip-" + util::GenerateUUID());
        fs::path compatible = root / "compatible";
        fs::path cpu        = root / "devices/system/cpu/cpufreq";
        fs::path dmc        = root / "class/devfreq/dmc/governor";
        fs::path rk3576     = root / "class/devfreq/27700000.npu/governor";
        fs::path rk3588     = root / "class/devfreq/fdab0000.npu/governor";

        ~RockchipFiles() {
            std::error_code error;
            fs::remove_all(root, error);
        }

        void Write(const fs::path& path, const std::string& value) {
            fs::create_directories(path.parent_path());
            std::ofstream out(path, std::ios::binary);
            out << value;
            REQUIRE(out.good());
        }

        std::string Read(const fs::path& path) {
            std::ifstream in(path);
            std::string value;
            REQUIRE(std::getline(in, value));
            return value;
        }
    };

    TEST_CASE_METHOD(RockchipFiles, "Rockchip policy requires a complete matching chip token",
                     "[rockchip-performance]") {
        CHECK_FALSE(DetectRockchipPerformance("rk3576", compatible));
        for (const auto* token : {"rockchip,rk3588", "vendor,rk3576-board", "rockchip,rk35760"}) {
            Write(compatible, std::string(token) + '\0');
            CHECK_FALSE(DetectRockchipPerformance("rk3576", compatible));
        }
        Write(compatible, "rockchip,rk3576");
        CHECK_FALSE(DetectRockchipPerformance("rk3576", compatible));
        Write(compatible, std::string("rockchip,rv1126b") + '\0');
        CHECK_FALSE(DetectRockchipPerformance("rv1126b", compatible));
    }

    TEST_CASE("Only the RK3588 triple-core profile enables video instance placement",
              "[rockchip-performance][detector-cores]") {
        const RockchipPerformance dual{"rk3576", "", RknnCoreMode::Core01};
        const RockchipPerformance automatic{"rk3588", "", RknnCoreMode::Auto};
        const RockchipPerformance other{"rv1126b", "", RknnCoreMode::Core012};
        CHECK_FALSE(RknnDetectorSlot::Acquire(nullptr));
        CHECK_FALSE(RknnDetectorSlot::Acquire(&dual));
        CHECK_FALSE(RknnDetectorSlot::Acquire(&automatic));
        CHECK_FALSE(RknnDetectorSlot::Acquire(&other));
    }

    TEST_CASE("RK3588 video slots share three cores and reclaim a non-last slot on removal",
              "[rockchip-performance][detector-cores]") {
        const RockchipPerformance profile{"rk3588", "", RknnCoreMode::Core012};
        auto first = RknnDetectorSlot::Acquire(&profile);
        REQUIRE(first);
        CHECK(first->Mode() == RknnCoreMode::Core012);
        auto second = RknnDetectorSlot::Acquire(&profile);
        CHECK(first->Mode() == RknnCoreMode::Core0);
        CHECK(second->Mode() == RknnCoreMode::Core1);
        auto third  = RknnDetectorSlot::Acquire(&profile);
        auto fourth = RknnDetectorSlot::Acquire(&profile);
        CHECK(third->Mode() == RknnCoreMode::Core2);
        CHECK(fourth->Mode() == RknnCoreMode::Core0);

        second.reset();
        CHECK(first->Mode() == RknnCoreMode::Core0);
        CHECK(fourth->Mode() == RknnCoreMode::Core1);
        CHECK(third->Mode() == RknnCoreMode::Core2);
        first.reset();
        CHECK(third->Mode() == RknnCoreMode::Core0);
        CHECK(fourth->Mode() == RknnCoreMode::Core1);
        auto replacement = RknnDetectorSlot::Acquire(&profile);
        CHECK(replacement->Mode() == RknnCoreMode::Core2);
        replacement.reset();
        third.reset();
        CHECK(fourth->Mode() == RknnCoreMode::Core012);
    }

    TEST_CASE("A detector holds one core selection across a frame while streams change",
              "[rockchip-performance][detector-cores]") {
        const RockchipPerformance profile{"rk3588", "", RknnCoreMode::Core012};
        auto first  = RknnDetectorSlot::Acquire(&profile);
        auto second = RknnDetectorSlot::Acquire(&profile);
        CHECK(ScopedRknnDetectorCore::Current() == RknnCoreMode::Auto);
        {
            const ScopedRknnDetectorCore frame(first.get());
            auto other = std::async(std::launch::async, [&] {
                const ScopedRknnDetectorCore other_frame(second.get());
                return ScopedRknnDetectorCore::Current();
            });
            CHECK(other.get() == RknnCoreMode::Core1);
            second.reset();
            CHECK(first->Mode() == RknnCoreMode::Core012);
            CHECK(ScopedRknnDetectorCore::Current() == RknnCoreMode::Core0);
            {
                const ScopedRknnDetectorCore unrelated(nullptr);
                CHECK(ScopedRknnDetectorCore::Current() == RknnCoreMode::Auto);
            }
            CHECK(ScopedRknnDetectorCore::Current() == RknnCoreMode::Core0);
        }
        CHECK(ScopedRknnDetectorCore::Current() == RknnCoreMode::Auto);
        const ScopedRknnDetectorCore next_frame(first.get());
        CHECK(ScopedRknnDetectorCore::Current() == RknnCoreMode::Core012);
    }

    TEST_CASE_METHOD(RockchipFiles, "Rockchip applies only the target NPU, DDR and all CPU policies",
                     "[rockchip-performance]") {
        const std::string chip = GENERATE("rk3576", "rk3588");
        Write(compatible, std::string("vendor,board") + '\0' + "rockchip," + chip + '\0');
        const auto* profile = DetectRockchipPerformance(chip, compatible);
        REQUIRE(profile);
        const bool dual = chip == "rk3576";
        CHECK(profile->core_mode == (dual ? RknnCoreMode::Core01 : RknnCoreMode::Core012));
        const auto big       = cpu / "policy6/scaling_governor";
        const auto little    = cpu / "policy0/scaling_governor";
        const auto unrelated = cpu / "policy_backup/scaling_governor";
        for (const auto& path : {big, little, unrelated, rk3576, rk3588, dmc})
            Write(path, "ondemand\n");

        SECTION("normal startup") {
            REQUIRE(ApplyRockchipGovernors(*profile, root));
            CHECK(Read(dual ? rk3576 : rk3588) == "performance");
        }
        SECTION("a missing NPU governor leaves the other writes enabled") {
            const auto& missing = dual ? rk3576 : rk3588;
            fs::remove(missing);
            CHECK_FALSE(ApplyRockchipGovernors(*profile, root));
            CHECK_FALSE(fs::exists(missing));
        }
        SECTION("a successful write without readback is reported as a failure") {
            const auto& npu = dual ? rk3576 : rk3588;
            fs::remove(npu);
            fs::create_symlink("/dev/null", npu);
            CHECK_FALSE(ApplyRockchipGovernors(*profile, root));
        }
        SECTION("isolated mode preserves host settings") {
            const runtime::RuntimeIsolationScope isolation(true);
            CHECK_FALSE(ApplyRockchipGovernors(*profile, root));
            for (const auto& path : {big, little, rk3576, rk3588, dmc})
                CHECK(Read(path) == "ondemand");
            return;
        }
        CHECK(Read(dual ? rk3588 : rk3576) == "ondemand");
        CHECK(Read(unrelated) == "ondemand");
        for (const auto& path : {big, little, dmc})
            CHECK(Read(path) == "performance");
    }
}  // namespace
}  // namespace cosmo::platform
