// SPDX-License-Identifier: GPL-3.0-or-later
#include "video_frame_format.hpp"

#include <cassert>

using namespace cloudplay;

int main() {
    // SDR streams keep the NV12 path whatever the decoder reports.
    assert(video_frame_format(false, 1920, 2048, 0) == VideoFrameFormat::Nv12);
    assert(video_frame_format(false, 1920, 1920, 3840) == VideoFrameFormat::Nv12);
    // Main10 pitches seen on PS5 hardware by ProsperoLight.
    assert(video_frame_format(true, 1920, 1920, 3840) == VideoFrameFormat::Main10);
    assert(video_frame_format(true, 2560, 2560, 5120) == VideoFrameFormat::Main10);
    assert(video_frame_format(true, 3840, 3840, 7680) == VideoFrameFormat::Main10);
    assert(video_frame_format(true, 960, 1024, 2048) == VideoFrameFormat::Main10);
    // The console answered an HDR request with an 8-bit stream.
    assert(video_frame_format(true, 1920, 2048, 2048) == VideoFrameFormat::Nv12);
    // A pitch the texture descriptor cannot express, or no information.
    assert(video_frame_format(true, 1920, 2048, 4096) == VideoFrameFormat::Unsupported);
    assert(video_frame_format(true, 1920, 1920, 0) == VideoFrameFormat::Unsupported);
    assert(video_frame_format(true, 0, 0, 0) == VideoFrameFormat::Unsupported);
    assert(video_sample_bytes(false) == 1 && video_sample_bytes(true) == 2);
    return 0;
}
