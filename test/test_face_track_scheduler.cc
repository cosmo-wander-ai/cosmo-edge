#include <chrono>
#include <string>
#include <vector>

#include "catch_amalgamated.hpp"
#include "flow/recognizer/AiRecognizer.h"
#include "flow/recognizer/FaceTrackScheduler.h"

namespace {
using namespace std::chrono_literals;
using cosmo::AiDetectRstEl;
using cosmo::FaceTrackScheduler;
constexpr FaceTrackScheduler::TimePoint start{10s};

AiDetectRstEl Face(int id, float quality = 0.8f) {
    AiDetectRstEl face;
    face.trackId     = id;
    face.trackIdInfo = std::to_string(id);
    face.trackStatus = cosmo::AITrackingStatus::TRACKING;
    for (int i = 0; i < 3; ++i) {
        cosmo::AiConfidence score;
        score.label      = "faceBlur" + std::to_string(i);
        score.confidence = i == 2 ? quality : (1.0f - quality) / 2;
        face.classifyRst.push_back(score);
    }
    return face;
}
cosmo::AiDetectMatchHighScoreInfo Result(const std::string& id) {
    cosmo::AiDetectMatchHighScoreInfo result;
    result.setPicCount = 300;
    result.person_id   = id.empty() ? "closest-below-threshold" : id;
    result.matched     = !id.empty();
    return result;
}
}  // namespace

TEST_CASE("Track scheduling is selected by video face workflow across backends", "[face-track]") {
    cosmo::AiRecognizerAlgParam param;
    cosmo::AlgData frame;
    CHECK_FALSE(param.UseTrackScheduling(frame));
    frame.bHaveTrack = true;
    CHECK(param.UseTrackScheduling(frame));
    frame.bHaveRelated = true;
    CHECK_FALSE(param.UseTrackScheduling(frame));
    frame.bHaveRelated = false;
    frame.SetTaskResult(cosmo::AlgDataType::TaskDataFaceLogic,
                        std::make_shared<cosmo::DataDetTrackClassify>());
    CHECK_FALSE(param.UseTrackScheduling(frame));
    frame.taskResults.clear();
    for (auto type : {cosmo::FeatureInputType::Body, cosmo::FeatureInputType::Things,
                      cosmo::FeatureInputType::BodyNoCompare}) {
        param.feature_input = type;
        CHECK_FALSE(param.UseTrackScheduling(frame));
    }
}

TEST_CASE("Face tracks wait for a usable face and confirm two matching observations", "[face-track]") {
    FaceTrackScheduler scheduler;
    auto face = Face(1);
    CHECK(scheduler.Select({Face(1, 0.4f)}, 1, start).empty());
    CHECK(scheduler.Select({face}, 1, start + 100ms).size() == 1);
    CHECK_FALSE(scheduler.Confirm(face, Result("person")));
    CHECK(scheduler.Select({face}, 1, start + 599ms).empty());
    REQUIRE(scheduler.Select({face}, 1, start + 600ms).size() == 1);
    CHECK(scheduler.Confirm(face, Result("person")));
    CHECK(scheduler.Select({Face(1, 0.85f)}, 1, start + 1200ms).empty());
    REQUIRE(scheduler.Select({Face(1, 0.95f)}, 1, start + 1300ms).size() == 1);
    CHECK_FALSE(scheduler.Confirm(face, Result("another")));
}

TEST_CASE("Recognition scheduling keeps distinct people independent and caps retries", "[face-track]") {
    FaceTrackScheduler scheduler;
    const auto first  = Face(1);
    const auto second = Face(2);
    REQUIRE(scheduler.Select({first}, 1, start).size() == 1);
    CHECK_FALSE(scheduler.Confirm(first, Result("A")));
    auto selected = scheduler.Select({first, second}, 1, start + 200ms);
    REQUIRE(selected.size() == 1);
    CHECK(selected.front().trackId == 2);
    CHECK_FALSE(scheduler.Confirm(second, Result("A")));
    REQUIRE(scheduler.Select({second, first}, 1, start + 800ms).size() == 2);
    CHECK_FALSE(scheduler.Confirm(first, Result("B")));
    CHECK_FALSE(scheduler.Confirm(second, Result("")));
    REQUIRE(scheduler.Select({second, first}, 1, start + 1400ms).size() == 2);
    CHECK(scheduler.Confirm(first, Result("B")));
    CHECK_FALSE(scheduler.Confirm(second, Result("A")));
    for (int n = 2; n <= 6; ++n)
        CHECK(scheduler.Select({first, second}, 1, start + std::chrono::seconds(n)).empty());
    REQUIRE(scheduler.Select({first, second}, 1, start + 6400ms).size() == 2);
    CHECK_FALSE(scheduler.Confirm(first, Result("B")));
}

TEST_CASE("Face tracks discard stale identities on loss, reuse, restart or stream changes", "[face-track]") {
    FaceTrackScheduler scheduler;
    auto face = Face(1);
    REQUIRE(scheduler.Select({face}, 1, start).size() == 1);
    CHECK_FALSE(scheduler.Confirm(face, Result("A")));
    int stream = 1;
    auto now   = start + 200ms;
    SECTION("disappeared") {
        CHECK(scheduler.Select({}, stream, start + 100ms).empty());
    }
    SECTION("track lost") {
        auto lost        = face;
        lost.trackStatus = cosmo::AITrackingStatus::LOSS;
        CHECK(scheduler.Select({lost}, stream, start + 100ms).empty());
    }
    SECTION("numeric ID reused") {
        face.trackIdInfo = "new-trajectory";
    }
    SECTION("reconnected") {
        stream = 2;
    }
    SECTION("timestamp regressed") {
        now = start - 1s;
    }
    SECTION("gap without any input") {
        now = start + 3s;
    }
    SECTION("reset between inference and comparison") {
        scheduler.Reset();
        CHECK_FALSE(scheduler.Confirm(face, Result("A")));
    }
    CHECK(scheduler.Select({face}, stream, now).size() == 1);
    CHECK_FALSE(scheduler.Confirm(face, Result("A")));
}

TEST_CASE("Filtered targets do not consume an attempt and untracked faces bypass scheduling",
          "[face-track]") {
    FaceTrackScheduler scheduler;
    auto tracked    = Face(5);
    tracked.bFilter = true;
    auto untracked  = Face(-1);
    untracked.trackIdInfo.clear();
    auto selected = scheduler.Select({tracked, untracked}, 1, start);
    REQUIRE(selected.size() == 1);
    CHECK(selected.front().trackId == -1);
    CHECK(scheduler.Confirm(untracked, Result("known")));
    CHECK(scheduler.Confirm(untracked, Result("")));
    tracked.bFilter = false;
    tracked.classifyRst.clear();
    CHECK(scheduler.Select({tracked, untracked}, 1, start + 200ms).size() == 2);
}

TEST_CASE("Five FPS track replay limits model calls without losing new arrivals", "[face-track]") {
    FaceTrackScheduler scheduler;
    int confirmed = 0;
    int calls     = 0;
    for (int i = 0; i < 26; ++i) {
        const auto selected = scheduler.Select({Face(1), Face(2)}, 1, start + i * 200ms);
        for (const auto& face : selected) {
            ++calls;
            const auto result = Result(face.trackId == 1 ? "person" : "");
            if (scheduler.Confirm(face, result) && result.matched)
                ++confirmed;
        }
    }
    CHECK(calls == 5);
    CHECK(confirmed == 1);
}

TEST_CASE("A rejected candidate or an empty search cannot confirm a person", "[face-track]") {
    FaceTrackScheduler scheduler;
    auto face      = Face(13);
    auto unmatched = Result("");
    REQUIRE(scheduler.Select({face}, 1, start).size() == 1);
    CHECK_FALSE(scheduler.Confirm(face, unmatched));
    REQUIRE(scheduler.Select({face}, 1, start + 500ms).size() == 1);
    SECTION("non-match mode needs repeated negative evidence") {
        auto other      = unmatched;
        other.person_id = "other";
        CHECK(scheduler.Confirm(face, other));
    }
    SECTION("a positive match cannot inherit a below-threshold candidate") {
        CHECK_FALSE(scheduler.Confirm(face, Result(unmatched.person_id)));
    }
    SECTION("a missing feature or empty library is not a rejection") {
        unmatched.setPicCount = 0;
        CHECK_FALSE(scheduler.Confirm(face, unmatched));
        REQUIRE(scheduler.Select({face}, 1, start + 1s).size() == 1);
        CHECK_FALSE(scheduler.Confirm(face, Result("")));
    }
}
