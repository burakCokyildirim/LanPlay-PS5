// SPDX-License-Identifier: GPL-3.0-or-later
// Colour description of an H.265 stream, read from its sequence parameter set.
// VideoDec2 does not report it, and a 10-bit picture is only HDR10 when the
// SPS says PQ. Pure, host-testable.
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace lanplay {

// ITU-T H.273 code points; 2 means "unspecified".
inline constexpr unsigned kColourUnspecified = 2;
inline constexpr unsigned kTransferPq = 16;
inline constexpr unsigned kPrimariesBt2020 = 9;

struct HevcColour {
    unsigned bit_depth = 8;  // luma
    unsigned primaries = kColourUnspecified;
    unsigned transfer = kColourUnspecified;
    unsigned matrix = kColourUnspecified;
    bool full_range = false;

    bool operator==(const HevcColour &) const = default;
};

// First SPS in an Annex B access unit; nullopt if there is none or it is broken.
std::optional<HevcColour> hevc_colour(const uint8_t *data, size_t size);

// Can a stream that was requested as HDR be shown with the PQ / BT.2020 path?
// 8-bit passes: the decoder output is then NV12 and goes the SDR way. 10-bit
// must be PQ, or say nothing at all (the console was asked for HDR).
bool hdr_stream_supported(const HevcColour &colour);

// " depth=10 primaries=9 transfer=16 matrix=9 full_range=0" for app_log_text.
std::string hevc_colour_log_detail(const HevcColour &colour);

} // namespace lanplay
