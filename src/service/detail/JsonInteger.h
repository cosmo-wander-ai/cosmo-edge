#pragma once

#include <limits>
#include <optional>

#include "nlohmann/json.hpp"

namespace cosmo::service::detail {

inline std::optional<int> ReadJsonInt(const nlohmann::json& value) {
    if (const auto* unsigned_number = value.get_ptr<const nlohmann::json::number_unsigned_t*>()) {
        if (*unsigned_number <= static_cast<unsigned int>(std::numeric_limits<int>::max()))
            return static_cast<int>(*unsigned_number);
    } else if (const auto* number = value.get_ptr<const nlohmann::json::number_integer_t*>()) {
        if (*number >= std::numeric_limits<int>::min() && *number <= std::numeric_limits<int>::max())
            return static_cast<int>(*number);
    }
    return std::nullopt;
}

}  // namespace cosmo::service::detail
