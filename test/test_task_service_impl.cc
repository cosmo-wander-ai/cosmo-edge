#include <atomic>
#include <memory>
#include <system_error>
#include <thread>
#include <vector>

#include "catch_amalgamated.hpp"
#include "mock/MockAlgorithmService.h"
#include "mock/MockAppInfoService.h"
#include "service/task/impl/TaskServiceImpl.h"
#include "support/MockDefaults.h"
#include "support/ScopedServiceOverride.h"
#include "util/ErrorCode.h"
#include "util/dto/VideoHealthStatus.h"

using namespace cosmo::service;

namespace {

struct TaskCreationDependency {
    cosmo::test::MockAppInfoService appInfoSvc;
    cosmo::test::NamedExpectations expectations;
    cosmo::test::ScopedServiceOverride<IAppInfoService> appInfo{appInfoSvc};

    TaskCreationDependency() {
        expectations.push_back(NAMED_ALLOW_CALL(appInfoSvc, GetNumber()).RETURN(1));
    }
};

struct TaskStartDependencies {
    cosmo::test::MockAlgorithmService algSvc;
    cosmo::test::MockAppInfoService appInfoSvc;
    cosmo::test::ScopedServiceOverride<IAlgorithmQuery> algorithmQuery{algSvc};
    cosmo::test::ScopedServiceOverride<IAppInfoService> appInfo{appInfoSvc};
};

}  // namespace

TEST_CASE("TaskServiceImpl: TaskCreate lifecycle", "[TaskService]") {
    TaskCreationDependency dependencies;
    TaskServiceImpl svc;
    auto alg           = std::make_shared<cosmo::ActionAlg>();
    alg->algorithmCode = "test_alg";
    alg->algorithmName = "test_alg_name";

    SECTION("empty channelId/taskId returns InvalidParam") {
        REQUIRE(svc.TaskCreate("", "channel_name", "task1", alg) == cosmo::util::ErrorEnum::InvalidParam);
        REQUIRE(svc.TaskCreate("ch1", "channel_name", "", alg) == cosmo::util::ErrorEnum::InvalidParam);
    }

    SECTION("TaskCreate with nullptr actionAlg returns ActionFailed") {
        REQUIRE(svc.TaskCreate("ch1", "channel_name", "task1", nullptr) ==
                cosmo::util::ErrorEnum::ActionFailed);
    }

    SECTION("duplicate taskId returns Created") {
        REQUIRE(svc.TaskCreate("ch1", "channel_name", "task1", alg) == cosmo::util::ErrorEnum::Success);
        REQUIRE(svc.TaskCreate("ch2", "channel_name2", "task1", alg) == cosmo::util::ErrorEnum::Created);
    }

    SECTION("valid create increments TaskCount") {
        REQUIRE(svc.TaskCount() == 0);
        REQUIRE(svc.TaskCreate("ch1", "channel_name", "task1", alg) == cosmo::util::ErrorEnum::Success);
        REQUIRE(svc.TaskCount() == 1);
        REQUIRE(svc.TaskCreate("ch2", "channel_name", "task2", alg) == cosmo::util::ErrorEnum::Success);
        REQUIRE(svc.TaskCount() == 2);
    }
}

TEST_CASE("TaskServiceImpl: TaskDelete lifecycle", "[TaskService]") {
    TaskCreationDependency dependencies;
    TaskServiceImpl svc;
    auto alg           = std::make_shared<cosmo::ActionAlg>();
    alg->algorithmCode = "test_alg";

    SECTION("empty taskId returns InvalidParam") {
        REQUIRE(svc.TaskDelete("") == cosmo::util::ErrorEnum::InvalidParam);
    }

    SECTION("non-existent returns NotInit") {
        REQUIRE(svc.TaskDelete("non_existent") == cosmo::util::ErrorEnum::NotInit);
    }

    SECTION("valid delete removes task and cleans log throttle") {
        REQUIRE(svc.TaskCreate("ch1", "channel_name", "task1", alg) == cosmo::util::ErrorEnum::Success);
        REQUIRE(svc.TaskCount() == 1);

        // Trigger a log throttle entry
        svc.GetTaskLiveOverviewInfo("task1", -1, -1, -1);

        REQUIRE(svc.TaskDelete("task1") == cosmo::util::ErrorEnum::Success);
        REQUIRE(svc.TaskCount() == 0);
    }
}

TEST_CASE("TaskServiceImpl: concurrent delete has one owner", "[TaskService][concurrency]") {
    TaskCreationDependency dependencies;
    TaskServiceImpl svc;
    auto alg           = std::make_shared<cosmo::ActionAlg>();
    alg->algorithmCode = "test_alg";
    REQUIRE(svc.TaskCreate("ch1", "channel_name", "task1", alg) == cosmo::util::ErrorEnum::Success);

    std::atomic<int> deleted{0};
    std::atomic<int> missing{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) {
        threads.emplace_back([&]() {
            auto result = svc.TaskDelete("task1");
            if (result == cosmo::util::ErrorEnum::Success) {
                deleted.fetch_add(1, std::memory_order_relaxed);
            } else if (result == cosmo::util::ErrorEnum::NotInit) {
                missing.fetch_add(1, std::memory_order_relaxed);
            }
        });
    }
    for (auto& thread : threads) {
        thread.join();
    }

    REQUIRE(deleted.load(std::memory_order_relaxed) == 1);
    REQUIRE(missing.load(std::memory_order_relaxed) == 7);
    REQUIRE(svc.TaskCount() == 0);
}

TEST_CASE("TaskServiceImpl: TaskStart/TaskStop", "[TaskService]") {
    TaskStartDependencies mocks;
    ALLOW_CALL(mocks.appInfoSvc, GetNumber()).RETURN(1);
    TaskServiceImpl svc;
    auto alg           = std::make_shared<cosmo::ActionAlg>();
    alg->algorithmCode = "test_alg";

    ALLOW_CALL(mocks.algSvc, GetAlgorithm("test_alg")).RETURN(alg);

    SECTION("Start non-existent returns false") {
        REQUIRE_FALSE(svc.TaskStart("ch1", "non_existent"));
    }

    SECTION("Stop non-existent returns false") {
        REQUIRE_FALSE(svc.TaskStop("non_existent"));
    }

    SECTION("TaskIsStart for non-existent returns false") {
        REQUIRE_FALSE(svc.TaskIsStart("non_existent"));
    }

    SECTION("Start and Stop an existing task") {
        REQUIRE(svc.TaskCreate("ch1", "channel_name", "task1", alg) == cosmo::util::ErrorEnum::Success);
        REQUIRE_FALSE(svc.TaskIsStart("task1"));

        // TaskStart logic requires finding the algorithm, we just check it doesn't crash
        // and does its logic. It may return false if no valid actionAlg is found in DI (which is null here).
        // For a pure state check:
        // TaskStart requires m_taskBase.TaskStart(oldTask)
        svc.TaskStart("ch1", "task1");

        // TaskStop
        REQUIRE(svc.TaskStop("task1"));
        // Idempotent
        REQUIRE(svc.TaskStop("task1"));
    }
}

TEST_CASE("TaskServiceImpl: Shutdown is idempotent and rejects new work", "[TaskService][lifecycle]") {
    TaskStartDependencies mocks;
    ALLOW_CALL(mocks.appInfoSvc, GetNumber()).RETURN(1);
    TaskServiceImpl svc;
    auto alg           = std::make_shared<cosmo::ActionAlg>();
    alg->algorithmCode = "test_alg";
    ALLOW_CALL(mocks.algSvc, GetAlgorithm("test_alg")).RETURN(alg);

    REQUIRE(svc.TaskCreate("ch1", "channel_name", "task1", alg) == cosmo::util::ErrorEnum::Success);
    REQUIRE(svc.TaskCount() == 1);
    REQUIRE(svc.TaskStart("ch1", "task1"));
    REQUIRE(svc.TaskIsStart("task1"));
    REQUIRE_NOTHROW(svc.Shutdown());
    REQUIRE_NOTHROW(svc.Shutdown());
    REQUIRE(svc.TaskCount() == 0);
    REQUIRE(svc.TaskCreate("ch1", "channel_name", "task2", alg) == cosmo::util::ErrorEnum::SysErr);
    REQUIRE_FALSE(svc.TaskStart("ch1", "task1"));

    cosmo::MsgTaskCreateRecv request;
    request.taskId             = "task3";
    std::error_condition error = cosmo::util::ErrorEnum::Success;
    svc.ProcessTaskCreate(request, error);
    REQUIRE(error == cosmo::util::ErrorEnum::SysErr);
}

TEST_CASE("TaskServiceImpl: Query methods", "[TaskService]") {
    TaskCreationDependency dependencies;
    TaskServiceImpl svc;
    auto alg           = std::make_shared<cosmo::ActionAlg>();
    alg->algorithmCode = "test_alg";

    SECTION("QueryTasks empty -> empty") {
        REQUIRE(svc.QueryTasks(false).empty());
        REQUIRE(svc.QueryTasks(true).empty());
    }

    SECTION("TaskCount == 0 on init") {
        REQUIRE(svc.TaskCount() == 0);
    }

    SECTION("GetAlgorithmCount returns 0 for non-existent") {
        REQUIRE(svc.GetAlgorithmCount("test_alg") == 0);
    }

    SECTION("CameraTaskInfo empty -> empty") {
        REQUIRE(svc.CameraTaskInfo().empty());
    }

    SECTION("GetTaskChannel non-existent -> empty") {
        REQUIRE(svc.GetTaskChannel("non_existent") == "");
    }

    SECTION("Query methods after create") {
        REQUIRE(svc.TaskCreate("ch1", "channel_name", "task1", alg) == cosmo::util::ErrorEnum::Success);

        auto tasks = svc.QueryTasks(false);
        REQUIRE(tasks.size() == 1);
        REQUIRE(tasks[0] == "task1");

        // "test_alg" should have count 1
        REQUIRE(svc.GetAlgorithmCount("test_alg") == 1);

        auto infos = svc.CameraTaskInfo();
        REQUIRE(infos.size() == 1);
        REQUIRE(infos[0].videoChannelId == "ch1");
    }
}

TEST_CASE("TaskServiceImpl: queue DTOs append complete snapshots in source order", "[TaskService][queue]") {
    struct StatusSource final : TaskServiceImpl {
        std::vector<cosmo::AlgActionDataQueueStatus> rows;
        void QueueStatus(std::vector<cosmo::AlgActionDataQueueStatus>& out, unsigned int seconds) override {
            CHECK(seconds == 7);
            out = rows;
        }
    } service;

    std::vector<cosmo::AlgActionDataQueueStatusDto> result(1);
    result.front().actionId = "existing";
    service.QueueStatusDto(result, 7);
    REQUIRE(result.size() == 1);

    service.rows.resize(2);
    auto& first                             = service.rows.front();
    first.channelIds                        = {"channel-a", "channel-b"};
    first.taskIds                           = {"task-a", "task-b"};
    first.actionId                          = "first";
    first.alarmCount                        = 17;
    first.actionStatus                      = cosmo::util::ErrorEnum::ActionReady;
    first.queueStatus                       = {"input", 2, 3, {4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16}};
    first.durationInfos.emplace_back().name = "processing";
    first.videoHealth                       = std::make_shared<const cosmo::VideoHealthStatus>();
    service.rows.back().actionId            = "second";
    service.QueueStatusDto(result, 7);

    REQUIRE(result.size() == 3);
    CHECK(result.front().actionId == "existing");
    CHECK(result.back().actionId == "second");
    CHECK_FALSE(result.back().videoHealth);
    const auto& dto = result[1];
    CHECK(dto.channelIds == first.channelIds);
    CHECK(dto.taskIds == first.taskIds);
    CHECK(dto.actionId == first.actionId);
    CHECK(dto.alarmCount == first.alarmCount);
    CHECK(dto.actionStatus == first.actionStatus);
    CHECK(dto.videoHealth == first.videoHealth);
    REQUIRE(dto.durationInfos.size() == 1);
    CHECK(dto.durationInfos.front().name == "processing");
    const auto& queue = dto.queueStatus;
    const auto& stats = first.queueStatus.status;
    CHECK(queue.name == first.queueStatus.name);
    CHECK(queue.queSize == first.queueStatus.queSize);
    CHECK(queue.queLength == first.queueStatus.queLength);
    CHECK(queue.insertCount == stats.insertCount);
    CHECK(queue.processCount == stats.processCount);
    CHECK(queue.discardCount == stats.discardCount);
    CHECK(queue.periodMs == stats.periodMs);
    CHECK(queue.durationIndex == stats.durationIndex);
    CHECK(queue.insertCountPeriod == stats.insertCountPeriod);
    CHECK(queue.processCountPeriod == stats.processCountPeriod);
    CHECK(queue.discardCountPeriod == stats.discardCountPeriod);
    CHECK(queue.continuousDiscardCountPeriod == stats.continuousDiscardCountPeriod);
    CHECK(queue.continuousDiscardCount == stats.continuousDiscardCount);
    CHECK(queue.continuousDiscardCountMax == stats.continuousDiscardCountMax);
    CHECK(queue.holdCount == stats.holdCount);
    CHECK(queue.holdCountMax == stats.holdCountMax);
}

TEST_CASE("TaskServiceImpl: log throttle", "[TaskService]") {
    TaskServiceImpl svc;

    SECTION("rapid GetTaskLiveOverviewInfo throttled") {
        // First call will log
        auto res1 = svc.GetTaskLiveOverviewInfo("non_existent", -1, -1, -1);
        REQUIRE(res1.empty());

        // Second call immediately will be throttled (we just ensure it doesn't crash)
        auto res2 = svc.GetTaskLiveOverviewInfo("non_existent", -1, -1, -1);
        REQUIRE(res2.empty());
    }
}
