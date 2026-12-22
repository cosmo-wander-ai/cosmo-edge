#pragma once

#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(COSMO_MEDIA_USE_AXERA_BACKEND)
#include "media/NativePresentationClock.h"
#endif

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "media/IDemuxStrategy.h"
#include "media/LocalLoopCodecGuard.h"
#include "media/LocalLoopTimeline.h"
#include "media/VideoPacket.h"
#include "util/ErrorCode.h"

#ifdef __cplusplus
extern "C" {
#endif
#include "libavcodec/avcodec.h"
#include "libavcodec/bsf.h"
#include "libavdevice/avdevice.h"
#include "libavformat/avformat.h"
#ifdef __cplusplus
}
#endif

namespace cosmo {
namespace media {

    // H.264 and H.265 NAL unit type definitions
    constexpr int kH264NalSps = 7;
    constexpr int kH265NalSps = 33;

    enum class ReadFrameStatus {
        Success = 0,            // Success
        StreamNotOpen,          // Stream not open
        StreamEnd,              // Stream end reached
        EmptyFrame,             // Empty frame, need to read next frame
        NotGetIFrame,           // I-Frame not obtained after opening stream
        ResolutionChange,       // Stream resolution changed
        UnsafeLocalContinuity,  // Local input cannot safely continue this generation.
    };

    class VideoDemuxer {
    public:
        VideoDemuxer();
        ~VideoDemuxer();

        void SetFile(const std::string&);
        void SetForceFps(float fps);
        // Opt-in before opening a stream. This permits demux-origin AU
        // witnessing; it does not itself attest color or enable inference.
        bool SetNativeColorWitnessBeforeOpen(bool enabled) {
            if (opened_)
                return false;
            native_color_witness_enabled_ = enabled;
            return true;
        }
        bool EnableNativeColorWitness() {
            return SetNativeColorWitnessBeforeOpen(true);
        }
        void CloseStream(bool repeat = false);
        // RequestStop is safe from another thread. Reset only before starting
        // a new worker, after the previous one has joined. Close/Open/Demux
        // themselves remain serialized by the owning channel lifecycle.
        void RequestStop();
        void ResetCancellation();
        bool StopRequested() const;
        // Configure on the owning thread before OpenStream. The optional running
        // flag must outlive this demuxer; neither setting changes during I/O.
        void SetIoDeadline(std::chrono::steady_clock::time_point deadline,
                           const std::atomic<bool>* running = nullptr);

        int GetWidth() const {
            return width_.load(std::memory_order_relaxed);
        }
        int GetHeight() const {
            return height_.load(std::memory_order_relaxed);
        }
        float GetFPS() const {
            return fps_.load(std::memory_order_relaxed);
        }
        // Presentation metadata may be unknown while the internal rate retains
        // a fallback needed by existing processing paths.
        float GetReportedFPS() const {
            return reported_fps_unknown_.load(std::memory_order_relaxed) ? 0.0f : GetFPS();
        }
        VideoCodecType GetEncodeType() const {
            std::lock_guard<std::mutex> lock(metadata_mtx_);
            return enc_type_;
        }

        std::vector<uint8_t> GetCodecExtradata() const {
            std::lock_guard<std::mutex> lock(metadata_mtx_);
            return extradata_ ? *extradata_ : std::vector<uint8_t>{};
        }

        bool IsLiveStream() const {
            return is_live_.load(std::memory_order_relaxed);
        }

        // Open stream. Can be used to verify online status
        util::ErrorEnum OpenStream(bool repeat = false, int pullTimeoutSec = 5, int delayMs = 200);
        util::ErrorEnum FindStream(bool repeat = false);  // Get stream
        ReadFrameStatus Demux(VideoPacketPtr pkt);

        // Only an admitted, still-open local file may carry recordings across
        // a repeat. A failed seek/new stream retains the normal boundary.
        bool CanContinueLocalLoop() const;

    private:
        // Frame rate control for local files
        void LocalFileFpsCtrl();
        // ffmpeg read 1 frame
        int AvReadFrame(AVPacket* packet);
        // Calculate real frame rate
        void CalcFps(AVPacket* packet);
        // Calculate real frame index
        void CalcFrameIndex(AVPacket* packet);
        void SafeCloseContext();
        static int InterruptIo(void* opaque);
        // Initialize BSF context for the given codec type
        bool InitBsfContext();

        void ResetStreamState();
        std::unique_ptr<IDemuxStrategy> CreateStrategy(const std::string& file, int pullTimeoutSec,
                                                       int delayMs);

    private:
        std::string filename_;
        std::string opened_filename_;
        mutable std::mutex metadata_mtx_;
        VideoCodecType enc_type_{VideoCodecType::kH264};
        AVFormatContext* fmt_ctx_{nullptr};

        AVBSFContext* bsf_ctx_{nullptr};

        int video_stream_idx_;

        std::mutex mutex_;
        std::atomic<int> width_{0};
        std::atomic<int> height_{0};
        std::atomic<float> fps_{0};
        std::atomic<bool> reported_fps_unknown_{false};
        float video_force_fps_{-1.0};  // Forced stream reading frame rate
        std::condition_variable cond_;
        int64_t duration_active_{-1};            // Frame duration used to calculate frame index
        int64_t duration_real_time_{100000000};  // Frame duration statistics. If same for 3 consecutive
                                                 // times, assigned to duration_active
        int duration_active_count_{0};           // Count of consecutive same duration_real_time
        int64_t pts_{0};                         // Previous frame's pts
        int64_t stream_opened_cnt_{0};           // Number of times stream opened
        int64_t frame_index_{0};
        int64_t time_diff_count_{0};
        int64_t packet_index_{0};
        int64_t abs_packet_index_{0};
        std::chrono::steady_clock::time_point open_time_point_;  // For local file frame rate control

        int64_t fps_calc_frame_{0};                               // For calculating frame rate
        std::chrono::steady_clock::time_point start_time_point_;  // For calculating frame rate
        int64_t start_pts_{0};                                    // For calculating frame rate

        std::unique_ptr<IDemuxStrategy> strategy_;
        std::atomic<bool> is_live_{false};                       // Read by status queries during reconnect.
        std::shared_ptr<const std::vector<uint8_t>> extradata_;  // Annex B/avcC/hvcC snapshot from FindStream
        bool opened_{false};
        bool ready_{false};
        bool native_color_witness_enabled_{false};
#if defined(COSMO_NN_USE_AXERA_BACKEND) && defined(COSMO_MEDIA_USE_AXERA_BACKEND)
        native_presentation::PresentationClock native_presentation_clock_;
        bool native_presentation_ready_{false};
        bool native_presentation_fault_{false};
        bool native_fps_control_fault_{false};
        int native_presentation_timebase_num_{0}, native_presentation_timebase_den_{0};
#endif
        bool end_{false};

        LocalLoopCodecGuard local_codec_guard_;
        LocalLoopTimeline local_timeline_;
        bool local_file_source_{false};
        bool local_loop_candidate_{false};
        bool local_timeline_started_{false};
        bool local_loop_first_packet_{false};
        bool local_clean_eof_{false};
        float local_rate_setting_{-1.0f};
        int64_t local_logical_stream_{0};

        bool key_frame_detected_;
        std::atomic<bool> stop_requested_{false};
        std::chrono::steady_clock::time_point io_deadline_{std::chrono::steady_clock::time_point::max()};
        const std::atomic<bool>* io_running_{nullptr};
    };

}  // namespace media
}  // namespace cosmo
