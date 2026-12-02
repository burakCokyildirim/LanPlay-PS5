// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

namespace cloudplay {

// Owns the PS5 VideoDec2 decoder and presents its GPU-visible NV12 output
// through AGC. Compressed access units never pass through FFmpeg or a CPU
// pixel conversion path.
class Ps5VideoDecoder {
public:
    Ps5VideoDecoder();
    ~Ps5VideoDecoder();
    Ps5VideoDecoder(const Ps5VideoDecoder &) = delete;
    Ps5VideoDecoder &operator=(const Ps5VideoDecoder &) = delete;

    bool initialize(bool hevc, unsigned width, unsigned height, unsigned fps);
    // Overrides the decoded-picture-buffer size used by the next initialize()
    // (0 = codec default). LanPlay: local Remote Play HEVC needs more than
    // the low-latency cloud stream.
    void set_max_dpb_frames(int32_t frames);
    // HDR for the next initialize(): HEVC Main10 decode, the BT.2020 PQ scanout
    // and an HDR loading screen. Ignored for H.264.
    void set_hdr(bool enabled);
    // After start_loading(): 1 when the display runs in HDR, 0 in SDR, -1 when
    // unknown. Logs the raw VideoOut status when the answer changes.
    int display_hdr();
    void set_stream_stats_enabled(bool enabled);
    void update_stream_stats(uint64_t rtt_us, uint64_t feedback_send_delay_us,
                             uint64_t packets_received, uint64_t packets_lost);
    bool submit(const uint8_t *data, size_t size, int32_t frames_lost,
                bool frame_recovered);
    bool start_loading(const std::string &status);
    void set_loading_status(const std::string &status);
    void stop_loading();
    void shutdown();
    bool initialized() const;
    uint32_t presented_frames() const;
    std::string error() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cloudplay
