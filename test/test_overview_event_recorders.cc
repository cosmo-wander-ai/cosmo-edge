// Behavior shared by the three event overview recorders.

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>

#include "catch_amalgamated.hpp"
#include "flow/overview/OverviewRecordAlarmRst.h"
#include "flow/overview/OverviewRecordBehaviorNoneSenRst.h"
#include "flow/overview/OverviewRecordSensitivityRst.h"
#include "service/system/impl/AppInfoServiceImpl.h"
#include "support/ScopedPathOverride.h"
#include "support/ScopedServiceOverride.h"

namespace cosmo {
namespace {

    using OverviewType = MsgOverviewMemDataType;

    template <typename Recorder, typename Frame, OverviewType Type, std::vector<Frame> MsgOverviewMem::*Field>
    struct RecorderCase {
        using RecorderType           = Recorder;
        static constexpr auto kType  = Type;
        static constexpr auto kField = Field;

        static Frame MakeFrame(int64_t index, int64_t timestamp, int64_t stream_index = 1) {
            Frame frame;
            frame.index       = index;
            frame.timestamp   = timestamp;
            frame.streamIndex = stream_index;
            return frame;
        }
    };

    using Alarm = RecorderCase<OverviewRecordAlarmRst, MsgRecAlarm, OverviewType::MsgOverviewMemDataTypeAlarm,
                               &MsgOverviewMem::alarms>;
    using Sensitivity =
        RecorderCase<OverviewRecordSensitivityRst, MsgRecSensitity,
                     OverviewType::MsgOverviewMemDataTypeSensitity, &MsgOverviewMem::sensititys>;
    using Position =
        RecorderCase<OverviewRecordBehaviorNoneSenRst, MsgRecPosSaveSensitity,
                     OverviewType::MsgOverviewMemDataTypePosSaveSensitity, &MsgOverviewMem::posSaveSens>;

    struct OverviewFixture {
        std::filesystem::path root =
            std::filesystem::temp_directory_path() /
            ("cosmo-event-overview-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        test::ScopedPathOverride paths{root.string(), root.string()};
        service::AppInfoServiceImpl config;
        test::ScopedServiceOverride<service::IOverviewConfig> registration{config};

        OverviewFixture() {
            config.SetOverviewStructureRecord(true);
            config.SetOverviewStructureFile(false);
        }

        ~OverviewFixture() {
            std::error_code error;
            std::filesystem::remove_all(root, error);
        }

        std::string ReadFile() const {
            std::ifstream input(root / "cwai/overview/task/events.json");
            REQUIRE(input.is_open());
            return {std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};
        }
    };

    TEMPLATE_TEST_CASE("Event overview consumes unread frames once and keeps repeatable closed ranges",
                       "[overview-event]", Alarm, Sensitivity, Position) {
        OverviewFixture fixture;
        typename TestType::RecorderType recorder("task", "events");
        constexpr auto field = TestType::kField;
        CHECK(recorder.GetOverviewInfo().type == OverviewType::MsgOverviewMemDataTypeNone);

        recorder.OverviewRecordFrame(TestType::MakeFrame(9, 100));
        recorder.OverviewRecordFrame(TestType::MakeFrame(10, 101));
        recorder.OverviewRecordFrame(TestType::MakeFrame(11, 102, 2));
        recorder.OverviewRecordFrame(TestType::MakeFrame(12, 103));
        recorder.OverviewRecordFrame(TestType::MakeFrame(13, 104));

        const auto range = recorder.GetOverviewInfo(1, 10, 12);
        REQUIRE((range.*field).size() == 2);
        CHECK((range.*field)[0].index == 0);
        CHECK((range.*field)[1].index == 2);
        CHECK_FALSE((range.*field)[0].bMsgReq);

        const auto unread = recorder.GetOverviewInfo();
        CHECK(unread.name == "events");
        CHECK(unread.type == TestType::kType);
        REQUIRE((unread.*field).size() == 5);
        for (size_t i = 0; i < (unread.*field).size(); ++i) {
            CHECK((unread.*field)[i].index == 9 + static_cast<int64_t>(i));
            CHECK_FALSE((unread.*field)[i].bMsgReq);
        }

        const auto consumed = recorder.GetOverviewInfo();
        CHECK((consumed.*field).empty());
        CHECK(consumed.name == "events");
        CHECK(consumed.type == TestType::kType);

        const auto repeated_range = recorder.GetOverviewInfo(1, 10, 12);
        REQUIRE((repeated_range.*field).size() == 2);
        CHECK((repeated_range.*field)[0].index == 0);
        CHECK((repeated_range.*field)[1].index == 2);
        CHECK((repeated_range.*field)[0].bMsgReq);

        recorder.OverviewRecordFrame(TestType::MakeFrame(14, 105));
        const auto next = recorder.GetOverviewInfo();
        REQUIRE((next.*field).size() == 1);
        CHECK((next.*field).front().index == 14);
    }

    TEMPLATE_TEST_CASE("Event overview evicts by time window and capacity and handles timestamp rollback",
                       "[overview-event]", Alarm, Sensitivity, Position) {
        OverviewFixture fixture;
        typename TestType::RecorderType recorder("task", "events", 2, 100);
        constexpr auto field = TestType::kField;

        recorder.OverviewRecordFrame(TestType::MakeFrame(1, 1000));
        recorder.OverviewRecordFrame(TestType::MakeFrame(2, 1100));
        const auto at_limit = recorder.GetOverviewInfo(1, 0, 10);
        REQUIRE((at_limit.*field).size() == 2);

        recorder.OverviewRecordFrame(TestType::MakeFrame(3, 1100));
        const auto at_capacity = recorder.GetOverviewInfo(1, 0, 10);
        REQUIRE((at_capacity.*field).size() == 2);
        CHECK((at_capacity.*field).front().index == 2);
        CHECK((at_capacity.*field).back().index == 3);

        recorder.OverviewRecordFrame(TestType::MakeFrame(4, 1201));
        const auto expired = recorder.GetOverviewInfo(1, 0, 10);
        REQUIRE((expired.*field).size() == 1);
        CHECK((expired.*field).front().index == 4);

        recorder.OverviewRecordFrame(TestType::MakeFrame(5, 1202));
        recorder.OverviewRecordFrame(TestType::MakeFrame(1, 50));
        const auto restarted = recorder.GetOverviewInfo(1, 0, 10);
        REQUIRE((restarted.*field).size() == 1);
        CHECK((restarted.*field).front().index == 1);
        CHECK((restarted.*field).front().timestamp == 50);
    }

    TEMPLATE_TEST_CASE("Event overview appends JSON lines and overwrites the file when recording resumes",
                       "[overview-event]", Alarm, Sensitivity, Position) {
        OverviewFixture fixture;
        typename TestType::RecorderType recorder("task", "events");
        constexpr auto field    = TestType::kField;
        const auto first        = TestType::MakeFrame(1, 100);
        const auto skipped_file = TestType::MakeFrame(2, 101);
        const auto third        = TestType::MakeFrame(3, 102);
        const auto resumed      = TestType::MakeFrame(4, 103);

        fixture.config.SetOverviewStructureFile(true);
        recorder.OverviewRecordFrame(first);
        fixture.config.SetOverviewStructureFile(false);
        recorder.OverviewRecordFrame(skipped_file);
        fixture.config.SetOverviewStructureFile(true);
        recorder.OverviewRecordFrame(third);
        const auto contents = nlohmann::json(first).dump() + "\n" + nlohmann::json(third).dump() + "\n";
        CHECK(fixture.ReadFile() == contents);
        REQUIRE((recorder.GetOverviewInfo(1, 1, 3).*field).size() == 3);

        fixture.config.SetOverviewStructureRecord(false);
        SECTION("A read observes that recording was disabled") {
            CHECK(recorder.GetOverviewInfo().type == OverviewType::MsgOverviewMemDataTypeNone);
        }
        SECTION("A write observes that recording was disabled") {
            recorder.OverviewRecordFrame(resumed);
        }
        CHECK(fixture.ReadFile() == contents);

        fixture.config.SetOverviewStructureRecord(true);
        recorder.OverviewRecordFrame(resumed);
        CHECK(fixture.ReadFile() == nlohmann::json(resumed).dump() + "\n");
        const auto fresh = recorder.GetOverviewInfo();
        REQUIRE((fresh.*field).size() == 1);
        CHECK((fresh.*field).front().index == 4);
    }

}  // namespace
}  // namespace cosmo
