// Internal NetworkManager workflow. The runner executes argv without a shell.
#pragma once
#include <algorithm>
#include <chrono>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

#include "util/UuidUtil.h"

namespace cosmo::platform {
struct NetCardInfo;
}
namespace cosmo::platform::internal {
bool ApplyNetworkManagerCard(const NetCardInfo& info);
class NetworkManagerConfig {
public:
    using Runner = std::function<int(const std::vector<std::string>&, std::string&)>;
    explicit NetworkManagerConfig(Runner runner) : runner_(std::move(runner)) {}

    // NetCardOp validates inputs before changing persistent settings.
    bool Apply(const std::string& interface, bool dhcp, const std::string& address,
               const std::string& gateway, const std::string& dns, bool main) {
        // Startup and interactive updates can overlap. Keep selection and creation together.
        static std::mutex apply_mutex;
        std::lock_guard<std::mutex> lock(apply_mutex);
        std::string uuid;
        bool adopt_legacy = false;
        if (main) {
            if (!FindProfile(interface, uuid))
                return false;
        } else if (!FindLanProfile(interface, uuid, adopt_legacy)) {
            return false;
        }

        const std::vector<std::pair<std::string, std::string>> settings = {
            {"connection.autoconnect", "yes"},
            {"ipv4.method", dhcp ? "auto" : "manual"},
            {"ipv4.addresses", dhcp ? "" : address},
            {"ipv4.gateway", dhcp ? "" : gateway},
            {"ipv4.dns", dns},
            {"ipv4.ignore-auto-dns", dns.empty() ? "no" : "yes"},
            {"ipv4.never-default", main ? "no" : "yes"}};
        std::vector<std::string> modify{"connection", "modify", "uuid", uuid};
        if (adopt_legacy) {
            // Pin the selected LAN profile for subsequent boots without changing its UUID.
            modify.insert(modify.end(), {"connection.id", "cosmo-" + interface});
        }
        std::string fields, expected;
        for (const auto& [key, value] : settings) {
            modify.insert(modify.end(), {key, value});
            if (!fields.empty()) {
                fields += ",";
                expected += "\n";
            }
            fields += key;
            expected += value;
        }
        if (!main && !adopt_legacy) {
            if (!Run({"--escape", "no", "-g", fields, "connection", "show", "uuid", uuid}))
                return false;
            if (output_ == expected) {
                std::string active;
                if (!ActiveProfile(interface, active))
                    return false;
                if (active != uuid)
                    return Run({"connection", "up", "uuid", uuid, "ifname", interface});
                // An active profile may still have lost its runtime IPv4 address.
                if (!Run({"-g", "IP4.ADDRESS", "device", "show", interface}))
                    return false;
                if (dhcp ? !output_.empty() : output_ == address)
                    return true;
                return Activate(interface, uuid);
            }
        }
        if (!Run(modify))
            return false;
        return Activate(interface, uuid);
    }
    bool SetDns(const std::string& interface, const std::string& dns) {
        std::string uuid;
        if (!ActiveProfile(interface, uuid) || uuid.empty())
            return false;
        if (!ModifyDns(uuid, dns, dns.empty() ? "no" : "yes"))
            return false;
        return Activate(interface, uuid);
    }
    bool SetActiveDns(const std::string& interface, const std::string& dns) {
        std::string uuid;
        if (!ActiveProfile(interface, uuid) || uuid.empty() ||
            !Run({"-g", "ipv4.dns", "connection", "show", "uuid", uuid}))
            return false;
        const auto previous_dns = output_;
        if (!Run({"-g", "ipv4.ignore-auto-dns", "connection", "show", "uuid", uuid}))
            return false;
        const auto previous_mode = output_;
        const std::string mode   = dns.empty() ? "no" : "yes";
        if (previous_dns == dns && previous_mode == mode)
            return true;
        if (!ModifyDns(uuid, dns, mode))
            return false;
        if (Run({"device", "reapply", interface}))
            return true;

        const auto error = output_;
        // Reapply in place. Bringing the wired connection down would interrupt device maintenance.
        if (ModifyDns(uuid, previous_dns, previous_mode) && Run({"device", "reapply", interface}))
            output_ = error;
        return false;
    }
    bool IsDhcp(const std::string& interface) {
        std::string uuid;
        return ActiveProfile(interface, uuid) && !uuid.empty() &&
               Run({"-g", "ipv4.method", "connection", "show", "uuid", uuid}) && output_ == "auto";
    }
    const std::string& Error() const {
        return output_;
    }

private:
    bool ModifyDns(const std::string& uuid, const std::string& dns, const std::string& mode) {
        return Run({"connection", "modify", "uuid", uuid, "ipv4.dns", dns, "ipv4.ignore-auto-dns", mode});
    }
    bool Run(const std::vector<std::string>& arguments) {
        std::vector<std::string> argv{"env", "LC_ALL=C", "nmcli", "--wait", "15"};
        argv.insert(argv.end(), arguments.begin(), arguments.end());
        output_.clear();
        const auto result = runner_(argv, output_);
        const auto end    = output_.find_last_not_of("\r\n");
        output_.erase(end == std::string::npos ? 0 : end + 1);
        return result == 0;
    }
    bool ActiveProfile(const std::string& interface, std::string& uuid) {
        if (!Run({"-g", "GENERAL.CON-UUID", "device", "show", interface}))
            return false;
        uuid = output_ == "--" ? "" : output_;
        return true;
    }
    // A generated active connection can have a UUID but no persistent settings file.
    // Modifying it would save a fresh copy on every boot.
    bool FindLanProfile(const std::string& interface, std::string& uuid, bool& adopt_legacy) {
        std::string active;
        const std::string fields = "UUID,TYPE,NAME,FILENAME";
        for (int attempt = 0;; ++attempt) {
            if (ActiveProfile(interface, active) && Run({"-t", "-f", fields, "connection", "show"}))
                break;
            if (attempt == 2)
                return false;
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        const std::string managed = "cosmo-" + interface;
        struct Candidate {
            int priority;
            std::string uuid;
            bool legacy;
        };
        std::vector<Candidate> candidates;
        std::istringstream profiles(output_);
        for (std::string row; std::getline(profiles, row);) {
            // nmcli escapes colons inside values. A literal ":/" introduces the absolute filename.
            const auto file = row.rfind(":/etc/NetworkManager/system-connections/");
            const auto type = row.find(':');
            if (file == std::string::npos || type == std::string::npos)
                continue;
            const auto name = row.find(':', type + 1);
            if (name == std::string::npos || name >= file ||
                row.substr(type + 1, name - type - 1) != "802-3-ethernet")
                continue;
            const auto id    = row.substr(0, type);
            const auto label = row.substr(name + 1, file - name - 1);
            int priority     = 3;
            if (label == managed)
                priority = 0;
            else if (id == active)
                priority = 1;
            else if (label == interface)
                priority = 2;
            candidates.push_back({priority, id, label == interface});
        }
        std::sort(candidates.begin(), candidates.end(), [](const Candidate& a, const Candidate& b) {
            return std::tie(a.priority, a.uuid) < std::tie(b.priority, b.uuid);
        });
        for (const auto& candidate : candidates) {
            if (!Run({"-g", "connection.interface-name", "connection", "show", "uuid", candidate.uuid}))
                return false;
            // An unbound profile can be used by the WAN as well. Only adopt LAN-owned settings.
            if (output_ != interface)
                continue;
            uuid         = candidate.uuid;
            adopt_legacy = candidate.legacy;
            return true;
        }

        uuid = cosmo::util::GenerateUUID();
        return Run({"connection", "add", "type", "ethernet", "ifname", interface, "con-name", managed,
                    "connection.uuid", uuid, "connection.autoconnect", "no"});
    }
    bool FindProfile(const std::string& interface, std::string& uuid) {
        if (!ActiveProfile(interface, uuid))
            return false;
        if (!uuid.empty())
            return true;
        const auto name = "cosmo-" + interface;
        if (!Run({"-g", "connection.uuid", "connection", "show", "id", name})) {
            // Do not activate a DHCP profile before setting the desired IP.
            if (!Run({"connection", "add", "type", "ethernet", "ifname", interface, "con-name", name,
                      "connection.autoconnect", "no"}) ||
                !Run({"-g", "connection.uuid", "connection", "show", "id", name}))
                return false;
        }
        uuid = output_;
        return !uuid.empty();
    }
    bool Activate(const std::string& interface, const std::string& uuid) {
        std::string active;
        if (ActiveProfile(interface, active) && active == uuid && Run({"device", "reapply", interface}))
            return true;
        return Run({"connection", "up", "uuid", uuid, "ifname", interface});
    }
    Runner runner_;
    std::string output_;
};
}  // namespace cosmo::platform::internal
