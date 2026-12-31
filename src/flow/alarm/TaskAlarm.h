// TaskAlarm.h — Alarm terminal node: pushes alarms directly.
//
// Implementation partitions (methods declared here, defined in separate .cc):
//   TaskAlarmEventBuilder.cc  — alarm event construction and dispatch
//   TaskAlarmHandler.cc       — alarm handling, tracking, area combination
//   TaskAlarmLlmReview.cc     — LLM-based alarm review
//   TaskAlarmMedia.cc         — video recording and trajectory overlay
//   TaskAlarmPicture.cc       — alarm picture generation
//   TaskAlarmUpload.cc        — image and feature upload

#pragma once

#include <chrono>
#include <functional>
#include <list>
#include <memory>
#include <string>
#include <vector>

#include "flow/action/AlgActionBase.h"
#include "flow/alarm/AlarmVisualPlan.h"
#include "flow/alarm/LayaShadowObserver.h"
#include "flow/alarm/TaskAlarmSuppression.h"
#include "flow/channel/AlgChannel.h"
#include "flow/common/AlgDataQueueDistributor.h"
#include "flow/overview/OverviewRecordAlarmRst.h"
#include "flow/qwen3vl/OpenAiVlmClient.h"
#include "flow/task/TaskBaseParam.h"
#include "media/VideoFrame.h"
#include "util/AlarmImagePrivacy.h"
#include "util/MsgDynamicElement.h"
#include "util/dto/ClientMsgEvent.h"

namespace cosmo {
struct TaskAlarmParam {
    util::AlarmImagePrivacy imagePrivacy;
    int alarmInterval{-1};                   // Alarm interval, -1 means no limit
    int targetAlarmInterval{-1};             // Per-target alarm interval, -1 means no limit
    int targetAlarmCount{0};                 // Per-target alarm count, 0 means no limit
    bool restrainSwitch{false};              // Stationary target dedup switch
    float overlapRate{0.0};                  // Stationary target overlap ratio
    int restrainTime{0};                     // Stationary target dedup duration (hours)
    bool overlayTrajectory{false};           // Overlay trajectory
    bool realtimeEventRecordType{false};     // Whether periodic events record video
    bool triggerEventRecordType{true};       // Whether triggered events record video
    float faceScaleParam{1.0};               // Face detection crop scale factor
    std::string taskId;                      // Polling task ID
    std::string videoChannelId;              // Polling task channel ID
    std::string layaReviewMode{"disabled"};  // disabled, observe, review (experimental)
    bool enableLlmReview{false};             // LLM review switch (matches old a9313d10)
    std::string llmAtomicCode;               // Qwen3VL atomic algorithm code
    std::string llmReviewContent;  // User-defined review content (e.g. "flame", "person without helmet")
    OpenAiVlmConfig llmOpenAiConfig;
};
// Alarm is the terminal node — pushes alarms directly, no downstream queue needed
class TaskAlarm : public AlgActionBase, public TaskAlarmSuppression {
public:
    using NowFunction = std::function<std::chrono::steady_clock::time_point()>;
    TaskAlarm(const std::string& channelId, const std::string& taskId, ActionNode& action,
              NowFunction now = std::chrono::steady_clock::now);
    ~TaskAlarm();
    [[nodiscard]] bool Start() override;
    void Stop() override;

    void QueueStatus(std::vector<AlgActionDataQueueStatus>& queStatus,
                     unsigned int durationSec = 30) override;
    void ActionInfo(std::vector<ActionRuntimeInfo>& actionInfo) override;

    // Task topology must be configured before enabled privacy may emit images.
    void ConfigurePrivacyDetectors(const std::vector<std::string>& detectorIds);

    // Modify parameters — incremental update on existing params
    bool ModifyParam(const std::string& channelId, const std::string& taskId,
                     std::vector<MsgDynamicKeyValue>& params) override;
    // Set parameters — clear previous params and apply full replacement
    bool SetParam(const std::string& channelId, const std::string& taskId,
                  std::vector<MsgDynamicKeyValue>& params) override;
    // Set areas — clear previous areas and apply full replacement
    bool SetArea(const std::string& channelId, const std::string& taskId, std::vector<MsgTaskArea>& areas,
                 std::vector<MsgTaskArea>& shieldedAreas) override;
    void HandFrame(AlgDataPtr algData) override;

    // Get overlay information
    MsgOverviewMem GetOverviewInfo(const std::string& channelId, const std::string& taskId,
                                   int64_t streamIndex = -1, int64_t from = -1, int64_t to = -1) override;

    // Clear per-run alarm tracking state on task restart (switch ON/OFF).
    // Otherwise stale per-target alarm counts from m_mapAlarmIdStatus can
    // suppress all future alarms when targetAlarmCount is configured.
    void ResetStateOnRestart() override;

    // Number of alarm triggers
    size_t GetAlarmTriggerCnt() {
        return m_handleFrames;
    };
    // Actual alarm count
    size_t GetAlarmRealCnt() {
        return m_alarmCount;
    };

private:
    class AlarmIdData;
    class AreaIdData;
    bool FillAlarmData(AlgDataPtr algData);

    // Extracted helpers for FillAlarmData (DEBT-C08)
    bool ShouldFilterTargetAlarm(const AlgDataPtr& algData, const DataAlarmUnit& alarmUnit,
                                 AlarmIdData& idData, MsgRecAlarm& recAlarmData, bool withinTargetInterval,
                                 TaskAlarmSuppression* stagedSuppression);
    CMsgOnEventsReq BuildBaseEventData(const AlgDataPtr& algData, const DataAlarmUnit& alarmUnit);
    void AttachAlarmMedia(CMsgOnEventsReq& eventData, const AlgDataPtr& algData, DataAlarmUnit& alarmUnit);
    void FillEventProperty(CMsgOnEventsReq& eventData, AlgDataPtr& algData, DataAlarmUnit& alarmUnit,
                           AlarmIdData& idData);
    void DispatchAlarmEvent(CMsgOnEventsReq& eventData);
    std::string RecordMp4(int targetId, const std::string& recordId, const int64_t& frameSeq,
                          const int64_t& streamIndex, const int64_t& frameTimestamp, std::string jsonUrl,
                          const std::string& jsonPath, RetroDirect retroDirect, std::string& overviewUrl);
    std::string RecordVideoJson(CMsgOnEventsReq& event);
    bool AnalysisKey(MsgDynamicKeyValue& param);

    std::vector<MsgTaskArea> GetAreas();
    MsgTaskArea GetArea(const std::string& areaId);
    std::vector<std::pair<util::Point, util::Point>> GetBoxLines(util::Box box, int width, int height);

    // Get trajectory lines
    std::vector<std::pair<util::Point, util::Point>> GetTrajectory(DataAlarmUnit& alarmUnit);
    util::Point GetPos(const util::Box& box, TargetPosition targetPos);

    void HandBestInfoPicture(CMsgOnEventsReq& msg, AlgDataPtr algData, DataAlarmUnit& alarmUnit,
                             const util::AlarmImagePrivacy& privacy,
                             const std::vector<std::string>& expectedDetectors, int pictureQuality);
    void HandPicture(CMsgOnEventsReq& msg, AlgDataPtr algData, DataAlarmUnit& alarmUnit);
    void HandPictureImpl(CMsgOnEventsReq& msg, AlgDataPtr algData, DataAlarmUnit& alarmUnit);
    void UploadImage(CMsgOnEventsReq& msg, std::vector<uint8_t>& data, const std::string& url,
                     const std::string& sign);

    // LLM review (uses ILlmInferService)
    struct LlmReviewResult {
        bool parseSuccess{false};
        bool is_valid{true};
    };
    bool IsTypedAlarmProvider() const;
    void InvalidateVisualAlarmPlan();
    void RebuildVisualAlarmPlan();
    void CaptureVisualAlarmCandidates(const AlgDataPtr& data);
    std::vector<bool> ReviewVisualAlarmEvent(const CMsgOnEventsReq& event, DataAlarmUnit& unit,
                                             const VideoFramePtr& frame);
    bool InitLlmReviewer();
    std::string BuildLlmReviewPrompt(const DataAlarmUnit& alarmUnit);
    LlmReviewResult ParseLlmReviewResult(const std::string& text);
    bool LlmReviewAlarm(const DataAlarmUnit& alarmUnit, const VideoFramePtr& frame);
    bool ReviewLayaEvent(const CMsgOnEventsReq& event, const DataAlarmUnit& alarmUnit,
                         const VideoFramePtr& frame, bool review, bool stored = true);
    void ObserveLayaShadow(const DataAlarmUnit& alarmUnit, const VideoFramePtr& frame);
    std::shared_ptr<LayaShadowRun> m_layaShadowRun;
    std::mutex m_layaShadowLifecycle;

    bool HandFace(CMsgOnEventsReq& msg, AlgDataPtr algData, DataAlarmUnit& alarmUnit);
    void HandBodyPicture(CMsgOnEventsReq& msg, DataAlarmUnit& alarmUnit, AlarmIdData& alarmIdData);
    void HandBodyFeature(CMsgOnEventsReq& msg, AlgDataPtr algData, DataAlarmUnit& alarmUnit,
                         AlarmIdData& alarmIdData);
    std::string UploadFeature(const std::string& recordId, AiFeature& data, const std::string& url);

    void TrackAdd(AlgDataPtr algData);
    void TrackOld(AlgDataPtr algData);
    bool TrackIsDispare(AlgDataPtr algData, int trackId);

    std::pair<bool, DataAlarmUnit> findAssoAreaAlarm(const std::string& alarmFlowActionId,
                                                     const std::deque<DataAlarmUnit>& alarms,
                                                     const std::vector<MsgTaskArea>& assoAreas,
                                                     unsigned int multiAlarms);
    DataAlarmUnit AlarmDataCombineAlarm(DataAlarmUnit alarm, DataAlarmUnit assoAlarm);
    std::deque<DataAlarmUnit> AlarmDataCombineWithAsso(AlgDataPtr algData);
    std::deque<DataAlarmUnit> AlarmDataCombineNoAsso(AlgDataPtr algData);
    void AlarmDataCombine(AlgDataPtr algData);

    bool EventRecord(CMsgOnEventsReq& eventData);

    std::string GetJpgFileName(CMsgOnEventsReq& msg, const std::string& sign, bool needPath = true);

    std::string GetChannelName() const;
    std::string GetAlgCategory() const;
    std::string GetAlgId() const;
    std::string GetAlgName() const;

    size_t m_filterFrames{0};
    size_t m_handleFrames{0};
    std::atomic<size_t> m_alarmCount{0};
    NowFunction m_now;
    std::chrono::steady_clock::time_point m_lastAlarmTime;
    bool m_trackAreaTargets{true};  // Legacy nodes without an explicit mode use the incoming track IDs.
    OnEventsPropertyType m_propertyType{OnEventsPropertyType::None};  // Property type
    TaskAlarmParam m_param;
    std::vector<std::string> m_privacyExpectedDetectors;
    TaskAlarmParam m_defaultParam;
    VisualParameters m_visualParameters;
    VisualParameters m_defaultVisualParameters;
    std::shared_ptr<AlarmVisualPlan> m_visualAlarmPlan;
    mutable std::mutex m_alarmWorkMutex;
    std::atomic<bool> m_alarmStopped{false};
    TaskBaseArea m_taskArea;
    bool m_areaHaveAsso{false};    // Whether any area has associated areas
    bool m_areaAssoIsArea{false};  // Associated area is a region (not a line), requires association on alarm
    std::map<unsigned, AlarmIdData> m_mapAlarmIdStatus;
    std::map<std::string, AreaIdData> m_mapAreaIdStatus;

    OverviewRecordAlarmRst m_overviewRecInst;
    AlgChannelPtr m_channelPtr{nullptr};
    int m_width{-1};
    int m_height{-1};
};
using TaskAlarmPtr = std::shared_ptr<TaskAlarm>;
}  // namespace cosmo
