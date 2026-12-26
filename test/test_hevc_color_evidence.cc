#include <cstdint>
#include <vector>

#include "catch_amalgamated.hpp"
#include "media/H265AnnexBColorParser.h"

namespace {
using Packet = std::vector<uint8_t>;

// Synthetic syntax fields, independent of specific recordings or encoders.
struct Nalu {
    unsigned pos{};
    Packet rbsp;
    void Put(unsigned n, uint32_t v) {
        while (n > 0) {
            if (!(pos % 8))
                rbsp.push_back(0);
            rbsp.back() |= ((v >> --n) & 1) << (7 - (pos++ % 8));
        }
    }
    void Ue(uint32_t v) {
        unsigned n = 0;
        for (auto i = v + 1; i > 1; i >>= 1)
            ++n;
        Put(n, 0);
        Put(n + 1, v + 1);
    }
    void Profile() {
        Put(8, 1);
        Put(32, 0x40000000);
        Put(32, 0x90000000);
        Put(16, 0);
        Put(8, 93);
    }
    void Ordering() {
        Put(1, 1);
        Ue(4);
        Ue(2);
        Ue(0);
    }
    void Append(Packet& dst, unsigned type) {
        Put(1, 1);
        dst.insert(dst.end(), {0, 0, 1, static_cast<uint8_t>(type << 1), 1});
        unsigned zeros = 0;
        for (auto b : rbsp) {
            if (zeros == 2 && b <= 3) {
                dst.push_back(3);
                zeros = 0;
            }
            dst.push_back(b);
            zeros = b == 0 ? zeros + 1 : 0;
        }
    }
};
Packet Slice(bool idr, unsigned pps = 0) {
    Nalu n;
    n.Put(1, 1);
    if (idr)
        n.Put(1, 0);
    n.Ue(pps);
    n.Ue(idr ? 2 : 1);
    n.Put(8, 0x55);
    Packet r;
    n.Append(r, idr ? 19 : 1);
    return r;
}
Packet HevcHeaders(unsigned matrix = 1, unsigned extra_bits = 0) {
    Packet bytes;
    Nalu v, s, p;
    v.Put(16, 0x0c01);
    v.Put(16, 0xffff);
    v.Profile();
    v.Ordering();
    v.Put(6, 0);
    v.Ue(0);
    v.Put(2, 0);
    v.Append(bytes, 32);
    s.Put(8, 1);
    s.Profile();
    s.Ue(1);
    s.Ue(1);
    s.Ue(1920);
    s.Ue(1088);
    s.Put(1, 1);
    s.Ue(0);
    s.Ue(0);
    s.Ue(0);
    s.Ue(4);
    s.Ue(extra_bits);
    s.Ue(extra_bits);
    s.Ue(4);
    s.Ordering();
    for (auto x : {0, 3, 0, 3, 0, 0})
        s.Ue(x);
    s.Put(4, 6);
    s.Ue(0);
    s.Put(4, 7);
    // VUI with limited range and explicit matrix, followed by no extensions.
    s.Put(3, 1);
    s.Put(3, 5);
    s.Put(2, 1);
    s.Put(8, 1);
    s.Put(8, 1);
    s.Put(8, matrix);
    s.Put(8, 0);
    s.Append(bytes, 33);
    p.Ue(0);
    p.Ue(1);
    p.Put(7, 0);
    p.Ue(0);
    p.Ue(0);
    p.Ue(0);
    p.Put(3, 0);
    p.Ue(0);
    p.Ue(0);
    p.Put(10, 0);
    p.Ue(0);
    p.Put(2, 0);
    p.Append(bytes, 34);
    return bytes;
}
Packet Intra(unsigned matrix = 1, unsigned extra_bits = 0) {
    auto q = HevcHeaders(matrix, extra_bits), s = Slice(true);
    q.insert(q.end(), s.begin(), s.end());
    return q;
}
}  // namespace

TEST_CASE("HEVC color belongs to the active parameter sets and generation", "[media][hevc]") {
    using namespace cosmo::media;
    H265AnnexBColorParser parser;
    VideoColorEvidence e;
    uint64_t generation = 1;
    const auto parse    = [&](const Packet& data) {
        return parser.ParseAccessUnit(generation, data.data(), data.size(), e);
    };
    REQUIRE(parser.BeginGeneration(generation));
    REQUIRE(parse(Intra()));
    CHECK(e.idr);
    CHECK(e.bitstream_width == 1920);
    CHECK(e.bitstream_height == 1080);
    CHECK(e.bitstream_space == NativeVideoColorSpace::Bt709);
    CHECK(e.bitstream_range == NativeVideoColorRange::Limited);
    CHECK(e.vui_verified);
    REQUIRE(parse(Slice(false)));
    CHECK_FALSE(e.idr);
    REQUIRE(parse(Intra()));
    CHECK_FALSE(parse(Intra(6)));
    CHECK_FALSE(parse(Slice(false)));
    REQUIRE(parser.BeginGeneration(++generation));
    REQUIRE(parse(Intra(6)));
    CHECK(e.bitstream_space == NativeVideoColorSpace::Bt601);
    CHECK_FALSE(parse(Slice(false, 1)));
    auto two = Intra(), extra = Slice(false);
    two.insert(two.end(), extra.begin(), extra.end());
    auto truncated = HevcHeaders();
    truncated.resize(15);
    for (const auto& bad : {truncated, Intra(1, 2), Intra(9), Slice(true), two, HevcHeaders()}) {
        REQUIRE(parser.BeginGeneration(++generation));
        CHECK_FALSE(parse(bad));
        CHECK_FALSE(e.vui_verified);
        CHECK_FALSE(parse(Intra()));
    }
}
