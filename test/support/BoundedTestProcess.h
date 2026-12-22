#pragma once

#include <chrono>
#include <string>

#include "catch_amalgamated.hpp"
#include "util/BoundedProcess.h"

namespace cosmo::test {

// Re-exec this case so a stuck destructor or join cannot strand the Catch session.
// The run name identifies the child without changing the parent's environment.
inline bool RunInBoundedChild(std::chrono::seconds timeout) {
    const auto& context   = Catch::getCurrentContext();
    const auto name       = context.getResultCapture()->getCurrentTestName();
    const auto child_name = "bounded-" + name;
    if (static_cast<std::string>(context.getConfig()->name()) == child_name)
        return false;
    const auto child =
        util::RunBoundedProcess({"/proc/self/exe", name, "--name", child_name, "--reporter", "compact"}, {},
                                std::chrono::steady_clock::now() + timeout, {}, 1024 * 1024, 1024 * 1024);
    INFO("Bounded child: " << child.failure << "\n" << child.output << "\n" << child.error);
    REQUIRE(child.failure.empty());
    REQUIRE(child.exitCode == 0);
    return true;
}

}  // namespace cosmo::test
