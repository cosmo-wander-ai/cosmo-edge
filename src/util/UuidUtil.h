#pragma once

#include <array>
#include <string>

namespace cosmo::util {

using UuidText = std::array<char, 37>;  // Canonical UUID followed by a null terminator.

void GenerateUUID(UuidText& out) noexcept;
[[nodiscard]] std::string GenerateUUID();

}  // namespace cosmo::util
