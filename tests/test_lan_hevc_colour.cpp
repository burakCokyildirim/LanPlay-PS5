// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_hevc_colour.hpp"

#include <cassert>
#include <string>
#include <vector>

using namespace lanplay;

namespace {

// 1080p60 SPS NAL units written by x265 (testsrc2), checked with ffprobe.
const char *const kPq = "42010102200000030090000003000003007ba003c08010e4d96566924e5780b5"
                        "09100904000003000400000300f020";
const char *const kHlg = "42010102200000030090000003000003007ba003c08010e4d96566924e5780b5"
                         "09120904000003000400000300f020";
const char *const kBt709Main = "42010101600000030090000003000003007ba003c08010e596566924e5780b50"
                               "10101040000003004000000f02";
const char *const kBt709Main10Full = "42010102200000030090000003000003007ba003c08010e4d96566924e57"
                                     "80b701010104000003000400000300f020";
const char *const kMain10NoColour = "42010102200000030090000003000003007ba003c08010e4d96566924caf"
                                    "016a00040408000003000800000301e040";

std::vector<uint8_t> hex(const std::string &text) {
    std::vector<uint8_t> out;
    for (size_t i = 0; i + 1 < text.size(); i += 2)
        out.push_back(static_cast<uint8_t>(std::stoul(text.substr(i, 2), nullptr, 16)));
    return out;
}

// VPS stub, the SPS, PPS stub and the start of an IDR slice, as chiaki sends them.
std::vector<uint8_t> access_unit(const char *sps) {
    std::vector<uint8_t> out = hex("0000000140010c01ffff00000001");
    const std::vector<uint8_t> body = hex(sps);
    out.insert(out.end(), body.begin(), body.end());
    const std::vector<uint8_t> tail = hex("000000014401c1720000000126010102030405");
    out.insert(out.end(), tail.begin(), tail.end());
    return out;
}

std::optional<HevcColour> parse(const std::vector<uint8_t> &data) {
    return hevc_colour(data.data(), data.size());
}

void reads_colour_descriptions() {
    assert((parse(access_unit(kPq)) == HevcColour{10, 9, 16, 9, false}));
    assert((parse(access_unit(kHlg)) == HevcColour{10, 9, 18, 9, false}));
    assert((parse(access_unit(kBt709Main)) == HevcColour{8, 1, 1, 1, false}));
    assert((parse(access_unit(kBt709Main10Full)) == HevcColour{10, 1, 1, 1, true}));
    const auto none = parse(access_unit(kMain10NoColour));
    assert(none && none->bit_depth == 10 && none->transfer == kColourUnspecified);
}

void ignores_other_data() {
    assert(!hevc_colour(nullptr, 0));
    assert(!parse({}));
    assert(!parse(hex("000001")));
    assert(!parse(hex("0000000126010102030405")));  // slice only
    // An SPS after slice data is not looked for.
    std::vector<uint8_t> late = hex("000000012601010203");
    const std::vector<uint8_t> sps = access_unit(kPq);
    late.insert(late.end(), sps.begin(), sps.end());
    assert(!parse(late));
}

// Every truncation is either refused or yields a plausible value, never a crash.
void survives_truncation_and_noise() {
    const std::vector<uint8_t> full = access_unit(kPq);
    for (size_t size = 0; size < full.size(); ++size)
        (void)parse(std::vector<uint8_t>(full.begin(), full.begin() + static_cast<long>(size)));
    for (size_t i = 0; i < full.size(); ++i) {
        for (const uint8_t value : {uint8_t{0}, uint8_t{0xff}, uint8_t{0x55}}) {
            std::vector<uint8_t> damaged = full;
            damaged[i] = value;
            (void)parse(damaged);
        }
    }
    assert(!parse(hex("000000014201")));
    assert(!parse(hex("00000001420101022000")));
}

void decides_hdr_support() {
    assert(hdr_stream_supported({10, 9, 16, 9, false}));
    assert(hdr_stream_supported({10, 2, 2, 2, false}));   // no description: trust the request
    assert(hdr_stream_supported({8, 1, 1, 1, false}));    // console sent SDR Main: shown as SDR
    assert(!hdr_stream_supported({10, 1, 1, 1, false}));  // 10-bit SDR would look wrong as PQ
    assert(!hdr_stream_supported({10, 9, 18, 9, false})); // HLG
    assert(!hdr_stream_supported({12, 9, 16, 9, false}));
}

void log_detail() {
    assert(hevc_colour_log_detail({10, 9, 16, 9, true}) ==
           " depth=10 primaries=9 transfer=16 matrix=9 full_range=1");
}

} // namespace

int main() {
    reads_colour_descriptions();
    ignores_other_data();
    survives_truncation_and_noise();
    decides_hdr_support();
    log_detail();
    return 0;
}
