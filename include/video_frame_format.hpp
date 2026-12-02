// SPDX-License-Identifier: GPL-3.0-or-later
// Layout of a VideoDec2 output picture. Pure, host-testable.
#pragma once

#include <cstdint>

namespace cloudplay {

enum class VideoFrameFormat : uint8_t { Unsupported, Nv12, Main10 };

// Linear surfaces are read with rows of 256-byte multiples.
inline constexpr uint32_t kLinearRowAlignment = 256;

// The Main10 texture descriptor has no pitch field: the GPU derives the row
// length from the width, so the decoder's row length must be exactly that.
constexpr uint32_t main10_row_bytes(uint32_t width) {
    return (width * 2u + kLinearRowAlignment - 1u) & ~(kLinearRowAlignment - 1u);
}

// What a picture is, from its pitch in samples and in bytes. Without HDR every
// picture is NV12, as before. With HDR (Main10 profile) a console may still
// send an 8-bit stream.
constexpr VideoFrameFormat video_frame_format(bool hdr, uint32_t width, uint32_t pitch,
                                              uint32_t pitch_bytes) {
    if (!hdr) return VideoFrameFormat::Nv12;
    if (width == 0 || pitch == 0) return VideoFrameFormat::Unsupported;
    if (pitch_bytes == pitch) return VideoFrameFormat::Nv12;
    if (pitch_bytes == pitch * 2u && pitch_bytes == main10_row_bytes(width))
        return VideoFrameFormat::Main10;
    return VideoFrameFormat::Unsupported;
}

// Main10 samples are 16 bits, so the same surface takes twice the bytes.
constexpr uint32_t video_sample_bytes(bool hdr) { return hdr ? 2u : 1u; }

} // namespace cloudplay
