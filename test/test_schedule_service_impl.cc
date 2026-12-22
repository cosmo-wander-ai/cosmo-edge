#include <chrono>
#include <filesystem>

#include "catch_amalgamated.hpp"
#include "service/task/impl/ScheduleServiceImpl.h"
#include "support/ScopedCurrentPath.h"
#include "support/ScopedPathOverride.h"
#include "util/PathUtil.h"

using namespace cosmo::service;
using namespace cosmo;

namespace {

class ScopedDirectoryRemoval final {
public:
    explicit ScopedDirectoryRemoval(std::filesystem::path path) : path_(std::move(path)) {}

    ~ScopedDirectoryRemoval() {
        std::error_code error;
        std::filesystem::remove_all(path_, error);
    }

private:
    std::filesystem::path path_;
};

}  // namespace

TEST_CASE("ScheduleServiceImpl: 时间模板 CRUD", "[schedule-service]") {
    // 设置测试专用的隔离目录
    std::string testBaseDir =
        "/tmp/cosmo_test_" + std::to_string(std::chrono::system_clock::now().time_since_epoch().count());
    std::filesystem::create_directories(testBaseDir);
    ScopedDirectoryRemoval cleanup(testBaseDir);
    cosmo::test::ScopedCurrentPath current_path(testBaseDir);
    cosmo::test::ScopedPathOverride path_override(testBaseDir, testBaseDir);
    ScheduleServiceImpl sut;

    SECTION("Init 能够加载默认的模板") {
        std::string defaultId = sut.GetDefaultId();
        REQUIRE(defaultId == "e89c6c6385e5454b35cde0d1653vg");
        REQUIRE(sut.Exist(defaultId) == true);

        std::string name;
        REQUIRE(sut.Exist(defaultId, name) == true);
        REQUIRE(name == "全天候");
    }

    SECTION("Add 和 Query 方法") {
        MsgScheduleTemplate tpl;
        tpl.scheduleName = "Test Schedule";
        std::string newId;
        REQUIRE(sut.Add(tpl, newId) == cosmo::util::ErrorEnum::Success);
        REQUIRE(!newId.empty());
        REQUIRE(sut.Exist(newId) == true);

        size_t total = 0;
        auto list    = sut.Query("", 1, 10, total);
        // Default configs (3) + newly added (1) = 4
        REQUIRE(total == 4);
        REQUIRE(list.size() == 4);

        SECTION("pagination preserves row order and total at the page boundaries") {
            const auto first = sut.Query("", 1, 3, total);
            REQUIRE(total == 4);
            REQUIRE(first.size() == 3);
            for (size_t i = 0; i < first.size(); ++i)
                CHECK(first[i].scheduleId == list[i].scheduleId);

            const auto last = sut.Query("", 2, 3, total);
            REQUIRE(total == 4);
            REQUIRE(last.size() == 1);
            CHECK(last.front().scheduleId == newId);

            total = 0;
            CHECK(sut.Query("", 65537, 65536, total).empty());
            CHECK(total == 4);
        }

        SECTION("Update 能够更新用户自定义模板，但不能更新默认模板") {
            MsgScheduleTemplate updateTpl = tpl;
            updateTpl.scheduleName        = "Updated Schedule";
            updateTpl.scheduleId          = newId;
            REQUIRE(sut.Update(updateTpl) == cosmo::util::ErrorEnum::Success);

            std::string defaultId = sut.GetDefaultId();
            MsgScheduleTemplate defTpl;
            defTpl.scheduleId = defaultId;
            REQUIRE(sut.Update(defTpl) == cosmo::util::ErrorEnum::DefaultCantBeUpdate);
        }

        SECTION("Delete 可以删除自定义模板，但不能删除默认模板") {
            REQUIRE(sut.Delete(newId) == cosmo::util::ErrorEnum::Success);
            REQUIRE(sut.Exist(newId) == false);

            std::string defaultId = sut.GetDefaultId();
            REQUIRE(sut.Delete(defaultId) == cosmo::util::ErrorEnum::DefaultCantBeDelete);
        }
    }

    SECTION("InRunTime 判断逻辑") {
        std::string defaultId = sut.GetDefaultId();
        // 全天候模板无论什么时间都应该是 true
        REQUIRE(sut.InRunTime(defaultId) == true);
    }
}

TEST_CASE("ScheduleServiceImpl managed IDs survive restart and report failed persistence",
          "[schedule-service][management]") {
    auto root = std::filesystem::temp_directory_path() /
                ("cosmo-managed-schedule-" +
                 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    std::filesystem::create_directories(root);
    ScopedDirectoryRemoval cleanup(root);
    cosmo::test::ScopedCurrentPath current(root);
    cosmo::test::ScopedPathOverride paths(root.string(), root.string());
    MsgScheduleTemplate schedule;
    schedule.scheduleId   = "managed-schedule";
    schedule.scheduleName = "Managed";
    {
        ScheduleServiceImpl service;
        REQUIRE(service.PutManaged(schedule) == util::ErrorEnum::Success);
        REQUIRE(service.PutManaged(schedule) == util::ErrorEnum::Success);
        size_t count = 0;
        service.Query("", 1, 100, count);
        REQUIRE(count == 4);
    }
    ScheduleServiceImpl service;
    REQUIRE(service.Exist(schedule.scheduleId));
    auto file = std::filesystem::path(cosmo::path::GetCfgPath()) / "scheduleTemplate.json";
    std::filesystem::remove(file);
    std::filesystem::create_directory(file);
    schedule.scheduleId = "must-not-appear";
    REQUIRE(service.PutManaged(schedule) == util::ErrorEnum::SysErr);
    REQUIRE_FALSE(service.Exist(schedule.scheduleId));
}
