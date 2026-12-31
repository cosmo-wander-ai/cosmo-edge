#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

#include "app/AppConstants.h"
#include "catch_amalgamated.hpp"
#include "util/LogCleanup.h"

namespace {
namespace fs = std::filesystem;
using cosmo::log::detail::CleanLogFiles;

struct LogDirectory {
    LogDirectory() {
        auto pattern = (fs::temp_directory_path() / "cosmo-log-cleanup-XXXXXX").string();
        if (!mkdtemp(pattern.data()))
            throw std::runtime_error("Cannot create log test directory");
        root = fs::canonical(pattern);
        fs::create_directory(root / "log_history");
    }

    ~LogDirectory() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }

    fs::path Add(const std::string& name, uintmax_t bytes, int hours_old) const {
        const auto path = root / name;
        std::ofstream(path).close();
        fs::resize_file(path, bytes);
        fs::last_write_time(path, fs::file_time_type::clock::now() - std::chrono::hours(hours_old));
        return path;
    }

    fs::path root;
};
}  // namespace

TEST_CASE("Application quota counts active logs once and only prunes above 0.512 GB", "[log-cleanup]") {
    LogDirectory logs;
    const auto active = logs.Add("Cosmo.INFO.20260101-010000.1", 100, 4);
    fs::create_symlink(active.filename(), logs.root / "Cosmo.INFO");
    const auto oldest    = logs.Add("log_history/Cosmo.INFO.20260101-030000.1.gz", 50, 3);
    const auto newer     = logs.Add("log_history/Cosmo.INFO.20260101-020000.1.gz", 511'999'850, 1);
    const auto unrelated = logs.Add("nginx_access.log", 500, 5);
    const auto other_app = logs.Add("log_history/Other.INFO.20260101-000000.1.gz", 500, 6);
    const auto alias     = logs.root / "Cosmo.INFO.20260101-000000.2";
    fs::create_symlink(unrelated, alias);

    CleanLogFiles(logs.root, "Cosmo", cosmo::app::constants::kMaxLogTotalBytes);
    REQUIRE(fs::exists(oldest));
    fs::resize_file(newer, fs::file_size(newer) + 1);
    CleanLogFiles(logs.root, "Cosmo", cosmo::app::constants::kMaxLogTotalBytes);
    CHECK_FALSE(fs::exists(oldest));
    CHECK(fs::exists(newer));
    CHECK(fs::equivalent(logs.root / "Cosmo.INFO", active));
    CHECK(fs::is_symlink(alias));
    CHECK(fs::exists(unrelated));
    CHECK(fs::exists(other_app));
}

TEST_CASE("Log quota prunes across both directories and never removes open logs", "[log-cleanup]") {
    LogDirectory logs;
    const auto active = logs.Add("Cosmo.WARNING.20260101-010000.1", 50, 4);
    std::ofstream writer(active, std::ios::app);
    REQUIRE(writer.is_open());
    const auto first  = logs.Add("log_history/Cosmo.INFO.20260101-020000.1.gz", 20, 3);
    const auto second = logs.Add("Cosmo.INFO.20260101-030000.1.gz", 20, 2);
    const auto third  = logs.Add("log_history/Cosmo.INFO.20260101-040000.1.gz", 40, 1);

    CleanLogFiles(logs.root, "Cosmo", 90);
    CHECK_FALSE(fs::exists(first));
    CHECK_FALSE(fs::exists(second));
    CHECK(fs::exists(third));
    CleanLogFiles(logs.root, "Cosmo", 40);
    CHECK_FALSE(fs::exists(third));
    CHECK(fs::exists(active));
}

TEST_CASE("Log quota uses compressed size after normal rotation", "[log-cleanup]") {
    LogDirectory logs;
    const auto rotated = logs.Add("Cosmo.INFO.20260101-020000.1", 8192, 1);
    const auto old     = logs.Add("log_history/Cosmo.INFO.20260101-010000.1.gz", 128, 2);
    const auto warning = logs.Add("Cosmo.WARNING.20260101-020000.1", 1024, 1);
    const auto archive = logs.root / "log_history" / (rotated.filename().string() + ".gz");

    CleanLogFiles(logs.root, "Cosmo", 512);
    CHECK_FALSE(fs::exists(rotated));
    CHECK_FALSE(fs::exists(warning));
    REQUIRE(fs::exists(old));
    REQUIRE(fs::exists(archive));
    const auto bytes = fs::file_size(archive);
    CleanLogFiles(logs.root, "Cosmo", bytes);
    CHECK_FALSE(fs::exists(old));
    CHECK(fs::exists(archive));
}
