#pragma once

#include <algorithm>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

namespace cosmo::service {
struct AccountPermissions {
    std::string account;
    std::string name;
    std::vector<std::string> pages;
    std::vector<std::string> channels;

    bool HasPage(const std::string& page) const {
        return account == "admin" || std::find(pages.begin(), pages.end(), page) != pages.end();
    }
    bool HasChannel(const std::string& id) const {
        return account == "admin" || std::find(channels.begin(), channels.end(), id) != channels.end();
    }
    NLOHMANN_DEFINE_TYPE_INTRUSIVE(AccountPermissions, account, name, pages, channels)
};
}  // namespace cosmo::service
