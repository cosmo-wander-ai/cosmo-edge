// AlgChannelDemux — channel demuxer lifecycle and stream distribution.

#include "flow/channel/AlgChannelDemux.h"

#include <algorithm>

#include "flow/channel/VideoEofPolicy.h"
#include "service/detail/ServiceRegistry.h"
#include "service/event/IEventNotifier.h"
#include "service/onvif/IOnvifService.h"
#include "service/system/IConfigReadService.h"
#include "service/task/ITaskChannel.h"
#include "util/Log.h"
#include "util/ProcessShutdown.h"
#include "util/TimeUtil.h"
#include "util/TimingConstants.h"
#include "util/dto/ActionCodes.h"

namespace chrono = std::chrono;

static constexpr const char* kTag = "ChannelDemux ";
namespace cosmo {

AlgChannelDemux::~AlgChannelDemux() {
    Stop();
    LOG_INFO("{}:{} Delete", kTag, channel_id_);
    ClearLastFrame();
}

AlgChannelDemux::AlgChannelDemux(const std::string& channel_id, const std::string& url)
    : AlgDataQueueDistributor(channel_id + " Demux"),
      util::Thread(channel_id + " Demux"),
      channel_id_(channel_id),
      url_(url),
      recorder_(std::make_shared<AlgChannelMp4>(channel_id)),
      duration_stat_(channel_id + " Demux") {
    action_status_    = util::ErrorEnum::ActionReady;
    status_.status    = service::camera::AlgDemuxStatus::AlgDemuxInit;
    status_.timePoint = chrono::steady_clock::now();
    LOG_INFO("{}:{} Init", kTag, channel_id_);
}

bool AlgChannelDemux::SetUrl(const std::string& url) {
    if (url.empty())
        return false;
    if (url_ == url && url.rfind("onvif://", 0) == 0) {
        // A running worker detects profile edits by revision. For a stopped
        // channel the previous failure must not follow the replacement stream.
        std::lock_guard<std::mutex> lock(lifecycle_mtx_);
        if (!is_running_.load() &&
            service::ServiceRegistry::Instance().Get<service::IOnvifService>().Revision(url_) !=
                onvif_revision_) {
            open_failed_count_ = 0;
            SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxInit);
        }
        return true;
    }
    if (url_ != url) {
        LOG_INFO("{}:{} URL changed", kTag, channel_id_);
        url_              = url;
        is_url_changed_   = true;
        video_read_count_ = 0;
        ClearLastFrame();
    }
    return true;
}

bool AlgChannelDemux::SetVideoRepeatCount(int repeat_count) {
    if (video_repeat_count_ != repeat_count) {
        LOG_INFO("{}:{} VideoRepeatCount Change From {} To {}", kTag, channel_id_, video_repeat_count_,
                 repeat_count);
        video_repeat_count_ = repeat_count;
    }
    return true;
}

bool AlgChannelDemux::SetForStartTask() {
    if ((!IsLiveStream()) && (service::camera::AlgDemuxStatus::AlgDemuxReadEnd == status_.status)) {
        video_read_count_ = 0;
        is_need_repeat_   = true;
    }
    return true;
}

void AlgChannelDemux::AddViewerPacketQueue(std::shared_ptr<AsyncQueue<VideoPacketPtr>> async_packet_queue) {
    std::lock_guard<std::shared_mutex> lock(demux_mtx_);
    if (!async_packet_queue) {
        return;
    }
    auto it = std::find(async_packet_queues_.begin(), async_packet_queues_.end(), async_packet_queue);
    if (it == async_packet_queues_.end()) {
        async_packet_queues_.push_back(async_packet_queue);
    }
}

void AlgChannelDemux::RemoveViewerPacketQueue(
    std::shared_ptr<AsyncQueue<VideoPacketPtr>> async_packet_queue) {
    std::lock_guard<std::shared_mutex> lock(demux_mtx_);
    async_packet_queues_.erase(
        std::remove(async_packet_queues_.begin(), async_packet_queues_.end(), async_packet_queue),
        async_packet_queues_.end());
}

bool AlgChannelDemux::SetVideoFps(float fps) {
    demuxer_.SetForceFps(fps);
    return true;
}

bool AlgChannelDemux::SetPollChannel(const std::string& channel_id) {
    if (poll_channel_id_ != channel_id) {
        LOG_INFO("{}:{} PollChannel Change From {} To {}", kTag, channel_id_, poll_channel_id_, channel_id);
        poll_channel_id_ = channel_id;
    }
    return true;
}

void AlgChannelDemux::Start() {
    std::lock_guard<std::mutex> lock(lifecycle_mtx_);
    if (util::ProcessShutdown::Requested())
        return;
    if (is_running_.exchange(true)) {
        LOG_INFO("{}:{} Already Running", kTag, channel_id_);
        return;
    }
    ResetDistributor();
    demuxer_.ResetCancellation();
    action_status_ = util::ErrorEnum::ActionStart;
    if (!start()) {
        is_running_    = false;
        action_status_ = util::ErrorEnum::ActionStop;
        LOG_ERRO("{}:{} Start failed: previous thread still joinable", kTag, channel_id_);
        return;
    }
}

void AlgChannelDemux::Stop() {
    std::lock_guard<std::mutex> lock(lifecycle_mtx_);
    LOG_INFO("{}:{} Wait To Stop", kTag, channel_id_);
    if (!is_running_.exchange(false)) {
        LOG_INFO("{}:{} Already Stopped", kTag, channel_id_);
        return;
    }
    // Interrupt FFmpeg before joining, without freeing its live context.
    demuxer_.RequestStop();
    stop();
    // Reset is_need_repeat_ before CloseStream. Otherwise
    // CloseStream → demuxer_.CloseStream(is_need_repeat_=true) skips closing the
    // FFmpeg context (repeat mode keeps it open for local files), causing the
    // old context to leak on the next OpenStream.
    is_need_repeat_   = false;
    video_read_count_ = 0;
    CloseStream();
    ClearLastFrame();
    action_status_ = util::ErrorEnum::ActionStop;
}

bool AlgChannelDemux::OpenStream() {
    if (!is_running_.load() || util::ProcessShutdown::Requested())
        return false;
    if (url_.size() < 7) {
        action_status_ = util::ErrorEnum::DemuxOpenInvalidUrl;
        SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxInvalidUrl);
        return false;
    }

    const bool is_onvif = url_.rfind("onvif://", 0) == 0;
    // ONVIF uses bounded retries in its source service; credential changes bypass its backoff.
    if (!is_onvif && service::camera::AlgDemuxStatus::AlgDemuxOpenUnauthorized == status_.status) {
        if (!is_url_changed_) {
            auto now = chrono::steady_clock::now();
            if (chrono::duration_cast<chrono::seconds>(now - status_.timePoint).count() < 30 * 60) {
                return false;
            }
        }
    }
    std::string media_url = url_;
    if (is_onvif) {
        auto& source = service::ServiceRegistry::Instance().Get<service::IOnvifService>();
        if (open_failed_count_ > 0 && open_failed_count_ % 3 == 0)
            source.Invalidate(url_);
        auto resolved = source.Resolve(url_, is_running_);
        if (resolved.mediaUrl.empty()) {
            // A scheduled backoff did not attempt another connection. Keep the
            // actual media error visible until a new attempt or configuration.
            const bool waiting  = resolved.error == "busy" && resolved.revision == onvif_revision_;
            const auto previous = status_.status.load();
            if (waiting && previous == service::camera::AlgDemuxStatus::AlgDemuxRtspServerError) {
                action_status_ = util::ErrorEnum::RtspServerError;
                return false;
            }
            const bool unauthorized =
                resolved.error == "unauthorized" ||
                (waiting && previous == service::camera::AlgDemuxStatus::AlgDemuxOpenUnauthorized);
            if (unauthorized)
                action_status_ = util::ErrorEnum::DemuxOpenStreamUnauthorized;
            else if (resolved.error != "busy")
                action_status_ = util::ErrorEnum::DemuxOpenStreamFail;
            SetStatusInfo(unauthorized ? service::camera::AlgDemuxStatus::AlgDemuxOpenUnauthorized
                                       : service::camera::AlgDemuxStatus::AlgDemuxOpenFailed);
            return false;
        }
        onvif_revision_ = resolved.revision;
        media_url       = std::move(resolved.mediaUrl);
    }
    if (!is_running_.load() || util::ProcessShutdown::Requested())
        return false;
    demuxer_.SetFile(media_url);
    read_frames_    = 0;
    is_url_changed_ = false;
    auto ret        = demuxer_.OpenStream(is_need_repeat_);
    if (util::ErrorEnum::Success != ret) {
        EndPendingLocalRepeat();
        if (util::ErrorEnum::DemuxOpenStreamUnauthorized == ret) {
            action_status_ = util::ErrorEnum::DemuxOpenStreamUnauthorized;
            SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxOpenUnauthorized);
        } else if (util::ErrorEnum::RtspServerError == ret) {
            action_status_ = ret;
            SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxRtspServerError);
        } else {
            action_status_ = util::ErrorEnum::DemuxOpenStreamFail;
            SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxOpenFailed);
        }
        return false;
    }

    if (util::ErrorEnum::Success != demuxer_.FindStream(is_need_repeat_)) {
        EndPendingLocalRepeat();
        action_status_ = util::ErrorEnum::DemuxGetStreamFail;
        SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxOpenFailed);
        return false;
    }
    if (!is_running_.load() || util::ProcessShutdown::Requested()) {
        EndPendingLocalRepeat();
        demuxer_.CloseStream();
        return false;
    }
    recorder_->SetFps(demuxer_.GetFPS());

    NotifyOnInfo();
    video_read_count_ += 1;

    bool was_repeat = is_need_repeat_;
    is_need_repeat_ = false;
    is_have_report_ = false;
    is_opened_      = true;
    read_frames_    = 0;
    SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxOpened);
    if (!was_repeat) {
        action_status_ = util::ErrorEnum::DemuxStreamStart;
    }
    // On repeat open, leave action_status_ as Success (set by the last
    // frame read before StreamEnd) to avoid a transient gap.
    LOG_INFO("{}{} Stream Opened", kTag, channel_id_);
    return true;
}

void AlgChannelDemux::EndPendingLocalRepeat() {
    if (!pending_local_recording_)
        return;
    auto end   = std::make_shared<media::VideoPacket>();
    end->index = -1;
    if (recorder_ && recorder_->TaskFrame(end)) {
        pending_local_recording_ = false;
    } else {
        LOG_ERRO("{}:{} pending recording end remains unverified", kTag, channel_id_);
    }
}

void AlgChannelDemux::CloseStream() {
    // The business flag excludes partially opened/probed FFmpeg inputs.
    // They must also be cleaned when stopping or changing sources.
    demuxer_.CloseStream(is_need_repeat_);
    if (is_opened_) {
        is_opened_     = false;
        action_status_ = util::ErrorEnum::DemuxStreamClosed;
        SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxClosed);
        ClearLastFrame();
    }
}

void AlgChannelDemux::HandleStream() {
    // Return early if stream is not opened or actively reading.
    if (!((service::camera::AlgDemuxStatus::AlgDemuxOpened == status_.status) ||
          (service::camera::AlgDemuxStatus::AlgDemuxReading == status_.status) ||
          (service::camera::AlgDemuxStatus::AlgDemuxReadFailed == status_.status))) {
        std::this_thread::sleep_for(timing::kOneSecondInterval);
        no_data_count_++;
        if (0 == no_data_count_ % 600) {
            LOG_INFO("{}:{} No Data Status Is {}", kTag, channel_id_, StatusString(status_.status));
        }
        return;
    }
    no_data_count_    = 0;
    auto frame_packet = std::make_shared<media::VideoPacket>();
    duration_stat_.BeginSample();
    auto ret = demuxer_.Demux(frame_packet);
    if (!is_running_.load() || util::ProcessShutdown::Requested())
        return;
    duration_stat_.EndSample();
    // These statuses consumed a packet but have no decodable frame yet. Keep
    // Opened/Reading so preview startup can wait for the next keyframe instead
    // of observing a fatal ReadFailed and tearing down the channel immediately.
    if (ret == media::ReadFrameStatus::NotGetIFrame || ret == media::ReadFrameStatus::EmptyFrame) {
        return;
    }
    if (media::ReadFrameStatus::Success != ret) {
        if (ret == media::ReadFrameStatus::UnsafeLocalContinuity) {
            auto end   = std::make_shared<media::VideoPacket>();
            end->index = -1;
            if (recorder_->TaskFrame(end))
                pending_local_recording_ = false;
            else
                LOG_ERRO("{}:{} recording end after local continuity failure remains unverified", kTag,
                         channel_id_);
            demuxer_.CloseStream();
            is_need_repeat_ = true;
            SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxReadFailed);
            action_status_ = util::ErrorEnum::DemuxReadStreamFail;
            return;
        }
        if (media::ReadFrameStatus::StreamEnd == ret) {
            const bool is_live_stream = IsLiveStream();
            const auto disposition =
                flow::DecideVideoEof(is_live_stream, video_read_count_, video_repeat_count_);
            if (flow::VideoEofDisposition::Reopen == disposition) {
                is_need_repeat_ = true;
                if (is_live_stream) {
                    LOG_INFO("{}:{} Live Stream End Need ReOpen Or Request Url", kTag, channel_id_);
                    SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxReadFailed);
                    action_status_ = util::ErrorEnum::DemuxReadStreamFail;
                    return;
                }

                LOG_INFO("{}:{} Stream End Now RepeatCount:{} Max RepeatCount:{}", kTag, channel_id_,
                         video_read_count_, video_repeat_count_);
                // A loop boundary is not terminal. Keep the last Reading state
                // and successful action status until OpenStream publishes the
                // next Opened/Reading transition.
                pending_local_recording_ = demuxer_.CanContinueLocalLoop();
                if (!pending_local_recording_) {
                    frame_packet->index = -1;
                    recorder_->TaskFrame(frame_packet);
                }
                return;
            }

            if (!is_have_report_) {
                is_have_report_ = true;
                NotifyOnComplete();
            }
            SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxReadEnd);
            action_status_      = util::ErrorEnum::DemuxStreamClosed;
            frame_packet->index = -1;
            recorder_->TaskFrame(frame_packet);
            return;
        }
        EndPendingLocalRepeat();
        SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxReadFailed);
        action_status_ = util::ErrorEnum::DemuxReadStreamFail;
        return;
    }
    SetStatusInfo(service::camera::AlgDemuxStatus::AlgDemuxReading);

    read_frames_++;
    AlgDataPtr data           = std::make_shared<AlgData>();
    data->dataType            = AlgDataType::ChannelDataOrig;
    data->chanDataOrig.packet = frame_packet;
    data->chanDataOrig.fps    = demuxer_.GetFPS();
    data->firstTimePoint      = frame_packet->time_point;
    action_status_            = util::ErrorEnum::Success;
    if (recorder_) {
        if (recorder_->TaskFrame(frame_packet))
            pending_local_recording_ = false;
    }
    {
        // Distribute to display viewer.
        std::shared_lock<std::shared_mutex> lock(demux_mtx_);
        for (const auto& async_packet_queue : async_packet_queues_) {
            if (async_packet_queue) {
                async_packet_queue->Insert(frame_packet);
            }
        }
    }
    {
        std::lock_guard<std::shared_mutex> lock(demux_mtx_);
        if (frame_packet) {
            last_frame_ = frame_packet;
        }
    }

    DistributorData(data);
}

void AlgChannelDemux::NotifyOnComplete() {
    if (!service::ServiceRegistry::Instance().Get<service::IConfigReadService>().IsNetworkModel()) {
        return;
    }

    auto tasks =
        service::ServiceRegistry::Instance().Get<cosmo::service::ITaskChannel>().GetChannelTasks(channel_id_);
    for (const auto& task : tasks) {
        CMsgOnCompleteReq req;
        CMsgOnCompleteRsp rsp;
        req.taskId = task;
        LOG_INFO("{}:{} {} Complete", kTag, channel_id_, task);
        service::ServiceRegistry::Instance().Get<cosmo::service::IEventNotifier>().NotifyComplete(req, rsp);
    }
}

// Stream management — moved to AlgChannelDemuxStream.cc

}  // namespace cosmo
