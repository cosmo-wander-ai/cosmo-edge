// NetworkConfigServiceImpl — Network Config Service Impl implementation.

#include "service/network/impl/NetworkConfigServiceImpl.h"

#include <sys/stat.h>

#include <algorithm>
#include <filesystem>
#include <sstream>
#include <string_view>

#include "platform/NetCardOp.h"
#include "platform/NetCardOpInternal.h"
#include "platform/WifiPlatform.h"
#include "service/detail/ServiceRegistry.h"
#include "service/network/NetworkMutation.h"
#include "service/system/IDeviceHardware.h"
#include "service/system/ISystemOperationService.h"
#include "util/Exception.h"
#include "util/Exec.h"
#include "util/JsonStructUtil.h"
#include "util/Log.h"
#include "util/PathUtil.h"
#include "util/RuntimeIsolation.h"
#include "util/SafeParse.h"
#include "util/TimingConstants.h"

#define DO_NETCARD_ALL

namespace cosmo::service {
namespace {
    constexpr const char* kWiredDnsFile = "/etc/systemd/network/10-netplan-eth0.network.d/90-cosmo-dns.conf";

    bool ConfigureWiredDns(const std::vector<std::string>& dns) {
#ifdef COSMO_NN_USE_RKNN_BACKEND
        if (std::string_view(COSMO_RKNN_TARGET_CHIP) == "rk3588")
            return platform::ApplyActiveNetworkManagerDns(dns);
#endif
        std::string config = "[Network]\nDNS=\n";
        for (const auto& address : dns) {
            if (!platform::internal::IsValidIpAddress(address)) {
                return false;
            }
            config += "DNS=" + address + "\n";
        }
        config += dns.empty() ? "[DHCPv4]\nUseDNS=yes\n" : "[DHCPv4]\nUseDNS=no\n";
        const bool existed = std::filesystem::exists(kWiredDnsFile);
        std::string previous;
        try {
            if (existed) {
                previous = platform::ReadPrivateFile(kWiredDnsFile);
            }
            platform::WritePrivateFile(kWiredDnsFile, config);
            if (chmod(kWiredDnsFile, 0644) != 0) {
                throw std::runtime_error("DNS file permissions failed");
            }
            std::string output;
            if (util::Exec({"networkctl", "reload"}, output) != 0 ||
                !platform::SetResolvedDns(platform::kNetworkMainEthName, dns)) {
                throw std::runtime_error("DNS application failed");
            }
            return true;
        } catch (...) {
            try {
                if (existed) {
                    platform::WritePrivateFile(kWiredDnsFile, previous);
                    chmod(kWiredDnsFile, 0644);
                } else {
                    std::filesystem::remove(kWiredDnsFile);
                }
                std::string output;
                util::Exec({"networkctl", "reload"}, output);
                util::Exec({"resolvectl", "revert", platform::kNetworkMainEthName}, output);
            } catch (...) {
            }
            return false;
        }
    }
}  // namespace

NetworkConfigServiceImpl::NetworkConfigServiceImpl() = default;

NetworkConfigServiceImpl::~NetworkConfigServiceImpl() {
    NetworkConfigServiceImpl::StopAsyncApply();
}

void NetworkConfigServiceImpl::StopAsyncApply() {
    std::lock_guard<std::mutex> lifecycle_lock(apply_lifecycle_mtx_);
    stop_async_apply_.store(true, std::memory_order_release);
    if (apply_thread_.joinable()) {
        apply_thread_.join();
    }
}

void NetworkConfigServiceImpl::GetMacs() {
    std::unique_lock<std::shared_mutex> lock(mtx_);
    if (mac_infos_.empty() || main_mac_.empty() || sub_mac_.empty()) {
        mac_infos_ = ServiceRegistry::Instance().Get<IDeviceHardware>().GetMacs();
        for (const auto& macInfo : mac_infos_) {
            if (macInfo.first == platform::kNetworkMainEthName) {
                main_mac_ = macInfo.second;
                continue;
            }
            if (macInfo.first == platform::kNetworkSubEthName) {
                sub_mac_ = macInfo.second;
                continue;
            }
        }
    }
}

bool NetworkConfigServiceImpl::SearchSetNewInfo(platform::NetCardInfo& netCard, const std::string& dns1,
                                                const std::string& dns2) {
    auto lease = NetworkMutationLease::TryAcquire();
    if (!lease) {
        return false;
    }
    NetWorkInfo networkInfoSearch;
    auto search_cfg_path =
        (std::filesystem::path(cosmo::path::GetCfgPath()) / conf_search_file_name_).string();
    if (!util::LoadStructFromJsonFile(search_cfg_path, networkInfoSearch)) {
        LOG_ERRO("Failed to load search network config from {}", search_cfg_path);
    }
    if (netCard.is_main) {
        networkInfoSearch.main = netCard;
    } else {
        networkInfoSearch.sub = netCard;
    }
    networkInfoSearch.dns1 = dns1;
    networkInfoSearch.dns2 = dns2;

    auto path = (std::filesystem::path(cosmo::path::GetCfgPath()) / conf_file_name_).string();
    if (!util::SaveStructToJsonFile(path, networkInfoSearch)) {
        LOG_ERRO("Failed to save search network config to {}", path);
    }

    return true;
}

void NetworkConfigServiceImpl::SetToDefault() {
    std::lock_guard<std::shared_mutex> lock(mtx_);
    net_card_info_.main.eth_name = platform::kNetworkMainEthName;
    net_card_info_.main.dhcp     = 0;
    net_card_info_.main.ip_addr  = "192.168.100.1";
    net_card_info_.main.net_mask = "255.255.255.0";

    net_card_info_.sub.eth_name = platform::kNetworkSubEthName;
    net_card_info_.sub.dhcp     = 0;
    net_card_info_.sub.ip_addr  = "192.168.1.18";
    net_card_info_.sub.net_mask = "255.255.255.0";

    net_card_info_.dns1 = "114.114.114.114";
    net_card_info_.dns2 = "";
}

void NetworkConfigServiceImpl::LoadCfg() {
    NetWorkInfo networkInfo;
    time_t cfg_time_point = 0;
    NetWorkInfo networkInfoSearch;
    time_t cfg_search_time_point = 0;

    auto main_cfg_path = (std::filesystem::path(cosmo::path::GetCfgPath()) / conf_file_name_).string();
    auto search_cfg_path =
        (std::filesystem::path(cosmo::path::GetCfgPath()) / conf_search_file_name_).string();
    auto ret = util::LoadStructFromJsonFile(main_cfg_path, networkInfo);
    if (ret) {
        cfg_time_point = util::GetFileModifyTime(main_cfg_path);
    }
    auto ret_search = util::LoadStructFromJsonFile(search_cfg_path, networkInfoSearch);
    if (ret_search) {
        cfg_search_time_point = util::GetFileModifyTime(search_cfg_path);
    }
    // Both failed, use default config
    if ((!ret) && (!ret_search)) {
        SetToDefault();
        if (platform::HasWirelessInterface()) {
            // Existing system networking remains authoritative on first launch.
            auto main = platform::GetIpInfo(platform::kNetworkMainEthName);
            auto sub  = platform::GetIpInfo(platform::kNetworkSubEthName);
            std::lock_guard<std::shared_mutex> lock(mtx_);
            if (!main.ip_addr.empty()) {
                net_card_info_.main = main;
            }
            if (!sub.ip_addr.empty()) {
                net_card_info_.sub = sub;
            }
            net_card_info_.dns1.clear();
            net_card_info_.dns2.clear();
        }

        auto path = (std::filesystem::path(cosmo::path::GetCfgPath()) / conf_file_name_).string();
        if (!util::SaveStructToJsonFile(path, net_card_info_)) {
            LOG_ERRO("Failed to save default network config to {}", path);
        }
        LOG_INFO("{}", "NetworkCfg Load Failed. Use Default, Maybe First Start.");
        return;
    }

    // Both succeeded
    if ((ret) && (ret_search)) {
        // Normal case after LAN search
        if (cfg_search_time_point > cfg_time_point) {
            // LAN search config is newer; adopt it and update config file
            net_card_info_ = networkInfoSearch;

            auto path = (std::filesystem::path(cosmo::path::GetCfgPath()) / conf_file_name_).string();
            if (!util::SaveStructToJsonFile(path, net_card_info_)) {
                LOG_ERRO("Failed to save updated network config to {}", path);
            }
            LOG_INFO("{}", "NetworkCfg Search Cfg Updated. Network Info Update.");
            return;
        } else {
            net_card_info_ = networkInfo;
            return;
        }
    }

    // Only LAN config loaded successfully — should be impossible; indicates a problem
    if (ret_search) {
        net_card_info_ = networkInfoSearch;

        auto path = (std::filesystem::path(cosmo::path::GetCfgPath()) / conf_file_name_).string();
        if (!util::SaveStructToJsonFile(path, net_card_info_)) {
            LOG_ERRO("Failed to save search-only network config to {}", path);
        }
        LOG_WARN("{}", "NetworkCfg Search Cfg Only [[[ATTENTION]]]. Network Info Update.");
        return;
    }

    // Only local config loaded successfully; use local config
    net_card_info_ = networkInfo;
    return;
}

std::vector<std::string> NetworkConfigServiceImpl::GetCfgDns() {
    std::vector<std::string> dnss;
    std::shared_lock<std::shared_mutex> lock(mtx_);
    if (!net_card_info_.dns1.empty()) {
        dnss.push_back(net_card_info_.dns1);
    }
    if (!net_card_info_.dns2.empty()) {
        dnss.push_back(net_card_info_.dns2);
    }
    return dnss;
}

platform::NetCardInfo NetworkConfigServiceImpl::GetCardInfo(bool main) {
    std::shared_lock<std::shared_mutex> lock(mtx_);
    if (main) {
        auto info    = net_card_info_.main;
        info.is_main = true;
        if (!net_card_info_.dns1.empty()) {
            info.dnss.push_back(net_card_info_.dns1);
        }
        if (!net_card_info_.dns2.empty()) {
            info.dnss.push_back(net_card_info_.dns2);
        }
        return info;
    } else {
        return net_card_info_.sub;
    }
}

platform::NetCardInfo NetworkConfigServiceImpl::GetCardRealInfo(bool main) {
    GetMacs();
    std::shared_lock<std::shared_mutex> lock(mtx_);
    auto eth_name = platform::kNetworkMainEthName;
    if (!main) {
        eth_name = platform::kNetworkSubEthName;
    }
    auto real_info    = platform::GetIpInfo(eth_name);
    real_info.is_main = main;
    if (main) {
        real_info.mac      = main_mac_;
        real_info.eth_name = platform::kNetworkMainEthName;
        auto info          = net_card_info_.main;
        if (real_info.ip_addr.empty()) {
            real_info.ip_addr  = info.ip_addr;
            real_info.net_mask = info.net_mask;
            real_info.gateway  = info.gateway;
        }
        real_info.dhcp = info.dhcp;
    } else {
        real_info.mac      = sub_mac_;
        real_info.eth_name = platform::kNetworkSubEthName;
        auto info          = net_card_info_.sub;
        if (real_info.ip_addr.empty()) {
            real_info.ip_addr  = info.ip_addr;
            real_info.net_mask = info.net_mask;
        }
        real_info.dhcp = info.dhcp;
    }
    return real_info;
}

std::vector<platform::NetCardInfo> NetworkConfigServiceImpl::GetCardRealInfos() {
    std::vector<platform::NetCardInfo> infos;
    infos.push_back(GetCardRealInfo(true));
    infos.push_back(GetCardRealInfo(false));
    return infos;
}

void NetworkConfigServiceImpl::UpdateNetCardCfg(const platform::NetCardInfo& info) {
    std::lock_guard<std::shared_mutex> lock(mtx_);
    if (info.is_main) {
        net_card_info_.main.dhcp     = info.dhcp;
        net_card_info_.main.ip_addr  = info.ip_addr;
        net_card_info_.main.net_mask = info.net_mask;
        net_card_info_.main.gateway  = info.gateway;
    } else {
        net_card_info_.sub.dhcp     = info.dhcp;
        net_card_info_.sub.ip_addr  = info.ip_addr;
        net_card_info_.sub.net_mask = info.net_mask;
        net_card_info_.sub.gateway  = info.gateway;
    }

    auto path = (std::filesystem::path(cosmo::path::GetCfgPath()) / conf_file_name_).string();
    if (!util::SaveStructToJsonFile(path, net_card_info_)) {
        LOG_ERRO("Failed to save network card config to {}", path);
    }
}

bool NetworkConfigServiceImpl::UpdateNetDnsCfg(std::vector<std::string> dnss) {
    std::lock_guard<std::shared_mutex> lock(mtx_);
    const auto previous = net_card_info_;
    if (dnss.empty()) {
        net_card_info_.dns1 = "";
        net_card_info_.dns2 = "";
    } else if (dnss.size() == 1) {
        net_card_info_.dns1 = dnss.at(0);
        net_card_info_.dns2 = "";
    } else {
        net_card_info_.dns1 = dnss.at(0);
        net_card_info_.dns2 = dnss.at(1);
    }

    auto path = (std::filesystem::path(cosmo::path::GetCfgPath()) / conf_file_name_).string();
    if (!util::SaveStructToJsonFile(path, net_card_info_)) {
        LOG_ERRO("Failed to save DNS config to {}", path);
        net_card_info_ = previous;
        return false;
    }
    return true;
}

bool NetworkConfigServiceImpl::SetCardInfo(const platform::NetCardInfo& info) {
    if (runtime::IsIsolatedRuntime()) {
        return false;
    }
    auto lease = NetworkMutationLease::TryAcquire();
    return lease && ApplyCardInfo(info);
}

bool NetworkConfigServiceImpl::ApplyCardInfo(const platform::NetCardInfo& info) {
    int ret_code = 1;
#ifdef DO_NETCARD_ALL
    LOG_INFO("Set {}/{} ", info.eth_name, info.ip_addr);
    UpdateNetCardCfg(info);
    ret_code = platform::DoNetCards(GetCardInfo(true), GetCardInfo(false));
    LOG_INFO("Set NetCards After Config Update Ret {}", ret_code);
#else
    auto effect_info = info;
    {
        std::shared_lock<std::shared_mutex> lock(mtx_);
        if (effect_info.is_main) {
            effect_info.is_dhcp_change = (net_card_info_.main.dhcp != effect_info.dhcp);
        } else {
            effect_info.is_dhcp_change = (net_card_info_.sub.dhcp != effect_info.dhcp);
        }
    }
    const platform::NetCardOpResult res = platform::DoNetCard(effect_info);
    ret_code                            = static_cast<int>(res.error_code);
    auto ret_string                     = res.result_data;
    LOG_INFO("Set {}/{} Get Ret {}:{}", info.eth_name, info.ip_addr, ret_code, ret_string);
#endif
    if (0 == ret_code) {
        UpdateNetCardCfg(info);
        return true;
    }
    if (1 == ret_code) {
        return true;
    }
    return false;
}

void NetworkConfigServiceImpl::ApplyCardInfoAsync(const platform::NetCardInfo& info) {
    if (runtime::IsIsolatedRuntime()) {
        return;
    }
    auto lease = NetworkMutationLease::TryAcquire();
    if (!lease) {
        throw util::ErrorMessage(util::ErrorEnum::Failed, "Network configuration is in progress");
    }
    std::lock_guard<std::mutex> lifecycle_lock(apply_lifecycle_mtx_);
    if (stop_async_apply_.load(std::memory_order_acquire)) {
        LOG_WARN("{}", "Reject async network configuration while service is stopping");
        return;
    }
    if (apply_thread_.joinable()) {
        apply_thread_.join();
    }
    apply_thread_ = std::thread([this, info, lease = std::move(lease)]() {
        std::this_thread::sleep_for(timing::kOneSecondInterval);
        if (stop_async_apply_.load(std::memory_order_acquire)) {
            return;
        }
        if (ApplyCardInfo(info)) {
            if (stop_async_apply_.load(std::memory_order_acquire)) {
                return;
            }
            ServiceRegistry::Instance().Get<ISystemOperationService>().RebootDevice("Interface Reboot");
        } else {
            LOG_ERRO("Set netcard {} failed, skip interface reboot", info.eth_name);
        }
    });
}

bool NetworkConfigServiceImpl::SetDnss(std::vector<std::string> dnss) {
    if (runtime::IsIsolatedRuntime()) {
        return false;
    }
    auto lease = NetworkMutationLease::TryAcquire();
    if (!lease) {
        throw util::ErrorMessage(util::ErrorEnum::Failed, "Network configuration is in progress");
    }
    const auto previous = GetCfgDns();
#ifdef COSMO_NN_USE_RKNN_BACKEND
    if (std::string_view(COSMO_RKNN_TARGET_CHIP) == "rk3588") {
        if (!UpdateNetDnsCfg(dnss))
            return false;
        if (platform::ApplyActiveNetworkManagerDns(dnss))
            return true;
        if (!UpdateNetDnsCfg(previous))
            LOG_ERRO("{}", "Failed to restore the saved wired DNS configuration");
        return false;
    }
#endif
    if (platform::HasWirelessInterface()) {
        if (!ConfigureWiredDns(dnss)) {
            return false;
        }
    } else {
        platform::DnsEffect(dnss);
    }
    if (!UpdateNetDnsCfg(dnss)) {
        if (platform::HasWirelessInterface()) {
            ConfigureWiredDns(previous);
        }
        return false;
    }
    return true;
}

void NetworkConfigServiceImpl::Init() {
    if (runtime::IsIsolatedRuntime()) {
        return;
    }
    GetMacs();
#ifdef SOPHON_SHARED_NETWORK
    LOG_INFO("{}", "SOPHON_SHARED_NETWORK enabled, skip local network configuration.");
    return;
#endif
    LoadCfg();
    if (platform::HasWirelessInterface()) {
        // Keep the live wired connection while Wi-Fi is managed separately.
        const auto dns = GetCfgDns();
        if (!dns.empty() && !ConfigureWiredDns(dns)) {
            LOG_ERRO("{}", "Failed to apply wired DNS");
        }
        return;
    }
    platform::DnsEffect(GetCfgDns());
    int ret_code = 0;

#ifdef DO_NETCARD_ALL
    ret_code = DoNetCards(GetCardInfo(true), GetCardInfo(false));
    LOG_INFO("Network Init DoNetCards Ret {}", ret_code);
#else
    auto res_main = platform::DoNetCard(GetCardInfo(true));
    ret_code      = static_cast<int>(res_main.error_code);
    auto res_sub  = platform::DoNetCard(GetCardInfo(false));
    ret_code      = static_cast<int>(res_sub.error_code);
#endif
}

std::vector<NetCardView> NetworkConfigServiceImpl::GetNetCards() {
    auto cards = GetCardRealInfos();
    std::vector<NetCardView> result;
    result.reserve(cards.size());
    for (auto& card : cards) {
        NetCardView view;
        view.isMain  = card.is_main;
        view.dhcp    = (card.dhcp != 0);
        view.ethName = card.eth_name;
        view.ipAddr  = card.ip_addr;
        view.netMask = card.net_mask;
        view.gateway = card.gateway;
        result.push_back(std::move(view));
    }
    return result;
}

std::string NetworkConfigServiceImpl::GetHostIpAddress() {
    return platform::CurrentHostAddress();
}

INetworkConfig::PingQualityResult NetworkConfigServiceImpl::ProbeNetworkQuality(const std::string& ip,
                                                                                int packet_size) {
    PingQualityResult result{};

    if (!util::IsHostnameSafe(ip)) {
        LOG_ERRO("Invalid IP/hostname: {}", ip);
        return result;
    }

    constexpr int kPingCount = 4;
    std::vector<std::string> argv{
        "ping", ip, "-c", std::to_string(kPingCount), "-s", std::to_string(packet_size)};
    LOG_INFO("ping {} -c {} -s {}", ip, kPingCount, packet_size);

    std::vector<std::string> lines;
    if (util::Exec(argv, lines, true) != 0) {
        LOG_ERRO("ping {} -c {} -s {} exec failed", ip, kPingCount, packet_size);
        return result;
    }

    const std::string key{"time="};
    int received   = 0;
    float total_ms = 0.0f;

    for (const auto& line : lines) {
        size_t pos = line.find(key);
        LOG_INFO("{} ", line);
        if (pos < line.length()) {
            std::istringstream iss(line.substr(pos + key.size()));
            std::string latency_str;
            iss >> latency_str;
            received += 1;
            total_ms += util::ParseFloat(latency_str);
        }
    }

    LOG_INFO("Receive {} Packets Cost {} ms", received, total_ms);
    if (received > 0 && received <= kPingCount) {
        result.lost_rate       = 100.0f * static_cast<float>(kPingCount - received) / kPingCount;
        result.average_latency = total_ms / static_cast<float>(received);
        result.success         = true;
    }

    return result;
}

bool NetworkConfigServiceImpl::IsIpAccessible(const std::string& ip) {
    if (!util::IsHostnameSafe(ip)) {
        LOG_ERRO("Invalid IP/hostname: {}", ip);
        return false;
    }

    auto latency = util::PingLatency(ip);
    if (latency.empty()) {
        LOG_ERRO("PingLatency failed for IP: {}", ip);
        return false;
    }

    LOG_INFO("PingLatency for {} = {}", ip, latency);
    return true;
}

}  // namespace cosmo::service

#include <nlohmann/json.hpp>

#include "util/LimitedTypeJson.h"

// Auto-generated JSON serialization
namespace cosmo::service {
void from_json(const nlohmann::json& j, NetWorkInfo& v) {
    if (j.contains("main") && !j["main"].is_null())
        j.at("main").get_to(v.main);
    if (j.contains("sub") && !j["sub"].is_null())
        j.at("sub").get_to(v.sub);
    if (j.contains("dns1") && !j["dns1"].is_null())
        j.at("dns1").get_to(v.dns1);
    if (j.contains("dns2") && !j["dns2"].is_null())
        j.at("dns2").get_to(v.dns2);
}

void to_json(nlohmann::json& j, const NetWorkInfo& v) {
    j["main"] = v.main;
    j["sub"]  = v.sub;
    j["dns1"] = v.dns1;
    j["dns2"] = v.dns2;
}

}  // namespace cosmo::service
