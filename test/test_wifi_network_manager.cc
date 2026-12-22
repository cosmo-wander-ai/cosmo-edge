#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <map>

#include "catch_amalgamated.hpp"
#include "platform/WifiNetworkManager.h"

namespace {
using namespace std::chrono_literals;
using cosmo::platform::MakeNetworkManagerWifiPlatform;
using cosmo::platform::NetworkInterfaceState;
using cosmo::platform::ReadPrivateFile;
using cosmo::platform::ValidateWifiSettings;
using cosmo::platform::WifiChange;
using cosmo::platform::WifiLinkState;
using cosmo::platform::WifiOperationWait;
using cosmo::platform::WritePrivateFile;
using Args = std::vector<std::string>;
using Json = nlohmann::json;

const std::string kThirdParty = "12345678-1234-1234-1234-123456789abc";
const std::string kEthernet   = "12345678-1234-1234-1234-123456789abd";

struct NmWifiFixture {
    std::filesystem::path root;
    std::vector<NetworkInterfaceState> interfaces{
        {"wlan0", "wifi", true, "198.51.100.10", "255.255.255.0", {}, false, 600},
        {"eth0", "ethernet", true, "192.0.2.10", "255.255.255.0", {}, true, 750},
        {"p2p-dev-wlan0", "wifi"}};
    std::vector<Args> commands;
    std::map<std::string, std::string> profiles{{kThirdParty, "/etc/example.nmconnection"}};
    std::string active_uuid = kThirdParty;
    std::string radio{"enabled:enabled"};
    std::string device_state{"100"};
    std::string scan_error;
    std::string activation_error;
    bool fresh_scan     = true;
    bool scan_requested = false;
    std::atomic<bool> stopped{false};

    NmWifiFixture() {
        static std::atomic<unsigned> sequence{0};
        root = std::filesystem::temp_directory_path() /
               ("cosmo-networkmanager-wifi-test-" + std::to_string(getpid()) + "-" +
                std::to_string(sequence.fetch_add(1)));
    }
    ~NmWifiFixture() {
        std::filesystem::remove_all(root);
    }

    auto Platform() {
        return MakeNetworkManagerWifiPlatform(
            [this](const auto& args, auto, const auto&) {
                cosmo::util::BoundedProcessResult result;
                result.exitCode = Run(args, result.output);
                if (result.exitCode != 0)
                    result.error = std::move(result.output);
                return result;
            },
            root, [this] { return interfaces; });
    }

    int Run(const Args& args, std::string& output) {
        commands.push_back(args);
        auto has = [&](const std::string& value) {
            return std::find(args.begin(), args.end(), value) != args.end();
        };
        if (has("DEVICE,TYPE,STATE"))
            output = "p2p-dev-wlan0:wifi-p2p:disconnected\nwlan0:wifi:disconnected\n";
        else if (has("GENERAL.TYPE,GENERAL.STATE,GENERAL.CON-UUID,GENERAL.DBUS-PATH"))
            output = "wifi\n" + device_state + "\n" + active_uuid +
                     "\n/org/freedesktop/NetworkManager/Devices/5\n";
        else if (has("WIFI-HW,WIFI"))
            output = radio + "\n";
        else if (has("LastScan"))
            output = scan_requested && fresh_scan ? "x 30\n" : "x 20\n";
        else if (has("rescan")) {
            if (!scan_error.empty()) {
                output = scan_error;
                return 1;
            }
            scan_requested = true;
        } else if (has("dump")) {
            output =
                "BSS 00:11:22:33:44:55(on wlan0)\n"
                "\tfreq: 2412\n\tsignal: -59.00 dBm\n\tSSID: Test AP\n"
                "\tRSN:\t * Version: 1\n\t\t * Authentication suites: PSK\n"
                "BSS 00:11:22:33:44:56(on wlan0)\n"
                "\tfreq: 5180\n\tsignal: -38.00 dBm\n\tSSID: Test AP\n"
                "\tRSN:\t * Version: 1\n\t\t * Authentication suites: PSK SAE\n"
                "BSS 00:11:22:33:44:57(on wlan0)\n"
                "\tfreq: 2412\n\tsignal: -47.00 dBm\n\tSSID: Test AP\n"
                "BSS 00:11:22:33:44:58(on wlan0)\n"
                "\tfreq: 5260\n\tsignal: -37.00 dBm\n\tSSID: \\xe4\\xb8\\xad\n"
                "\tRSN:\t * Version: 1\n\t\t * Authentication suites: SAE\n"
                "BSS 00:11:22:33:44:59(on wlan0)\n"
                "\tfreq: 2437\n\tsignal: -39.00 dBm\n\tSSID: Legacy\n"
                "\tWPA:\t * Version: 1\n\t\t * Authentication suites: PSK\n";
        } else if (has("ActiveAccessPoint"))
            output = "o \"/org/freedesktop/NetworkManager/AccessPoint/7\"\n";
        else if (has("Ssid"))
            output = "ay 7 84 101 115 116 32 65 80\n";
        else if (has("UUID,FILENAME")) {
            for (const auto& [uuid, path] : profiles)
                output += uuid + ":" + path + "\n";
        } else if (has("UUID,TYPE"))
            output = kEthernet + ":802-3-ethernet\n" + kThirdParty + ":802-11-wireless\n";
        else if (has("connection.interface-name,ipv4.route-metric,ipv4.dns-priority"))
            output = "eth0\n780\n250\n";
        else if (has("IP4.ADDRESS"))
            output = "198.51.100.10/24\n";
        else if (has("load")) {
            const auto& path = args.back();
            const auto uuid  = std::filesystem::path(path).stem().string().substr(11);
            profiles[uuid]   = path;
        } else if (has("up")) {
            if (!activation_error.empty()) {
                output = activation_error;
                return 4;
            }
            const auto uuid = *std::next(std::find(args.begin(), args.end(), "uuid"));
            active_uuid     = uuid;
        } else if (has("delete")) {
            profiles.erase(args.back());
            if (active_uuid == args.back())
                active_uuid.clear();
        } else if (has("down")) {
            REQUIRE(active_uuid == args.back());
            active_uuid.clear();
        } else if (has("modify")) {
            auto content =
                ReadPrivateFile(profiles.at(*std::next(std::find(args.begin(), args.end(), "uuid"))));
            if (args.back() == "yes")
                content.replace(content.find("autoconnect=false"), 17, "autoconnect=true");
            else if (const auto on = content.find("autoconnect=true"); on != std::string::npos)
                content.replace(on, 16, "autoconnect=false");
            WritePrivateFile(profiles.at(*std::next(std::find(args.begin(), args.end(), "uuid"))), content);
        } else {
            FAIL("Unexpected NetworkManager Wi-Fi command");
        }
        return 0;
    }

    WifiOperationWait Wait(std::chrono::milliseconds timeout = 25ms) const {
        return {std::chrono::steady_clock::now() + timeout, 1ms, stopped};
    }

    Json Config() const {
        return ValidateWifiSettings({{"ssid", "Test AP"}, {"password", "test-password"}}, Json::object());
    }
};
}  // namespace

TEST_CASE("RK3588 exposes a managed Wi-Fi client with actionable availability", "[wifi][network-manager]") {
    NmWifiFixture fixture;
    auto platform = fixture.Platform();
    REQUIRE(platform->SelectInterface() == "wlan0");
    REQUIRE(platform->LinkStatus("wlan0").ssid == "Test AP");
    fixture.radio = "enabled:disabled";
    REQUIRE_THROWS_WITH(platform->LinkStatus("wlan0"), "radioUnavailable");
    fixture.device_state = "10";
    REQUIRE_THROWS_WITH(platform->LinkStatus("wlan0"), "wifiUnmanaged");
    fixture.interfaces.erase(fixture.interfaces.begin());
    REQUIRE(platform->SelectInterface().empty());
}

TEST_CASE("RK3588 only returns Wi-Fi scan results from a fresh scan", "[wifi][network-manager]") {
    NmWifiFixture fixture;
    auto platform = fixture.Platform();
    SECTION("fresh data uses BSS frequencies, dBm, and WPA2 compatibility") {
        const auto scan = platform->Scan("wlan0", fixture.Wait());
        REQUIRE(scan.size() == 4);
        REQUIRE(scan[0].at("frequency") == 5180);
        REQUIRE(scan[0].at("signal") == -38);
        REQUIRE(scan[0].at("security") == "wpa2");
        REQUIRE(scan[1].at("security") == "open");
        REQUIRE(scan[2].at("ssid") == "中");
        REQUIRE(scan[2].at("security") == "wpa3");
        REQUIRE(scan[3].at("security") == "unsupported");
    }
    SECTION("unchanged LastScan never returns cached results") {
        fixture.fresh_scan = false;
        REQUIRE_THROWS_WITH(platform->Scan("wlan0", fixture.Wait(10ms)), "scanTimeout");
        REQUIRE_FALSE(std::any_of(fixture.commands.begin(), fixture.commands.end(),
                                  [](const auto& args) { return args.back() == "dump"; }));
    }
    SECTION("denial is surfaced and command output is not returned") {
        fixture.scan_error = "NetworkManager request failed: not authorized";
        REQUIRE_THROWS_WITH(platform->Scan("wlan0", fixture.Wait()), "permissionDenied");
    }
}

TEST_CASE("RK3588 trials use a private owned profile and match the active UUID", "[wifi][network-manager]") {
    NmWifiFixture fixture;
    auto platform    = fixture.Platform();
    const auto trial = platform->Snapshot("wlan0", Json::object(), WifiChange::kConnect);
    auto config      = ValidateWifiSettings({{"ssid", "Test AP"},
                                             {"password", "test-password"},
                                             {"hidden", true},
                                             {"dhcp", false},
                                             {"ipAddr", "198.51.100.10"},
                                             {"netMask", "255.255.255.0"},
                                             {"gateway", "198.51.100.1"},
                                             {"autoDns", false},
                                             {"dns", Json::array({"198.51.100.53"})}},
                                            Json::object());
    platform->Apply("wlan0", config, trial, fixture.Wait(1s));
    const auto uuid     = config.at("profileUuid").get<std::string>();
    const auto& path    = fixture.profiles.at(uuid);
    const auto contents = ReadPrivateFile(path);
    struct stat mode {};
    REQUIRE(stat(path.c_str(), &mode) == 0);
    REQUIRE((mode.st_mode & 0777) == 0600);
    for (const auto* value :
         {"autoconnect=false", "hidden=true", "ssid=84;101;115;116;32;65;80;", "proto=rsn;",
          "address1=198.51.100.10/24", "gateway=198.51.100.1", "dns=198.51.100.53;", "ignore-auto-dns=true",
          "route-metric=781", "dns-priority=251"}) {
        REQUIRE(contents.find(value) != std::string::npos);
    }
    const auto psk = config.at("psk").get<std::string>();
    for (const auto& command : fixture.commands) {
        REQUIRE(std::find(command.begin(), command.end(), psk) == command.end());
        REQUIRE(std::find(command.begin(), command.end(), "test-password") == command.end());
    }
    REQUIRE(platform->ConnectionStatus("wlan0", config, fixture.Wait()).state == WifiLinkState::kAssociated);
    fixture.active_uuid = kThirdParty;  // Same SSID from another UUID cannot satisfy the trial.
    REQUIRE(platform->ConnectionStatus("wlan0", config, fixture.Wait()).state == WifiLinkState::kConnecting);
    platform->Restore("wlan0", trial);
    REQUIRE(fixture.active_uuid == kThirdParty);
    REQUIRE(fixture.profiles.count(uuid) == 0);
}

TEST_CASE("RK3588 reports the trial's authentication error after the old profile reconnects",
          "[wifi][network-manager]") {
    NmWifiFixture fixture;
    auto platform            = fixture.Platform();
    const auto trial         = platform->Snapshot("wlan0", Json::object(), WifiChange::kConnect);
    auto settings            = fixture.Config();
    fixture.activation_error = "Error: Connection activation failed: Secrets were required, but not provided";
    REQUIRE_THROWS_WITH(platform->Apply("wlan0", settings, trial, fixture.Wait(1s)), "authenticationFailed");
    REQUIRE(fixture.active_uuid == kThirdParty);
    platform->Restore("wlan0", trial);
    REQUIRE(fixture.profiles.size() == 1);
}

TEST_CASE("RK3588 recovery can restore a replaced profile after a late interruption",
          "[wifi][network-manager]") {
    NmWifiFixture fixture;
    auto platform = fixture.Platform();
    auto old      = fixture.Config();
    auto first    = platform->Snapshot("wlan0", Json::object(), WifiChange::kConnect);
    platform->Apply("wlan0", old, first, fixture.Wait(1s));
    platform->Commit("wlan0", old, true);
    const auto old_uuid = old.at("profileUuid").get<std::string>();
    const auto old_path = fixture.profiles.at(old_uuid);
    const auto prior    = ReadPrivateFile(old_path);

    auto next          = fixture.Config();
    const auto journal = platform->Snapshot("wlan0", old, WifiChange::kConnect);
    platform->Apply("wlan0", next, journal, fixture.Wait(1s));
    platform->Commit("wlan0", next, true);
    platform->FinishConnection(journal);
    REQUIRE_FALSE(std::filesystem::exists(old_path));

    platform = fixture.Platform();  // Recover using only the journal and NetworkManager.
    platform->Restore("wlan0", journal);
    platform->Restore("wlan0", journal);
    REQUIRE(fixture.active_uuid == old_uuid);
    REQUIRE(ReadPrivateFile(old_path) == prior);
    REQUIRE(fixture.profiles.count(next.at("profileUuid").get<std::string>()) == 0);
    platform->Commit("wlan0", old, false);
    platform->Clear("wlan0", old, false);
    REQUIRE(fixture.active_uuid.empty());
    REQUIRE(ReadPrivateFile(old_path).find("autoconnect=false") != std::string::npos);
    fixture.active_uuid = kThirdParty;
    platform->Clear("wlan0", old, true);
    REQUIRE_FALSE(std::filesystem::exists(old_path));
    REQUIRE(fixture.active_uuid == kThirdParty);
    REQUIRE(fixture.profiles.count(kThirdParty) == 1);
}
