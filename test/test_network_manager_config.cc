#include <algorithm>
#include <map>

#include "catch_amalgamated.hpp"
#include "platform/NetworkManagerConfig.h"

namespace {
using Args = std::vector<std::string>;
struct NmFixture {
    std::vector<Args> commands;
    std::string active = "test-uuid";
    std::string fail;
    bool profile_exists = false;
    std::string inventory;
    std::map<std::string, std::string> interfaces;
    std::string current_settings;
    std::string runtime_address;
    int inventory_failures = 0;
    int Run(const Args& argv, std::string& out) {
        commands.push_back(argv);
        auto has = [&](const std::string& value) {
            return std::find(argv.begin(), argv.end(), value) != argv.end();
        };
        if (!fail.empty() && has(fail)) {
            out = "simulated failure";
            return 1;
        }
        if (has("GENERAL.CON-UUID"))
            out = active + "\n";
        if (has("UUID,TYPE,NAME,FILENAME")) {
            if (inventory_failures > 0) {
                --inventory_failures;
                return 1;
            }
            out = inventory;
        }
        if (has("show") && has("connection.interface-name"))
            out = interfaces.at(argv.back());
        if (has("IP4.ADDRESS"))
            out = runtime_address;
        if (has("show") && has("--escape"))
            out = current_settings;
        if (has("connection.uuid") && !has("add")) {
            if (!profile_exists)
                return 1;
            out = "new-uuid\n";
        }
        if (has("add"))
            profile_exists = true;
        return 0;
    }
    bool Has(const std::string& value) const {
        return std::any_of(commands.begin(), commands.end(),
                           [&](const Args& a) { return std::find(a.begin(), a.end(), value) != a.end(); });
    }
    Args Modification() const {
        for (const auto& a : commands)
            if (std::find(a.begin(), a.end(), "modify") != a.end())
                return a;
        return {};
    }
};
std::string Property(const Args& args, const std::string& key) {
    auto it = std::find(args.begin(), args.end(), key);
    REQUIRE(it != args.end());
    REQUIRE(++it != args.end());
    return *it;
}
}  // namespace

TEST_CASE("NetworkManager persists and reapplies the factory IP on the active profile", "[network-manager]") {
    NmFixture fixture;
    cosmo::platform::internal::NetworkManagerConfig nm(
        [&](const Args& a, std::string& o) { return fixture.Run(a, o); });
    REQUIRE(nm.Apply("eth0", false, "192.168.100.1/24", "", "114.114.114.114", true));
    auto modify = fixture.Modification();
    REQUIRE(Property(modify, "uuid") == "test-uuid");
    REQUIRE(Property(modify, "ipv4.method") == "manual");
    REQUIRE(Property(modify, "ipv4.addresses") == "192.168.100.1/24");
    REQUIRE(Property(modify, "ipv4.gateway").empty());
    REQUIRE(Property(modify, "ipv4.dns") == "114.114.114.114");
    REQUIRE(fixture.Has("reapply"));
    REQUIRE_FALSE(fixture.Has("up"));
    REQUIRE_FALSE(fixture.Has("add"));
}
TEST_CASE("NetworkManager DHCP clears the previous static address", "[network-manager]") {
    NmFixture f;
    cosmo::platform::internal::NetworkManagerConfig nm(
        [&](const Args& a, std::string& o) { return f.Run(a, o); });
    REQUIRE(nm.Apply("eth0", true, "192.168.100.1/24", "192.168.100.254", "", true));
    auto modify = f.Modification();
    REQUIRE(Property(modify, "ipv4.method") == "auto");
    REQUIRE(Property(modify, "ipv4.addresses").empty());
    REQUIRE(Property(modify, "ipv4.gateway").empty());
    REQUIRE(Property(modify, "ipv4.ignore-auto-dns") == "no");
}
TEST_CASE("NetworkManager failures propagate and activation fallback is bounded", "[network-manager]") {
    NmFixture f;
    cosmo::platform::internal::NetworkManagerConfig nm(
        [&](const Args& a, std::string& o) { return f.Run(a, o); });
    SECTION("failed persistent write does not activate") {
        f.fail = "modify";
        REQUIRE_FALSE(nm.Apply("eth0", false, "192.168.100.1/24", "", "", true));
        REQUIRE_FALSE(f.Has("reapply"));
        REQUIRE_FALSE(f.Has("up"));
    }
    SECTION("unsupported reapply uses the same profile") {
        f.fail = "reapply";
        REQUIRE(nm.Apply("eth0", false, "192.168.100.1/24", "", "", true));
        REQUIRE(f.Has("up"));
    }
    SECTION("unavailable manager does not create a connection") {
        f.fail = "GENERAL.CON-UUID";
        REQUIRE_FALSE(nm.Apply("eth0", false, "192.168.100.1/24", "", "", true));
        REQUIRE_FALSE(f.Has("modify"));
        REQUIRE_FALSE(f.Has("add"));
    }
}
TEST_CASE("NetworkManager creates a profile only for a disconnected interface", "[network-manager]") {
    NmFixture f;
    f.active = "--";
    cosmo::platform::internal::NetworkManagerConfig nm(
        [&](const Args& a, std::string& o) { return f.Run(a, o); });
    REQUIRE(nm.Apply("eth1", false, "192.168.1.18/24", "", "", false));
    REQUIRE(f.Has("add"));
    REQUIRE(f.Has("up"));
    REQUIRE(Property(f.Modification(), "ipv4.never-default") == "yes");
    const auto add = std::find_if(f.commands.begin(), f.commands.end(), [](const Args& cmd) {
        return std::find(cmd.begin(), cmd.end(), "add") != cmd.end();
    });
    REQUIRE(add != f.commands.end());
    REQUIRE(Property(f.Modification(), "uuid") == Property(*add, "connection.uuid"));
}
TEST_CASE("NetworkManager DNS updates the persistent profile", "[network-manager]") {
    NmFixture f;
    cosmo::platform::internal::NetworkManagerConfig nm(
        [&](const Args& a, std::string& o) { return f.Run(a, o); });
    REQUIRE(nm.SetDns("eth0", "1.1.1.1,8.8.8.8"));
    REQUIRE(Property(f.Modification(), "ipv4.dns") == "1.1.1.1,8.8.8.8");
    REQUIRE(f.Has("reapply"));
}

TEST_CASE("RK LAN reuses the same persistent UUID across boots and saves", "[network-manager]") {
    NmFixture f;
    cosmo::platform::internal::NetworkManagerConfig nm(
        [&](const Args& a, std::string& o) { return f.Run(a, o); });
    const std::string dir       = "/etc/NetworkManager/system-connections/";
    const std::string legacy    = "old:802-3-ethernet:eth1:" + dir + "old.nmconnection\n";
    const std::string generated = "volatile:802-3-ethernet:eth1:\n";
    const std::string wan       = "wan:802-3-ethernet:cosmo-eth1:" + dir + "wan.nmconnection\n";
    f.interfaces                = {{"old", "eth1"}, {"older", "eth1"}, {"wan", "eth0"}};
    f.active                    = "old";
    f.inventory                 = wan + legacy + "older:802-3-ethernet:eth1:" + dir + "older.nmconnection\n";
    auto apply                  = [&] { return nm.Apply("eth1", false, "192.168.1.18/24", "", "", false); };
    REQUIRE(apply());
    REQUIRE(Property(f.Modification(), "uuid") == "old");
    REQUIRE(Property(f.Modification(), "connection.id") == "cosmo-eth1");
    REQUIRE_FALSE(f.Has("add"));

    f.inventory = wan + generated + "older:802-3-ethernet:eth1:" + dir + "older.nmconnection\n" +
                  "old:802-3-ethernet:cosmo-eth1:" + dir + "old.nmconnection\n";
    f.current_settings = "yes\nmanual\n192.168.1.18/24\n\n\nno\nyes";
    for (int boot = 0; boot < 3; ++boot) {
        f.active = boot == 1 ? "--" : "volatile";
        f.commands.clear();
        REQUIRE(apply());
        REQUIRE_FALSE(f.Has("add"));
        REQUIRE_FALSE(f.Has("modify"));
        REQUIRE(f.Has("up"));
        REQUIRE(Property(f.commands.back(), "uuid") == "old");
    }
    f.active          = "old";
    f.runtime_address = "192.168.1.18/24";
    f.commands.clear();
    REQUIRE(apply());
    REQUIRE_FALSE(f.Has("add"));
    REQUIRE_FALSE(f.Has("modify"));
    REQUIRE_FALSE(f.Has("up"));

    REQUIRE_FALSE(f.Has("reapply"));
    f.runtime_address.clear();
    f.commands.clear();
    REQUIRE(apply());
    REQUIRE(f.Has("reapply"));
    REQUIRE_FALSE(f.Has("modify"));

    f.commands.clear();
    REQUIRE(nm.Apply("eth1", false, "192.168.1.19/24", "", "", false));
    REQUIRE(Property(f.Modification(), "uuid") == "old");
    REQUIRE(Property(f.Modification(), "ipv4.addresses") == "192.168.1.19/24");
    REQUIRE_FALSE(f.Has("add"));
}

TEST_CASE("RK LAN never persists a transient profile or creates after a failed lookup", "[network-manager]") {
    NmFixture f;
    f.active = "transient";
    f.inventory =
        "transient:802-3-ethernet:eth1:/run/NetworkManager/system-connections/transient.nmconnection\n";
    cosmo::platform::internal::NetworkManagerConfig nm(
        [&](const Args& a, std::string& o) { return f.Run(a, o); });
    SECTION("temporary failure retries then adopts a saved legacy connection") {
        f.inventory_failures = 1;
        f.inventory += "saved:802-3-ethernet:eth1:/etc/NetworkManager/system-connections/eth1.nmconnection\n";
        f.interfaces["saved"] = "eth1";
        REQUIRE(nm.Apply("eth1", false, "192.168.1.18/24", "", "", false));
        REQUIRE(Property(f.Modification(), "uuid") == "saved");
        REQUIRE_FALSE(f.Has("add"));
    }
    SECTION("manager unavailable") {
        f.fail = "UUID,TYPE,NAME,FILENAME";
        REQUIRE_FALSE(nm.Apply("eth1", false, "192.168.1.18/24", "", "", false));
        REQUIRE_FALSE(f.Has("add"));
        REQUIRE_FALSE(f.Has("modify"));
    }
    SECTION("a generic profile used by either port stays untouched") {
        f.inventory =
            "transient:802-3-ethernet:shared:/etc/NetworkManager/system-connections/shared.nmconnection";
        f.interfaces["transient"] = "";
        REQUIRE(nm.Apply("eth1", false, "192.168.1.18/24", "", "", false));
        REQUIRE(f.Has("add"));
        REQUIRE(Property(f.Modification(), "uuid") != f.active);
    }
    SECTION("only a runtime profile exists") {
        REQUIRE(nm.Apply("eth1", false, "192.168.1.18/24", "", "", false));
        REQUIRE(f.Has("add"));
        REQUIRE(Property(f.Modification(), "uuid") != f.active);
    }
}

TEST_CASE("NetworkManager wired DNS rolls back both settings without bouncing the link",
          "[network-manager]") {
    NmFixture f;
    int reapplies = 0;
    std::vector<Args> modifications;
    cosmo::platform::internal::NetworkManagerConfig nm([&](const Args& args, std::string& output) {
        if (std::find(args.begin(), args.end(), "reapply") != args.end()) {
            f.commands.push_back(args);
            return reapplies++ == 0 ? 1 : 0;
        }
        if (std::find(args.begin(), args.end(), "modify") != args.end())
            modifications.push_back(args);
        else if (std::find(args.begin(), args.end(), "ipv4.dns") != args.end())
            output = "192.0.2.53\n";
        else if (std::find(args.begin(), args.end(), "ipv4.ignore-auto-dns") != args.end())
            output = "no\n";
        return f.Run(args, output);
    });
    REQUIRE_FALSE(nm.SetActiveDns("eth0", "198.51.100.53"));
    REQUIRE(modifications.size() == 2);
    REQUIRE(Property(modifications[0], "ipv4.dns") == "198.51.100.53");
    REQUIRE(Property(modifications[0], "ipv4.ignore-auto-dns") == "yes");
    REQUIRE(Property(modifications[1], "ipv4.dns") == "192.0.2.53");
    REQUIRE(Property(modifications[1], "ipv4.ignore-auto-dns") == "no");
    REQUIRE(reapplies == 2);
    REQUIRE_FALSE(f.Has("up"));
    REQUIRE_FALSE(f.Has("down"));
}
