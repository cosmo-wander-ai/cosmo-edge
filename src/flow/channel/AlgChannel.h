// AlgChannel — per-channel orchestration of demuxer and decoder pipelines.

#pragma once

#include <functional>
#include <memory>
#include <shared_mutex>
#include <string>
#include <vector>

#include "flow/action/AlgActionBase.h"
#include "flow/channel/AlgChannelDecode.h"
#include "flow/channel/AlgChannelDemux.h"
#include "flow/channel/NativeFaceReservation.h"
#include "util/dto/CosmoFwd.h"

namespace cosmo {

class AlgChannel : public AlgActionBase {
    friend class TaskBase;

public:
    AlgChannel(const std::string& channel_id, const std::string& init_task_id, ActionNode& action,
               const std::string& url = "");
    ~AlgChannel();

    [[nodiscard]] bool Start() override;
    void Stop() override;

#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(COSMO_MEDIA_USE_AXERA_BACKEND)
    // Internal, task-lifetime reservation. It carries no model authority.
    bool ReserveNativeFace(const std::shared_ptr<const void>& token, const std::string& expected_task_id);
    bool ReleaseNativeFace(const std::shared_ptr<const void>& token);
#endif
    [[nodiscard]] bool IsStoppedForIdleCleanup() const;

    // dataType selects pre-decode (ChannelDataOrig: H.264/H.265) or post-decode data.
    bool RegistTaskQueue(AlgTaskUnit& param) override;
    bool RemoveTaskQueue(AlgTaskUnit& param) override;
    int ForceRemoveByTaskId(const std::string& target_task_id) override;

    void QueueStatus(std::vector<AlgActionDataQueueStatus>& que_status,
                     unsigned int duration_sec = 30) override;
    void ActionInfo(std::vector<ActionRuntimeInfo>& action_info) override;

    bool AddViewerPacketQueue(std::shared_ptr<AsyncQueue<VideoPacketPtr>> async_packet_queue);
    void RemoveViewerPacketQueue(std::shared_ptr<AsyncQueue<VideoPacketPtr>> async_packet_queue);
    bool AddViewerFrameQueue(const std::string& alg_id, AsyncQueue<VideoFramePtr>& async_frame_queue,
                             std::function<bool()> prepare_frame = {});
    void RemoveViewerFrameQueue(const std::string& alg_id);

    // Modify parameters incrementally on top of existing values.
    bool ModifyParam(const std::string& channel_id, const std::string& param_task_id,
                     std::vector<MsgDynamicKeyValue>& params) override;
    bool SetParam(const std::string& channel_id, const std::string& param_task_id,
                  std::vector<MsgDynamicKeyValue>& params) override;

    bool SetUrl(const std::string& url);
    bool SetVideoRepeatCount(int repeat_count);
    bool SetVideoFps(float fps);
    bool SetPollChannel(const std::string& channel_id);
    [[nodiscard]] std::string GetUrl() const;

    // Get codec extradata (avcC/hevcC) for SPS/PPS injection into RTMP viewers.
    [[nodiscard]] std::vector<uint8_t> GetCodecExtradata() const;
    [[nodiscard]] media::VideoCodecType GetCodecType() const;

    // Get stream fetch status.
    [[nodiscard]] util::ErrorEnum GetUrlStatus() const;
    [[nodiscard]] bool GetAttr(MsgCameraAttr& attr);
    [[nodiscard]] bool GetPreviewAttr(MsgCameraAttr& attr);

    [[nodiscard]] VideoFramePtr CaptureImage(int timeout_ms = 3000);

    [[nodiscard]] bool GetFrameInfo(bool& is_live, int64_t& index, int64_t& pts, int64_t& frame_size,
                                    std::string& stream_url);

    bool AddTask(const std::string& new_task_id);
    // Returns false if removal was rejected; empty reports whether channel can be deleted.
    bool RmvTask(const std::string& target_task_id, bool& empty);

    [[nodiscard]] std::vector<std::string> GetTasks() const;

    [[nodiscard]] bool IsDataActive() const;

    // Get demux and decode duration info.
    std::vector<std::pair<std::string, util::DurationStatInfo>> GetChannelDurations(int durationMs = 5000) {
        return {{"Decode", decoder_.GetDurationInfo(durationMs)}};
    }

    // frameSeq: frame sequence (input)
    // frameTimestamp: timestamp (input)
    // startFrameSeq: start frame sequence (output)
    bool RecordMp4(RecordParam& record_param);

    void Quit();

private:
#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(COSMO_MEDIA_USE_AXERA_BACKEND)
    [[nodiscard]] bool IsReservedCameraMetadataTask(const std::string& task_id) const;
#endif
#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(COSMO_MEDIA_USE_AXERA_BACKEND)
    bool MarkCameraOwnedTask(const std::string& task_id);
    bool OnlySampledOrMetadataConsumers();
    bool PromoteSampledStream(std::unique_lock<std::shared_mutex>& lock);
#endif
    mutable std::shared_mutex mtx_;
    // Serializes start/stop operations without holding mtx_ during worker joins.
    std::mutex lifecycle_mtx_;
    bool lifecycle_transition_{false};
    std::atomic<bool> base_worker_stopped_{true};
    std::atomic<bool> demux_worker_stopped_{true};
    std::atomic<bool> decoder_worker_stopped_{true};

    std::string sub_channel_id_;  // Actual channel ID for polling tasks
    std::string url_;
    bool is_started_{false};
#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(COSMO_MEDIA_USE_AXERA_BACKEND)
    NativeFaceReservation native_face_reservation_;
    std::string camera_owned_task_;
    size_t active_capture_requests_{0};
#endif
    std::vector<std::string> tasks_;
    AlgTaskUnit regist_task_;
    AlgChannelDemux demuxer_;   // FFmpeg demux
    AlgChannelDecode decoder_;  // Video decode
};
using AlgChannelPtr = std::shared_ptr<AlgChannel>;
}  // namespace cosmo
