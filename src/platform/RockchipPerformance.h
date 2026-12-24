#pragma once

#include <cstdint>
#include <filesystem>
#include <string_view>

namespace cosmo::platform {

enum class RknnCoreMode : uint8_t { Auto, Core0, Core1, Core01, Core012, Split, Core2 };

struct RockchipPerformance {
    std::string_view chip;
    const char* npu_device;
    RknnCoreMode core_mode;
    const char* cpu_governor = "performance";
    const char* npu_governor = "performance";
    const char* ddr_governor = "performance";
};

// Only a complete device-tree token matching the build target enables a profile.
const RockchipPerformance* DetectRockchipPerformance(std::string_view target,
                                                     const std::filesystem::path& compatible);
const RockchipPerformance* GetRockchipPerformance();
bool ApplyRockchipGovernors(const RockchipPerformance& profile, const std::filesystem::path& sys_root);

}  // namespace cosmo::platform
