// StreamViewerOverview.cc — Core coordination for StreamViewerOverview.
// Manages frame lifecycle, cache management, and orchestration of
// data collection (StreamViewerLiveData.cc) and rendering (StreamViewerDraw.cc).

#include "flow/stream/StreamViewerOverview.h"

#include <algorithm>
#include <chrono>
#include <exception>

#include "flow/common/FlowTaskUtil.h"
#include "flow/stream/StreamViewerOverviewTypes.h"
#include "media/PreviewPipelineMetrics.h"
#include "service/detail/ServiceRegistry.h"
#include "service/media/IVideoFrameOSD.h"
#include "util/Log.h"

namespace cosmo {

namespace {
    void ReportPreviewOsdFailure(const std::string& channelId, const std::string& algorithmId,
                                 const char* stage, const char* detail) noexcept {
        // An allocation failure may also make the logger allocate and throw.
        // Never let error reporting turn a recoverable preview failure into
        // std::terminate from an OSD session guard destructor.
        try {
            LOG_ERRO("OSD {} failed for channel:{} algorithm:{}; frame overlay may be incomplete: {}", stage,
                     channelId, algorithmId, detail);
        } catch (...) {
        }
    }
}  // namespace

StreamViewerOverview::~StreamViewerOverview() {
    LOG_INFO("{} Alg:{} Delete", channel_id_, alg_id_);
}

StreamViewerOverview::StreamViewerOverview(const std::string& channelId, const std::string& algId,
                                           uint64_t timedPreviewToken)
    : channel_id_(std::move(channelId)), alg_id_(std::move(algId)), timed_preview_token_(timedPreviewToken) {
    task_id_ = ChannelAlgIdToTaskId(channel_id_, alg_id_);
    LOG_INFO("{} Alg:{} Task:{} Init", channel_id_, alg_id_, task_id_);
}

VideoFramePtr StreamViewerOverview::HandFrame(VideoFramePtr frame) {
    debug_info_.recvFrames += 1;
    // no overlay algorithm
    if (alg_id_.empty()) {
        return frame;
    }

    // invalid frame
    if (!VideoFrameValid(frame)) {
        return frame;
    }

    fresh_frame_identity_.index       = frame->GetFrameIndex();
    fresh_frame_identity_.streamIndex = frame->GetStreamIndex();
    fresh_frame_identity_.timestamp   = frame->GetTimestamp();
    // All algorithm previews match the current frame to available results, including offline video.
    auto overViewFrame =
        service::ServiceRegistry::Instance().Get<service::IVideoFrameOSD>().CopyJpegSrcFrame(frame);
    if (!VideoFrameValid(overViewFrame)) {
        return nullptr;
    }
    frame_identity_.index       = overViewFrame->GetFrameIndex();
    frame_identity_.streamIndex = overViewFrame->GetStreamIndex();
    frame_identity_.timestamp   = overViewFrame->GetTimestamp();
    auto osdStart               = std::chrono::steady_clock::now();
    HandOverview(overViewFrame);
    auto osdEnd = std::chrono::steady_clock::now();
    const auto osd_nanoseconds =
        std::chrono::duration_cast<std::chrono::nanoseconds>(osdEnd - osdStart).count();
    media::GetPreviewPipelineMetrics().RecordOsdFrame(static_cast<uint64_t>(osd_nanoseconds));
    media::GetPreviewPipelineMetrics().RecordTimedOsd(timed_preview_token_,
                                                      static_cast<uint64_t>(osd_nanoseconds));
    debug_info_.sendFrames += 1;
    return overViewFrame;
}

void StreamViewerOverview::HandOverview(VideoFramePtr frame) {
    try {
        HandLiveOverview(frame);
    } catch (const std::exception& error) {
        ReportPreviewOsdFailure(channel_id_, alg_id_, "render", error.what());
    } catch (...) {
        ReportPreviewOsdFailure(channel_id_, alg_id_, "render", "unknown exception");
    }
    hand_data_count_++;
}

void StreamViewerOverview::OldLocalData() {
    infos_.alarmOverviews.erase(std::remove_if(infos_.alarmOverviews.begin(), infos_.alarmOverviews.end(),
                                               [&](const StreamOverviewAlarmInfo& a) {
                                                   return (a.timestamp + 3000) < frame_identity_.timestamp;
                                               }),
                                infos_.alarmOverviews.end());

    while (infos_.overviews.size() > frame_size_) {
        infos_.overviews.erase(infos_.overviews.begin());
    }
    // clean up expired EMA smooth cache (time-based, frame-rate independent)
    for (auto it = smoothed_boxes_.begin(); it != smoothed_boxes_.end();) {
        if (frame_identity_.timestamp > it->second.lastSeenTimestamp + kSmoothExpireMs) {
            it = smoothed_boxes_.erase(it);
        } else {
            ++it;
        }
    }
}

void StreamViewerOverview::HandLiveOverview(VideoFramePtr frame) {
    if (0 == hand_data_count_ % 3) {
        width_  = frame->GetWidth();
        height_ = frame->GetHeight();
        LiveDataToLocal();
        OldLocalData();
    }

    auto info = GetOverviewDataFromLocal(frame);

    // One complete OSD session is serialized by the service because its media
    // backend owns mutable per-session frame state.
    auto& osd = service::ServiceRegistry::Instance().Get<service::IVideoFrameOSD>();
    if (!osd.BeginOSD(frame)) {
        LOG_WARN("OSD session rejected for channel:{} algorithm:{}", channel_id_, alg_id_);
        return;
    }
    struct OsdSessionGuard {
        service::IVideoFrameOSD& osd;
        const std::string& channelId;
        const std::string& algorithmId;
        ~OsdSessionGuard() noexcept {
            try {
                osd.EndOSD();
            } catch (const std::exception& error) {
                ReportPreviewOsdFailure(channelId, algorithmId, "flush", error.what());
            } catch (...) {
                ReportPreviewOsdFailure(channelId, algorithmId, "flush", "unknown exception");
            }
        }
    } osd_session{osd, channel_id_, alg_id_};
    FrameOverview(frame, info);
    UpdateActionDuration(frame);
}

}  // namespace cosmo
