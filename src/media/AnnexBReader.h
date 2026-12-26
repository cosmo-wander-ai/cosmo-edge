#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "media/NativeVideoBuffer.h"

namespace cosmo::media::annex_b {

class Bits {
public:
    explicit Bits(const std::vector<uint8_t>& data) : data_(data) {}

    bool Read(unsigned count, uint32_t& value) {
        value = 0;
        if (count > 32 || count > data_.size() * 8 - pos_)
            return false;
        for (unsigned i = 0; i < count; ++i, ++pos_)
            value = (value << 1) | ((data_[pos_ / 8] >> (7 - pos_ % 8)) & 1U);
        return true;
    }
    bool Flag(bool& value) {
        uint32_t bit = 0;
        if (!Read(1, bit))
            return false;
        value = bit != 0;
        return true;
    }
    bool Ue(uint32_t& value) {
        unsigned zeros = 0;
        uint32_t bit   = 0;
        while (true) {
            if (!Read(1, bit))
                return false;
            if (bit)
                break;
            if (++zeros > 31)
                return false;
        }
        uint32_t suffix = 0;
        if (!Read(zeros, suffix))
            return false;
        const uint64_t decoded = ((uint64_t{1} << zeros) - 1) + suffix;
        if (decoded > std::numeric_limits<uint32_t>::max())
            return false;
        value = static_cast<uint32_t>(decoded);
        return true;
    }
    bool Se(int32_t& value) {
        uint32_t code = 0;
        if (!Ue(code) || code == std::numeric_limits<uint32_t>::max())
            return false;
        const int64_t magnitude = (static_cast<uint64_t>(code) + 1) / 2;
        const int64_t decoded   = (code & 1U) ? magnitude : -magnitude;
        if (decoded < std::numeric_limits<int32_t>::min() || decoded > std::numeric_limits<int32_t>::max())
            return false;
        value = static_cast<int32_t>(decoded);
        return true;
    }
    bool MoreRbspData() const {
        if (pos_ >= data_.size() * 8)
            return false;
        if (((data_[pos_ / 8] >> (7 - pos_ % 8)) & 1U) == 0)
            return true;
        for (size_t i = pos_ + 1; i < data_.size() * 8; ++i)
            if ((data_[i / 8] >> (7 - i % 8)) & 1U)
                return true;
        return false;
    }
    bool Trailing() {
        uint32_t bit = 0;
        if (!Read(1, bit) || bit != 1)
            return false;
        while (pos_ < data_.size() * 8)
            if (!Read(1, bit) || bit != 0)
                return false;
        return true;
    }

private:
    const std::vector<uint8_t>& data_;
    size_t pos_{0};
};

inline bool Unescape(const uint8_t* data, size_t size, std::vector<uint8_t>& out) {
    out.clear();
    out.reserve(size);
    unsigned zeros = 0;
    size_t i       = 0;
    while (i < size) {
        // Nonzero spans cannot affect the zero-run state. Copy them in
        // bulk, then run the original strict escape validation at zeros.
        if (zeros == 0) {
            const auto* zero = static_cast<const uint8_t*>(std::memchr(data + i, 0, size - i));
            const size_t end = zero ? static_cast<size_t>(zero - data) : size;
            out.insert(out.end(), data + i, data + end);
            i = end;
            if (i == size)
                break;
        }
        const uint8_t b = data[i++];
        if (zeros >= 2 && b == 3) {
            if (i >= size || data[i] > 3)
                return false;
            zeros = 0;
            continue;
        }
        if (zeros >= 2 && b <= 2)
            return false;
        out.push_back(b);
        zeros = b == 0 ? zeros + 1 : 0;
    }
    return !out.empty();
}

inline size_t StartCode(const uint8_t* data, size_t size, size_t start) {
    while (start < size && size - start >= 3) {
        const auto* zero = static_cast<const uint8_t*>(std::memchr(data + start, 0, size - start - 2));
        if (!zero)
            return size;
        const size_t i = static_cast<size_t>(zero - data);
        if (data[i + 1] == 0 && data[i + 2] == 1)
            return i;
        start = i + 1;
    }
    return size;
}

inline bool ReadUserDataSei(const std::vector<uint8_t>& rbsp) {
    size_t pos = 0;
    while (pos < rbsp.size() && rbsp[pos] != 0x80) {
        size_t type = 0, length = 0;
        while (pos < rbsp.size() && rbsp[pos] == 0xff) {
            type += 255;
            ++pos;
        }
        if (pos >= rbsp.size())
            return false;
        type += rbsp[pos++];
        while (pos < rbsp.size() && rbsp[pos] == 0xff) {
            length += 255;
            ++pos;
        }
        if (pos >= rbsp.size())
            return false;
        length += rbsp[pos++];
        // User-data-unregistered does not define color metadata. Other SEI
        // messages are rejected until their interaction is explicitly vetted.
        if (type != 5 || length < 16 || length > rbsp.size() - pos)
            return false;
        pos += length;
    }
    return pos + 1 == rbsp.size() && rbsp[pos] == 0x80;
}

inline bool VideoSignal(Bits& bits, NativeVideoColorSpace& space, NativeVideoColorRange& range) {
    bool flag      = false;
    uint32_t value = 0;
    if (!bits.Flag(flag))
        return false;
    if (flag) {
        if (!bits.Read(8, value))
            return false;
        if (value == 255 && (!bits.Read(16, value) || !bits.Read(16, value)))
            return false;
    }
    if (!bits.Flag(flag))
        return false;
    if (flag && !bits.Flag(flag))
        return false;
    bool video_signal = false;
    if (!bits.Flag(video_signal))
        return false;
    // H.264 and HEVC infer limited range when video_full_range_flag is absent.
    // Matrix value 2 (or an absent colour description) remains unspecified.
    space = NativeVideoColorSpace::Unspecified;
    range = NativeVideoColorRange::Limited;
    if (video_signal) {
        bool full = false, color_description = false;
        if (!bits.Read(3, value) || !bits.Flag(full) || !bits.Flag(color_description))
            return false;
        range = full ? NativeVideoColorRange::Full : NativeVideoColorRange::Limited;
        if (color_description) {
            if (!bits.Read(8, value) || !bits.Read(8, value) || !bits.Read(8, value))
                return false;
            if (value == 1)
                space = NativeVideoColorSpace::Bt709;
            else if (value == 5 || value == 6)
                space = NativeVideoColorSpace::Bt601;
            else if (value != 2)
                return false;
        }
    }
    return true;
}
}  // namespace cosmo::media::annex_b
