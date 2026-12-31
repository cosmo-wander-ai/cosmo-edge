#pragma once

#include <cstdint>
#include <filesystem>
#include <string>

namespace cosmo::log::detail {

// One cleanup cycle, called only by the log worker.
void CleanLogFiles(const std::filesystem::path& dir, const std::string& app_name, uint64_t max_total_bytes);

}  // namespace cosmo::log::detail
