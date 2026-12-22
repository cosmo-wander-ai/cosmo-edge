#include "platform/WifiNetworkManager.h"

#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace cosmo::platform {
namespace {
    using Json = nlohmann::json;
    using namespace std::chrono_literals;
    constexpr const char* kNm          = "org.freedesktop.NetworkManager";
    constexpr const char* kWireless    = "org.freedesktop.NetworkManager.Device.Wireless";
    constexpr const char* kAccessPoint = "org.freedesktop.NetworkManager.AccessPoint";
    constexpr const char* kProfiles    = "/etc/NetworkManager/system-connections";
    constexpr auto kCommandTimeout     = 3s;

    using CommandResult = util::BoundedProcessResult;

    bool Succeeded(const CommandResult& result) {
        return result.failure.empty() && result.exitCode == 0;
    }

    std::vector<std::string> Lines(const std::string& text) {
        std::istringstream stream(text);
        std::vector<std::string> result;
        std::string line;
        while (std::getline(stream, line))
            result.push_back(std::move(line));
        return result;
    }

    int Number(std::string_view value, int fallback) {
        int number;
        const auto parsed = std::from_chars(value.data(), value.data() + value.size(), number);
        return parsed.ec == std::errc{} ? number : fallback;
    }

    bool IsHex(char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
    }

    bool IsUuid(std::string_view value) {
        if (value.size() != 36)
            return false;
        for (size_t i = 0; i < value.size(); ++i) {
            const bool dash = i == 8 || i == 13 || i == 18 || i == 23;
            if (dash ? value[i] != '-' : !IsHex(value[i]))
                return false;
        }
        return true;
    }

    std::string NewUuid() {
        std::ifstream source("/proc/sys/kernel/random/uuid");
        std::string uuid;
        if (!(source >> uuid) || !IsUuid(uuid))
            throw std::runtime_error("saveFailed");
        return uuid;
    }

    bool IsObjectPath(std::string_view value, std::string_view prefix) {
        if (value.substr(0, prefix.size()) != prefix || value.size() == prefix.size())
            return false;
        value.remove_prefix(prefix.size());
        return std::all_of(value.begin(), value.end(), [](char c) { return c >= '0' && c <= '9'; });
    }

    bool Denied(const std::string& text) {
        return text.find("not authorized") != std::string::npos ||
               text.find("Not authorized") != std::string::npos ||
               text.find("Permission denied") != std::string::npos ||
               text.find("permission denied") != std::string::npos ||
               text.find("Access denied") != std::string::npos ||
               text.find("Insufficient privileges") != std::string::npos;
    }

    std::string Checked(CommandResult result, const char* error) {
        if (!Succeeded(result))
            throw std::runtime_error(Denied(result.error) ? "permissionDenied" : error);
        const auto end = result.output.find_last_not_of("\r\n");
        result.output.erase(end == std::string::npos ? 0 : end + 1);
        return std::move(result.output);
    }

    struct AccessPoint {
        std::string bssid;
        std::string ssid;
        int frequency{0};
        int signal{0};
        bool has_signal{false};
        bool privacy{false};
        bool wpa{false};
        bool rsn{false};
        bool psk{false};
        bool sae{false};
        bool enterprise{false};

        const char* Security() const {
            if (psk)
                return "wpa2";
            if (sae)
                return "wpa3";
            if (enterprise)
                return "enterprise";
            return privacy || wpa || rsn ? "unsupported" : "open";
        }
        void Append(Json& points) const {
            if (!bssid.empty() && frequency > 0 && has_signal && ssid.size() <= 32)
                points.push_back({{"bssid", bssid},
                                  {"ssid", ssid},
                                  {"frequency", frequency},
                                  {"signal", signal},
                                  {"security", Security()}});
        }
    };

    Json ParseIwScan(const std::string& text) {
        auto points = Json::array();
        AccessPoint point;
        bool rsn_section = false;
        for (const auto& raw : Lines(text)) {
            if (raw.rfind("BSS ", 0) == 0 && raw.size() >= 21) {
                point.Append(points);
                point       = {};
                point.bssid = raw.substr(4, 17);
                rsn_section = false;
                continue;
            }
            const auto first = raw.find_first_not_of(" \t");
            if (first == std::string::npos)
                continue;
            const auto line = raw.substr(first);
            if (first == 1)
                rsn_section = line.rfind("RSN:", 0) == 0;
            if (line.rfind("SSID: ", 0) == 0) {
                point.ssid = DecodeWifiSsid(line.substr(6));
            } else if (line.rfind("freq: ", 0) == 0) {
                point.frequency = Number(std::string_view(line).substr(6), 0);
            } else if (line.rfind("signal: ", 0) == 0) {
                std::istringstream signal(line.substr(8));
                double dbm;
                if (signal >> dbm && dbm >= -200 && dbm <= 100) {
                    point.signal     = static_cast<int>(std::lround(dbm));
                    point.has_signal = true;
                }
            } else if (line.rfind("capability: ", 0) == 0) {
                point.privacy = line.find(" Privacy") != std::string::npos;
            } else if (line.rfind("WPA:", 0) == 0) {
                point.wpa = true;
            } else if (line.rfind("RSN:", 0) == 0) {
                point.rsn = true;
            } else if (line.rfind("* Authentication suites:", 0) == 0) {
                point.enterprise = point.enterprise || line.find("802.1X") != std::string::npos;
                if (rsn_section) {
                    point.psk = point.psk || line.find("PSK") != std::string::npos;
                    point.sae = point.sae || line.find("SAE") != std::string::npos;
                }
            }
        }
        point.Append(points);
        return StrongestWifiScanResults(std::move(points));
    }

    enum class DeviceState {
        kUnmanaged   = 10,
        kUnavailable = 20,
        kPreparing   = 40,
        kIpConfig    = 70,
        kActivated   = 100
    };
    struct DeviceStatus {
        DeviceState state;
        std::string active_uuid;
        std::string dbus_path;
    };

    struct ConnectionPriority {
        int route{600};
        int dns{200};
    };

    void PreferWired(int wired_priority, int& wifi_priority, const char* error) {
        if (wired_priority == std::numeric_limits<int>::max())
            throw std::runtime_error(error);
        wifi_priority = std::max(wifi_priority, wired_priority + 1);
    }

    std::string Keyfile(const std::string& name, const std::string& uuid, const Json& settings,
                        ConnectionPriority priority) {
        const auto psk = settings.at("psk").get<std::string>();
        if (psk.size() != 64 || !std::all_of(psk.begin(), psk.end(), IsHex))
            throw std::runtime_error("invalidPassword");
        std::ostringstream data;
        data << "[connection]\nid=cosmo-wifi-" << uuid << "\nuuid=" << uuid
             << "\ntype=wifi\ninterface-name=" << name << "\nautoconnect=false\nautoconnect-priority=100\n"
             << "\n[wifi]\nmode=infrastructure\nhidden=" << (settings.at("hidden") == true ? "true" : "false")
             << "\nssid=";
        // Byte-list form in NetworkManager keyfiles preserves delimiters and non-ASCII SSIDs.
        for (unsigned char octet : settings.at("ssid").get<std::string>())
            data << static_cast<unsigned>(octet) << ';';
        data << "\n\n[wifi-security]\nkey-mgmt=wpa-psk\nproto=rsn;\npsk=" << psk << "\n\n[ipv4]\n";
        if (settings.at("dhcp") == true) {
            data << "method=auto\n";
        } else {
            data << "method=manual\naddress1=" << settings.at("ipAddr").get<std::string>() << '/'
                 << WifiIpv4Prefix(settings.at("netMask").get<std::string>()) << "\n";
            const auto gateway = settings.at("gateway").get<std::string>();
            if (!gateway.empty())
                data << "gateway=" << gateway << "\n";
            // Use the shared ARP check after association, so a duplicate IP has a distinct result.
            data << "dad-timeout=0\n";
        }
        if (settings.at("autoDns") == false) {
            data << "ignore-auto-dns=true\ndns=";
            for (const auto& dns : settings.at("dns"))
                data << dns.get<std::string>() << ';';
            data << '\n';
        }
        data << "route-metric=" << priority.route << "\ndns-priority=" << priority.dns
             << "\nmay-fail=false\n\n[ipv6]\nmethod=disabled\n";
        return data.str();
    }

    class NetworkManagerWifi final : public IWifiPlatform {
    public:
        NetworkManagerWifi(WifiCommandRunner runner, std::filesystem::path profile_directory,
                           WifiInterfaceReader interfaces)
            : runner_(std::move(runner)),
              profile_directory_(std::move(profile_directory)),
              interfaces_(std::move(interfaces)) {}

        bool IsSupported() const override {
            return true;
        }
        std::vector<NetworkInterfaceState> Interfaces() override {
            return interfaces_();
        }
        std::string SelectInterface() override {
            std::vector<std::string> candidates;
            for (const auto& info : Interfaces())
                if (info.type == "wifi" && info.interface_name.rfind("p2p-", 0) != 0)
                    candidates.push_back(info.interface_name);
            if (candidates.empty())
                return {};
            std::sort(candidates.begin(), candidates.end());
            const auto result = Nm({"-t", "-e", "no", "-f", "DEVICE,TYPE,STATE", "device", "status"});
            if (Succeeded(result)) {
                const auto devices = Lines(result.output);
                std::string fallback;
                for (const auto& name : candidates) {
                    const auto prefix = name + ":";
                    const auto device = std::find_if(devices.begin(), devices.end(), [&](const auto& line) {
                        return line.rfind(prefix, 0) == 0;
                    });
                    if (device != devices.end() && device->rfind(prefix + "wifi:", 0) != 0)
                        continue;
                    if (device != devices.end() && *device != prefix + "wifi:unmanaged")
                        return name;
                    if (fallback.empty())
                        fallback = name;
                }
                return fallback;
            }
            // Keep the hardware visible when the daemon cannot manage it.
            return candidates.front();
        }
        void Prepare(const std::string&) override {}

        Json Snapshot(const std::string& name, const Json& confirmed, WifiChange change) override {
            if (change == WifiChange::kBaseline)
                return Json::object();
            const auto device   = ReadyDevice(name);
            const auto previous = confirmed.value("profileUuid", std::string{});
            Json profile        = nullptr;
            if (!previous.empty()) {
                RegisteredProfile(previous, "loadFailed");
                if (HasProfileFile(previous))
                    profile = ReadPrivateFile(ProfilePath(previous).string());
            }
            const auto candidate = change == WifiChange::kConnect ? NewUuid() : std::string{};
            return {{"activeUuid", device.active_uuid},
                    {"previousUuid", previous},
                    {"previousProfile", profile},
                    {"candidateUuid", candidate}};
        }

        WifiLinkStatus LinkStatus(const std::string& name) override {
            return Link(ReadyDevice(name));
        }

        WifiLinkStatus ConnectionStatus(const std::string& name, const Json& settings,
                                        const WifiOperationWait& wait) override {
            const auto device = Device(name);
            if (device.active_uuid != settings.at("profileUuid")) {
                wait.Pause();
                return {WifiLinkState::kConnecting, {}, {}};
            }
            auto link = Link(device);
            if (link.state == WifiLinkState::kAssociated) {
                const auto addresses =
                    Checked(Nm({"-g", "IP4.ADDRESS", "device", "show", name}), "addressConfigFailed");
                const auto prefix = addresses.find('/');
                if (prefix == std::string::npos)
                    link.state = WifiLinkState::kAddressing;
                else
                    link.ip_addr = addresses.substr(0, prefix);
            }
            if (link.state != WifiLinkState::kAssociated)
                wait.Pause();
            return link;
        }

        Json Scan(const std::string& name, const WifiOperationWait& wait) override {
            const auto device = ReadyDevice(name);
            while (wait.Active()) {
                const auto before  = LastScan(device.dbus_path, wait);
                const auto request = Nm({"device", "wifi", "rescan", "ifname", name}, wait.Remaining());
                if (Succeeded(request)) {
                    while (wait.Active()) {
                        if (LastScan(device.dbus_path, wait) > before) {
                            if (!wait.Active())
                                break;
                            const auto dump = Run({"iw", "dev", name, "scan", "dump"}, wait.Remaining());
                            if (wait.Active())
                                return ParseIwScan(Checked(dump, "scanFailed"));
                            break;
                        }
                        wait.Pause();
                    }
                    break;
                }
                if (wait.Active() && request.error.find("Scanning not allowed") == std::string::npos)
                    Checked(request, "scanFailed");
                wait.Pause();
            }
            throw std::runtime_error(wait.stopped ? "interrupted" : "scanTimeout");
        }

        void Apply(const std::string& name, Json& settings, const Json& snapshot,
                   const WifiOperationWait& wait) override {
            CheckInterface(name);
            const auto uuid = snapshot.at("candidateUuid").get<std::string>();
            if (RegisteredProfile(uuid, "saveFailed") || HasProfileFile(uuid))
                throw std::runtime_error("saveFailed");
            WritePrivateFile(ProfilePath(uuid).string(), Keyfile(name, uuid, settings, WifiPriority()));
            LoadProfile(uuid, "authenticationConfigFailed");
            ActivateTrial(name, uuid, wait);
            settings["profileUuid"] = uuid;
        }

        void Restore(const std::string& name, const Json& snapshot) override {
            const auto original  = snapshot.at("activeUuid").get<std::string>();
            const auto previous  = snapshot.at("previousUuid").get<std::string>();
            const auto candidate = snapshot.at("candidateUuid").get<std::string>();
            const auto file      = snapshot.at("previousProfile");
            if ((!original.empty() && !IsUuid(original)) || (!previous.empty() && !IsUuid(previous)) ||
                (!candidate.empty() && !IsUuid(candidate)))
                throw std::runtime_error("rollbackFailed");
            if (!candidate.empty())
                DeleteProfile(candidate, "rollbackFailed");
            if (!file.is_null()) {
                const auto saved      = file.get<std::string>();
                const bool registered = RegisteredProfile(previous, "rollbackFailed");
                const auto path       = ProfilePath(previous).string();
                const bool changed    = !HasProfileFile(previous) || ReadPrivateFile(path) != saved;
                if (changed)
                    WritePrivateFile(path, saved);
                if (changed || !registered)
                    LoadProfile(previous, "rollbackFailed");
            }
            const auto active = Device(name).active_uuid;
            if (!original.empty() && original != active)
                Checked(Nm({"--wait", "20", "connection", "up", "uuid", original, "ifname", name}, 22s),
                        "rollbackFailed");
            else if (original.empty() && !previous.empty() && active == previous)
                Down(previous);
        }

        void Commit(const std::string& name, const Json& settings, bool auto_connect) override {
            const auto uuid = settings.at("profileUuid").get<std::string>();
            if (!RegisteredProfile(uuid, "saveFailed"))
                throw std::runtime_error("saveFailed");
            if (auto_connect) {
                const auto device = Device(name);
                if (device.active_uuid != uuid || device.state != DeviceState::kActivated ||
                    ActiveSsid(device.dbus_path) != settings.at("ssid"))
                    throw std::runtime_error("connectionFailed");
            }
            Checked(Nm({"connection", "modify", "uuid", uuid, "connection.autoconnect",
                        auto_connect ? "yes" : "no"}),
                    "saveFailed");
        }

        void FinishConnection(const Json& snapshot) override {
            const auto previous = snapshot.at("previousUuid").get<std::string>();
            if (!previous.empty())
                DeleteProfile(previous, "saveFailed");
        }

        void Clear(const std::string& name, const Json& settings, bool forget) override {
            const auto uuid = settings.value("profileUuid", std::string{});
            if (uuid.empty())
                return;
            if (forget) {
                DeleteProfile(uuid, "forgetFailed");
            } else if (RegisteredProfile(uuid, "disconnectFailed") && Device(name).active_uuid == uuid) {
                Down(uuid);
            }
        }

        bool HasAddressConflict(const std::string& name, const std::string& address) override {
            return ProbeWifiAddressConflict(name, address);
        }
        // NetworkManager publishes DNS for active connections and updates it on failover.
        void UpdateDnsRoute(const std::string&) override {}

    private:
        CommandResult Run(const std::vector<std::string>& args, std::chrono::milliseconds timeout,
                          const std::function<bool()>& cancelled = {}) const {
            std::vector<std::string> argv{"env", "LC_ALL=C"};
            argv.insert(argv.end(), args.begin(), args.end());
            return runner_(argv, std::chrono::steady_clock::now() + timeout, cancelled);
        }

        CommandResult Nm(const std::vector<std::string>& arguments,
                         std::chrono::milliseconds timeout      = kCommandTimeout,
                         const std::function<bool()>& cancelled = {}) const {
            std::vector<std::string> argv{"nmcli", "--colors", "no"};
            argv.insert(argv.end(), arguments.begin(), arguments.end());
            return Run(argv, timeout, cancelled);
        }

        CommandResult Property(const std::string& path, const char* interface, const char* property,
                               std::chrono::milliseconds timeout = kCommandTimeout) const {
            return Run({"busctl", "--system", "get-property", kNm, path, interface, property}, timeout);
        }

        void CheckInterface(const std::string& name) const {
            if (!IsValidWifiInterfaceName(name))
                throw std::runtime_error("invalidInterface");
        }

        DeviceStatus Device(const std::string& name) const {
            CheckInterface(name);
            const auto fields = Lines(
                Checked(Nm({"-e", "no", "-g", "GENERAL.TYPE,GENERAL.STATE,GENERAL.CON-UUID,GENERAL.DBUS-PATH",
                            "device", "show", name}),
                        "serviceUnavailable"));
            if (fields.size() != 4 || fields[0] != "wifi" ||
                !IsObjectPath(fields[3], "/org/freedesktop/NetworkManager/Devices/"))
                throw std::runtime_error("wifiUnmanaged");
            return {static_cast<DeviceState>(Number(fields[1], 0)),
                    IsUuid(fields[2]) ? fields[2] : std::string{}, fields[3]};
        }

        DeviceStatus ReadyDevice(const std::string& name) const {
            const auto device = Device(name);
            if (device.state == DeviceState::kUnmanaged)
                throw std::runtime_error("wifiUnmanaged");
            if (Checked(Nm({"-t", "-f", "WIFI-HW,WIFI", "radio", "all"}), "serviceUnavailable") !=
                "enabled:enabled")
                throw std::runtime_error("radioUnavailable");
            if (device.state == DeviceState::kUnavailable)
                throw std::runtime_error("serviceUnavailable");
            if (profile_directory_ == kProfiles && geteuid() != 0)
                throw std::runtime_error("permissionDenied");
            return device;
        }

        std::string ActiveSsid(const std::string& path) const {
            const auto ap = Checked(Property(path, kWireless, "ActiveAccessPoint"), "serviceUnavailable");
            if (ap == "o \"/\"")
                return {};
            if (ap.rfind("o \"", 0) != 0 || ap.back() != '"')
                throw std::runtime_error("serviceUnavailable");
            const auto ap_path = ap.substr(3, ap.size() - 4);
            if (!IsObjectPath(ap_path, "/org/freedesktop/NetworkManager/AccessPoint/"))
                throw std::runtime_error("serviceUnavailable");
            std::istringstream value(Checked(Property(ap_path, kAccessPoint, "Ssid"), "serviceUnavailable"));
            std::string type;
            size_t size;
            if (!(value >> type >> size) || type != "ay" || size > 32)
                throw std::runtime_error("serviceUnavailable");
            std::string ssid;
            for (size_t i = 0; i < size; ++i) {
                unsigned octet;
                if (!(value >> octet) || octet > 255)
                    throw std::runtime_error("serviceUnavailable");
                ssid.push_back(static_cast<char>(octet));
            }
            return ssid;
        }

        WifiLinkStatus Link(const DeviceStatus& device) const {
            if (device.state == DeviceState::kActivated)
                return {WifiLinkState::kAssociated, ActiveSsid(device.dbus_path), {}};
            if (device.state >= DeviceState::kIpConfig && device.state < DeviceState::kActivated)
                return {WifiLinkState::kAddressing, {}, {}};
            if (device.state >= DeviceState::kPreparing && device.state < DeviceState::kIpConfig)
                return {WifiLinkState::kConnecting, {}, {}};
            return {};
        }

        long long LastScan(const std::string& path, const WifiOperationWait& wait) const {
            const auto result = Property(path, kWireless, "LastScan", std::min(wait.Remaining(), 3000ms));
            if (!wait.Active())
                throw std::runtime_error(wait.stopped ? "interrupted" : "scanTimeout");
            std::istringstream value(Checked(result, "scanFailed"));
            char type;
            long long timestamp;
            if (!(value >> type >> timestamp) || type != 'x')
                throw std::runtime_error("scanFailed");
            return timestamp;
        }

        std::filesystem::path ProfilePath(const std::string& uuid) const {
            if (!IsUuid(uuid))
                throw std::runtime_error("loadFailed");
            return profile_directory_ / ("cosmo-wifi-" + uuid + ".nmconnection");
        }

        bool HasProfileFile(const std::string& uuid) const {
            struct stat info {};
            if (lstat(ProfilePath(uuid).c_str(), &info) != 0) {
                if (errno == ENOENT)
                    return false;
                throw std::runtime_error("loadFailed");
            }
            if (!S_ISREG(info.st_mode) || info.st_uid != geteuid() || (info.st_mode & 0077) != 0)
                throw std::runtime_error("loadFailed");
            return true;
        }

        bool RegisteredProfile(const std::string& uuid, const char* error) const {
            const auto expected = ProfilePath(uuid).string();
            const auto rows =
                Lines(Checked(Nm({"-t", "-e", "no", "-f", "UUID,FILENAME", "connection", "show"}), error));
            for (const auto& row : rows) {
                if (row.rfind(uuid + ':', 0) != 0)
                    continue;
                if (row.substr(uuid.size() + 1) != expected)
                    throw std::runtime_error(error);
                return true;
            }
            return false;
        }

        void LoadProfile(const std::string& uuid, const char* error) const {
            Checked(Nm({"connection", "load", ProfilePath(uuid).string()}), error);
            if (!RegisteredProfile(uuid, error))
                throw std::runtime_error(error);
        }

        void DeleteProfile(const std::string& uuid, const char* error) const {
            if (RegisteredProfile(uuid, error))
                Checked(Nm({"connection", "delete", "uuid", uuid}), error);
            if (HasProfileFile(uuid))
                std::filesystem::remove(ProfilePath(uuid));
        }

        void ActivateTrial(const std::string& name, const std::string& uuid,
                           const WifiOperationWait& wait) const {
            const auto remaining = wait.Remaining();
            const auto seconds   = std::chrono::ceil<std::chrono::seconds>(remaining).count();
            if (seconds == 0 || wait.stopped)
                throw std::runtime_error(wait.stopped ? "interrupted" : "connectionTimeout");

            // nmcli listens to activation events for this UUID. A terminal reason can be overwritten
            // before a device-state poll, especially when the old profile automatically reconnects.
            const auto result =
                Nm({"--wait", std::to_string(seconds), "connection", "up", "uuid", uuid, "ifname", name},
                   remaining, [&wait] { return wait.stopped.load(); });
            if (Succeeded(result))
                return;
            if (result.failure == "process_cancelled")
                throw std::runtime_error("interrupted");
            if (result.failure == "process_timeout" || result.exitCode == 3)
                throw std::runtime_error("connectionTimeout");
            if (result.error.find("Secrets were required") != std::string::npos)
                throw std::runtime_error("authenticationFailed");
            if (result.error.find("IP configuration could not be reserved") != std::string::npos)
                throw std::runtime_error("addressConfigFailed");
            Checked(result, "connectionFailed");
        }

        void Down(const std::string& uuid) const {
            Checked(Nm({"--wait", "5", "connection", "down", "uuid", uuid}, 6s), "disconnectFailed");
        }

        ConnectionPriority WifiPriority() const {
            ConnectionPriority priority;
            for (const auto& info : interfaces_())
                if (info.interface_name == "eth0")
                    PreferWired(info.metric, priority.route, "routeConfigFailed");

            // Include saved Ethernet profiles so a later cable reconnection still takes precedence.
            const auto profiles = Lines(Checked(
                Nm({"-t", "-e", "no", "-f", "UUID,TYPE", "connection", "show"}), "routeConfigFailed"));
            for (const auto& row : profiles) {
                const auto colon = row.find(':');
                if (colon == std::string::npos || row.substr(colon + 1) != "802-3-ethernet")
                    continue;
                const auto uuid = row.substr(0, colon);
                if (!IsUuid(uuid))
                    continue;
                const auto fields = Lines(Checked(
                    Nm({"-e", "no", "-g", "connection.interface-name,ipv4.route-metric,ipv4.dns-priority",
                        "connection", "show", "uuid", uuid}),
                    "routeConfigFailed"));
                if (fields.size() == 3 && (fields[0].empty() || fields[0] == "--" || fields[0] == "eth0")) {
                    PreferWired(Number(fields[1], -1), priority.route, "routeConfigFailed");
                    PreferWired(Number(fields[2], 0), priority.dns, "dnsConfigFailed");
                }
            }
            return priority;
        }

        WifiCommandRunner runner_;
        std::filesystem::path profile_directory_;
        WifiInterfaceReader interfaces_;
    };
}  // namespace

std::shared_ptr<IWifiPlatform> MakeNetworkManagerWifiPlatform(WifiCommandRunner runner,
                                                              std::filesystem::path profile_directory,
                                                              WifiInterfaceReader interfaces) {
    if (!runner) {
        runner = [](const auto& argv, auto deadline, const auto& cancelled) {
            return util::RunBoundedProcess(argv, {}, deadline, cancelled, 1024 * 1024);
        };
    }
    return std::make_shared<NetworkManagerWifi>(std::move(runner), std::move(profile_directory),
                                                std::move(interfaces));
}
}  // namespace cosmo::platform
