#include "platform/RockchipPerformance.h"

#include <fstream>
#include <string>

#include "util/Log.h"
#include "util/RuntimeIsolation.h"

namespace cosmo::platform {
namespace {
    constexpr RockchipPerformance kProfiles[] = {
        {"rk3576", "27700000.npu", RknnCoreMode::Core01},
        {"rk3588", "fdab0000.npu", RknnCoreMode::Core012},
    };

    bool SetGovernor(const std::filesystem::path& path, const char* governor) {
        std::error_code error;
        if (!std::filesystem::exists(path, error)) {
            LOG_WARN("Governor unavailable: {}", path.string());
            return false;
        }
        std::ofstream output(path);
        output << governor << '\n';
        output.close();
        if (!output) {
            LOG_WARN("Failed to set {} to {}", path.string(), governor);
            return false;
        }
        std::ifstream input(path);
        std::string actual;
        if (!std::getline(input, actual) || actual != governor) {
            LOG_WARN("Governor readback failed: {} requested={} actual={}", path.string(), governor, actual);
            return false;
        }
        LOG_INFO("{}={}", path.string(), actual);
        return true;
    }
}  // namespace

const RockchipPerformance* DetectRockchipPerformance(std::string_view target,
                                                     const std::filesystem::path& compatible) {
    for (const auto& profile : kProfiles) {
        if (profile.chip != target)
            continue;
        const std::string expected = "rockchip," + std::string(target);
        std::ifstream input(compatible, std::ios::binary);
        std::string token;
        while (std::getline(input, token, '\0') && !input.eof()) {
            if (token == expected)
                return &profile;
        }
        LOG_WARN("Skipping {} performance profile: device tree does not confirm target", target);
    }
    return nullptr;
}

const RockchipPerformance* GetRockchipPerformance() {
#ifdef COSMO_NN_USE_RKNN_BACKEND
    static const auto* profile =
        DetectRockchipPerformance(COSMO_RKNN_TARGET_CHIP, "/proc/device-tree/compatible");
    return profile;
#else
    return nullptr;
#endif
}

bool ApplyRockchipGovernors(const RockchipPerformance& profile, const std::filesystem::path& sys_root) {
    if (runtime::IsIsolatedRuntime())
        return false;

    const auto devfreq = sys_root / "class/devfreq";
    bool success       = SetGovernor(devfreq / profile.npu_device / "governor", profile.npu_governor);
    success &= SetGovernor(devfreq / "dmc/governor", profile.ddr_governor);

    const auto cpufreq = sys_root / "devices/system/cpu/cpufreq";
    std::error_code error;
    bool found = false;
    for (std::filesystem::directory_iterator it(cpufreq, error), end; !error && it != end;
         it.increment(error)) {
        const auto name = it->path().filename().string();
        if (name.compare(0, 6, "policy") != 0 || name.size() == 6 ||
            name.find_first_not_of("0123456789", 6) != std::string::npos)
            continue;
        found = true;
        success &= SetGovernor(it->path() / "scaling_governor", profile.cpu_governor);
    }
    if (error || !found) {
        LOG_WARN("Cannot enumerate CPU frequency policies in {}", cpufreq.string());
        return false;
    }
    return success;
}

}  // namespace cosmo::platform
