#pragma once
#include <cmath>
extern "C" {
#include "libavformat/avformat.h"
}
namespace cosmo::media {
// Pure metadata admission. Native packet/PTS/VUI/frame witnesses remain
// authoritative; these container fields never establish decoded color.
inline bool NativeDemuxForcedFpsReady(float fps) {
    return std::isfinite(fps) && (fps == -1.0f || (fps >= 0.0f && fps <= 1000.0f));
}
inline bool NativeDemuxFpsMetadataReady(const AVStream* s) {
    if (!s)
        return false;
    const auto a = s->avg_frame_rate;
    const auto b = s->r_frame_rate;
    return (a.num > 0 && a.den > 0) || (b.num > 0 && b.den > 0);
}
inline bool NativeDemuxMetadataReady(const AVFormatContext* ctx, int stream_index, bool requires_extradata,
                                     bool hevc_recording = false) {
    if (!ctx || stream_index < 0 || static_cast<unsigned>(stream_index) >= ctx->nb_streams || !ctx->streams ||
        !ctx->streams[stream_index])
        return false;
    const AVStream* stream     = ctx->streams[stream_index];
    const AVCodecParameters* c = stream->codecpar;
    if (!c || c->codec_type != AVMEDIA_TYPE_VIDEO)
        return false;
    // HEVC admission is limited to Main 8-bit 4:2:0 recordings with hvcC.
    // The MP4 bitstream filter supplies parameter sets to the access-unit parser.
    // Bare Annex B and RTSP require their own parameter-set handling.
    if (c->codec_id == AV_CODEC_ID_HEVC) {
        const auto* hvcc = c->extradata;
        if (!hevc_recording || !requires_extradata || !hvcc || c->extradata_size < 23 || hvcc[0] != 1 ||
            (hvcc[1] & 31) != 1 || (hvcc[16] & 3) != 1 || (hvcc[17] & 7) || (hvcc[18] & 7) || !hvcc[22])
            return false;
    } else if (c->codec_id != AV_CODEC_ID_H264)
        return false;
    return c->width > 0 && c->height > 0 && !(c->width & 1) && !(c->height & 1) &&
           stream->time_base.num > 0 && stream->time_base.den > 0 &&
           (!requires_extradata || (c->extradata && c->extradata_size > 0));
}
}  // namespace cosmo::media
