#pragma once
// clang-format off
#include "catch_amalgamated.hpp"
#include "catch2/trompeloeil.hpp"
// clang-format on
#include "flow/common/AlgDataUnit.h"
#include "service/network/IAuthService.h"
#include "trompeloeil.hpp"
#include "util/PathUtil.h"

namespace cosmo::test {

class MockAuthService : public cosmo::service::IAuthService {
public:
    std::string account{"admin"};
    bool ResolvePrincipal(const std::string& token, std::string& principal) override {
        principal = IsValidToken(token) ? account : std::string{};
        return !principal.empty();
    }
    MAKE_MOCK2(Login,
               (std::pair<std::string, cosmo::util::ErrorEnum>)(const std::string&, const std::string&),
               override);
    MAKE_MOCK3(ChangePasswd,
               cosmo::util::ErrorEnum(const std::string&, const std::string&, const std::string&), override);
    MAKE_MOCK1(IsValidToken, bool(const std::string&), override);
    MAKE_CONST_MOCK0(IsDefaultPassword, bool(), override);
};

}  // namespace cosmo::test
