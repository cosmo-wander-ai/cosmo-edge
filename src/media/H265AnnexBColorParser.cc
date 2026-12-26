#include "media/H265AnnexBColorParser.h"

#include <algorithm>

#include "media/AnnexBReader.h"

namespace cosmo::media {
namespace {
    using annex_b::Bits;
    bool Equals(Bits& bits, unsigned n, uint32_t expected) {
        uint32_t v;
        return bits.Read(n, v) && v == expected;
    }
    bool Unsigned(Bits& bits, uint32_t max) {
        uint32_t v;
        return bits.Ue(v) && v <= max;
    }
    // No additional temporal sub-layers or interlaced sources.
    bool MainProfile(Bits& bits) {
        uint32_t skip;
        return Equals(bits, 2, 0) && bits.Read(1, skip) && Equals(bits, 5, 1) && bits.Read(32, skip) &&
               Equals(bits, 2, 2) && bits.Read(32, skip) && bits.Read(14, skip) && bits.Read(8, skip);
    }
    bool Ordering(Bits& bits) {
        uint32_t skip, depth, reorder;
        return bits.Read(1, skip) && bits.Ue(depth) && depth < 8 && bits.Ue(reorder) && reorder <= depth &&
               bits.Ue(skip);
    }
    bool ReadVps(Bits& bits, uint32_t& id) {
        return bits.Read(4, id) && Equals(bits, 2, 3) && Equals(bits, 9, 0) && Equals(bits, 1, 1) &&
               Equals(bits, 16, 65535) && MainProfile(bits) && Ordering(bits) && Equals(bits, 6, 0) &&
               Unsigned(bits, 0) && Equals(bits, 2, 0) && bits.Trailing();
    }
    bool ReadVui(Bits& bits, VideoColorEvidence& e) {
        bool present;
        uint32_t n;
        if (!annex_b::VideoSignal(bits, e.bitstream_space, e.bitstream_range) || !bits.Flag(present) ||
            (present && (!Unsigned(bits, 5) || !Unsigned(bits, 5))))
            return false;
        // No neutral chroma, field sequence, or additional display window.
        if (!Equals(bits, 2, 0) || !bits.Read(1, n) || !Equals(bits, 1, 0) || !bits.Flag(present))
            return false;
        if (present && (!bits.Read(32, n) || !n || !bits.Read(32, n) || !n || !bits.Flag(present) ||
                        (present && !bits.Ue(n)) || !Equals(bits, 1, 0)))
            return false;
        if (!bits.Flag(present))
            return false;
        if (present) {
            if (!bits.Read(3, n))
                return false;
            for (int i = 0; i < 5; ++i)
                if (!bits.Ue(n))
                    return false;
        }
        return true;
    }
    bool ReadSps(Bits& bits, uint32_t vps, uint32_t& id, VideoColorEvidence& e) {
        uint32_t width, height, n;
        bool present;
        if (!Equals(bits, 4, vps) || !Equals(bits, 3, 0) || !Equals(bits, 1, 1) || !MainProfile(bits) ||
            !bits.Ue(id) || id > 15 || !bits.Ue(n) || n != 1 || !bits.Ue(width) || !bits.Ue(height) ||
            width == 0 || height == 0 || width > 8192 || height > 8192 || (width | height) % 2 ||
            !bits.Flag(present))
            return false;
        if (present) {
            uint32_t l, r, t, b;
            if (!bits.Ue(l) || !bits.Ue(r) || !bits.Ue(t) || !bits.Ue(b) || l || t || r >= width / 2 ||
                b >= height / 2)
                return false;
            width -= 2 * r;
            height -= 2 * b;
        }
        if (!Unsigned(bits, 0) || !Unsigned(bits, 0) || !Unsigned(bits, 12) || !Ordering(bits))
            return false;
        for (int i = 0; i < 6; ++i)
            if (!Unsigned(bits, 6))
                return false;
        // No custom quantization matrix, PCM, or SPS-defined reference lists.
        // The encoder may still put reference picture sets in each slice.
        if (!Equals(bits, 1, 0) || !bits.Read(2, n) || !Equals(bits, 1, 0) || !Unsigned(bits, 0) ||
            !Equals(bits, 1, 0) || !bits.Read(2, n) || !bits.Flag(present))
            return false;
        e.bitstream_width  = width;
        e.bitstream_height = height;
        e.bitstream_range  = NativeVideoColorRange::Limited;
        return (!present || ReadVui(bits, e)) && Equals(bits, 1, 0) && bits.Trailing();
    }
    bool ReadPps(Bits& bits, uint32_t sps, uint32_t& id) {
        uint32_t n;
        int32_t offset;
        bool enabled, override, disabled;
        if (!bits.Ue(id) || id > 63 || !bits.Ue(n) || n != sps || !Equals(bits, 5, 0) || !bits.Read(2, n) ||
            !Unsigned(bits, 14) || !Unsigned(bits, 14) || !bits.Se(offset) || offset < -26 || offset > 25 ||
            !bits.Read(2, n) || !bits.Flag(enabled) || (enabled && !Unsigned(bits, 6)) || !bits.Se(offset) ||
            !bits.Se(offset) || !bits.Read(4, n) || !Equals(bits, 1, 0) || !bits.Read(2, n) ||
            !bits.Flag(enabled))
            return false;
        if (enabled && (!bits.Flag(override) || !bits.Flag(disabled) ||
                        (!disabled && (!bits.Se(offset) || !bits.Se(offset)))))
            return false;
        return Equals(bits, 1, 0) && bits.Read(1, n) && Unsigned(bits, 4) && Equals(bits, 2, 0) &&
               bits.Trailing();
    }
}  // namespace

bool H265AnnexBColorParser::BeginGeneration(uint64_t generation) {
    if (!generation || generation <= generation_)
        return false;
    *this       = H265AnnexBColorParser{};
    generation_ = generation;
    return true;
}

bool H265AnnexBColorParser::ParseNal(unsigned type, const std::vector<uint8_t>& rbsp, bool first,
                                     bool& picture) {
    Bits bits(rbsp);
    uint32_t v;
    if (type == 35)
        return first && bits.Read(3, v) && v < 3 && bits.Trailing();
    if (type == 39)
        return annex_b::ReadUserDataSei(rbsp);
    if (type >= 32 && type <= 34) {
        auto& saved = parameters_[type - 32];
        if (!saved.empty())
            return saved == rbsp;
        if (type == 32 && !ReadVps(bits, vps_id_))
            return false;
        if (type == 33 && (parameters_[0].empty() || !ReadSps(bits, vps_id_, sps_id_, color_)))
            return false;
        if (type == 34 && (parameters_[1].empty() || !ReadPps(bits, sps_id_, pps_id_)))
            return false;
        saved = rbsp;
        return true;
    }
    const bool irap = type >= 16 && type <= 21;
    if ((type > 9 && !irap) || parameters_[2].empty() || !Equals(bits, 1, 1) || (irap && !bits.Read(1, v)) ||
        !bits.Ue(v) || v != pps_id_ || !bits.Ue(v) || v > 2 || (irap && v != 2) || !bits.MoreRbspData())
        return false;
    color_.idr          = type == 19 || type == 20;
    color_.vui_verified = true;
    picture             = true;
    return true;
}

bool H265AnnexBColorParser::ParseAccessUnit(uint64_t generation, const uint8_t* data, size_t size,
                                            VideoColorEvidence& output) {
    output = {};
    if (!generation || generation != generation_ || fault_)
        return false;
    fault_ = true;
    if (!data || size < 6 || size > 16 * 1024 * 1024)
        return false;
    size_t start = annex_b::StartCode(data, size, 0);
    if (start == size || std::any_of(data, data + start, [](uint8_t b) { return b != 0; }))
        return false;
    bool picture = false;
    std::vector<uint8_t> rbsp;
    unsigned units = 0;
    while (start < size) {
        const size_t begin = start + 3;
        start              = annex_b::StartCode(data, size, begin);
        size_t end         = start;
        while (end > begin && data[end - 1] == 0)
            --end;
        if (picture || ++units > 32 || end - begin < 3 || (data[begin] & 0x81) || data[begin + 1] != 1)
            return false;
        const auto type = data[begin] >> 1;
        if ((type >= 32 && type <= 34 && end - begin > 4096) ||
            !annex_b::Unescape(data + begin + 2, end - begin - 2, rbsp) ||
            !ParseNal(type, rbsp, units == 1, picture))
            return false;
    }
    if (!picture)
        return false;
    output = color_;
    fault_ = false;
    return true;
}
}  // namespace cosmo::media
