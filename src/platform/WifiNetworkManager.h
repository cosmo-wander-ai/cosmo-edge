// NetworkManager backend for RK3588 Wi-Fi.
#pragma once

#include <filesystem>

#include "platform/WifiPlatform.h"
#include "util/BoundedProcess.h"

namespace cosmo::platform {
using WifiCommandRunner   = std::function<util::BoundedProcessResult(
    const std::vector<std::string>&, std::chrono::steady_clock::time_point, const std::function<bool()>&)>;
using WifiInterfaceReader = std::function<std::vector<NetworkInterfaceState>()>;

std::shared_ptr<IWifiPlatform> MakeNetworkManagerWifiPlatform(
    WifiCommandRunner runner                = {},
    std::filesystem::path profile_directory = "/etc/NetworkManager/system-connections",
    WifiInterfaceReader interfaces          = ReadNetworkInterfaces);
}  // namespace cosmo::platform
