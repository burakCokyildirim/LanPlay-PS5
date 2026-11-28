// SPDX-License-Identifier: GPL-3.0-or-later
#include "pad_haptics.hpp"

#include "app_log.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <thread>
#include <vector>

#if CLOUDPLAY_PS5
extern "C" {
int sceAudioOutInit(void);
int sceAudioOutOpen(int32_t user_id, int32_t type, int32_t index, uint32_t len, uint32_t freq,
                    uint32_t param);
int sceAudioOutOutput(int32_t handle, const void *ptr);
int sceAudioOutClose(int32_t handle);
}
#endif

namespace pad_haptics {
namespace {

using Clock = std::chrono::steady_clock;

// Port constants as used by PS5 homebrew that drives DualSense haptics
// (holdmysocks/mcla-recomp ps5_haptics.h, after mihawk-99/PS5_RetroArch).
constexpr int32_t kPortTypeVibration = 10;
constexpr uint32_t kOutputRate = 48000;
constexpr uint32_t kGrainFrames = 256;  // ~5.3 ms per sceAudioOutOutput call
constexpr uint32_t kFormatS16Stereo = 1;
constexpr uint32_t kFormatF32Stereo = 4;
// Keep at most 60 ms queued so haptics stay in step with the picture
// (chiaki-ng 31a06601 caps its DualSense haptics queue the same way).
constexpr size_t kQueueCapacityFrames = kOutputRate * 60 / 1000;
constexpr int kFailuresToGiveUp = 40;
constexpr auto kFailureBackoff = std::chrono::milliseconds(2);
// If the port returns this fast several times in a row it is not blocking,
// so the feeder paces itself to the grain duration instead.
constexpr auto kNonBlockingReturn = std::chrono::microseconds(500);
constexpr int kNonBlockingReturnsToSelfPace = 8;
constexpr auto kGrainDuration =
    std::chrono::microseconds(static_cast<int64_t>(kGrainFrames) * 1000000 / kOutputRate);

struct State {
    std::mutex lifecycle_mutex;  // serialises start/stop
    std::mutex queue_mutex;      // guards the ring and resampler state
    std::vector<int16_t> ring = std::vector<int16_t>(kQueueCapacityFrames * 2);
    size_t read_frame = 0;
    size_t queued_frames = 0;
    float previous_left = 0.0f;
    float previous_right = 0.0f;
    double position = 0.0;  // fraction between the previous and the next source frame
    std::thread worker;
    std::atomic<bool> stop_requested{false};
    std::atomic<bool> is_running{false};
    std::atomic<bool> has_failed{false};
    int32_t port = -1;
    bool float_format = false;
};

State &state() {
    static State instance;
    return instance;
}

int16_t to_s16(float value) {
    const float clamped = std::clamp(value, -32768.0f, 32767.0f);
    return static_cast<int16_t>(std::lrintf(clamped));
}

// Caller holds queue_mutex. Drops the oldest frame when the ring is full.
void enqueue_frame(State &s, float left, float right) {
    if (s.queued_frames == kQueueCapacityFrames) {
        s.read_frame = (s.read_frame + 1) % kQueueCapacityFrames;
        --s.queued_frames;
    }
    const size_t write = (s.read_frame + s.queued_frames) % kQueueCapacityFrames;
    s.ring[write * 2] = to_s16(left);
    s.ring[write * 2 + 1] = to_s16(right);
    ++s.queued_frames;
}

// Caller holds queue_mutex. Copies up to frames into out, zero-filling the rest.
void dequeue_grain(State &s, int16_t *out, size_t frames) {
    const size_t available = std::min(frames, s.queued_frames);
    for (size_t i = 0; i < available; ++i) {
        const size_t index = (s.read_frame + i) % kQueueCapacityFrames;
        out[i * 2] = s.ring[index * 2];
        out[i * 2 + 1] = s.ring[index * 2 + 1];
    }
    std::fill(out + available * 2, out + frames * 2, int16_t{0});
    s.read_frame = (s.read_frame + available) % kQueueCapacityFrames;
    s.queued_frames -= available;
}

#if CLOUDPLAY_PS5
bool output_grain(State &s, const std::vector<int16_t> &s16, std::vector<float> &f32) {
    if (!s.float_format) return sceAudioOutOutput(s.port, s16.data()) >= 0;
    for (size_t i = 0; i < s16.size(); ++i) f32[i] = static_cast<float>(s16[i]) / 32768.0f;
    return sceAudioOutOutput(s.port, f32.data()) >= 0;
}

void run_feeder() {
    State &s = state();
    std::vector<int16_t> s16(kGrainFrames * 2);
    std::vector<float> f32(kGrainFrames * 2);
    int failures = 0;
    int fast_returns = 0;
    bool self_paced = false;
    Clock::time_point deadline = Clock::now();
    while (!s.stop_requested.load(std::memory_order_acquire)) {
        {
            std::lock_guard<std::mutex> lock(s.queue_mutex);
            dequeue_grain(s, s16.data(), kGrainFrames);
        }
        const Clock::time_point before = Clock::now();
        if (!output_grain(s, s16, f32)) {
            if (++failures >= kFailuresToGiveUp) {
                cloudplay::app_log("pad", "haptics_port_gave_up", failures);
                s.has_failed.store(true, std::memory_order_release);
                break;
            }
            std::this_thread::sleep_for(kFailureBackoff);
            continue;
        }
        failures = 0;
        const Clock::time_point after = Clock::now();
        if (!self_paced) {
            fast_returns = after - before < kNonBlockingReturn ? fast_returns + 1 : 0;
            if (fast_returns >= kNonBlockingReturnsToSelfPace) {
                self_paced = true;
                deadline = after;
                cloudplay::app_log("pad", "haptics_self_paced", 1);
            }
        }
        if (self_paced) {
            deadline += kGrainDuration;
            std::this_thread::sleep_until(deadline);
        }
    }
    s.is_running.store(false, std::memory_order_release);
}
#endif

void reset_queue(State &s) {
    std::lock_guard<std::mutex> lock(s.queue_mutex);
    s.read_frame = 0;
    s.queued_frames = 0;
    s.previous_left = 0.0f;
    s.previous_right = 0.0f;
    s.position = 0.0;
}

} // namespace

int start(int32_t user_id) {
#if CLOUDPLAY_PS5
    State &s = state();
    std::lock_guard<std::mutex> lifecycle(s.lifecycle_mutex);
    if (s.port >= 0) return s.port;
    (void)sceAudioOutInit();  // SDL may have initialised AudioOut already
    s.float_format = false;
    int port = sceAudioOutOpen(user_id, kPortTypeVibration, 0, kGrainFrames, kOutputRate,
                               kFormatS16Stereo);
    cloudplay::app_log("pad", "haptics_port_s16", port);
    if (port < 0) {
        const int float_port = sceAudioOutOpen(user_id, kPortTypeVibration, 0, kGrainFrames,
                                               kOutputRate, kFormatF32Stereo);
        cloudplay::app_log("pad", "haptics_port_f32", float_port);
        if (float_port < 0) return port;
        port = float_port;
        s.float_format = true;
    }
    s.port = port;
    reset_queue(s);
    s.stop_requested.store(false, std::memory_order_release);
    s.has_failed.store(false, std::memory_order_release);
    s.is_running.store(true, std::memory_order_release);
    s.worker = std::thread(run_feeder);
    return port;
#else
    (void)user_id;
    return -1;
#endif
}

void stop() {
#if CLOUDPLAY_PS5
    State &s = state();
    std::lock_guard<std::mutex> lifecycle(s.lifecycle_mutex);
    if (s.port < 0) return;
    s.stop_requested.store(true, std::memory_order_release);
    if (s.worker.joinable()) s.worker.join();
    (void)sceAudioOutClose(s.port);
    s.port = -1;
    s.is_running.store(false, std::memory_order_release);
    reset_queue(s);
#endif
}

bool running() { return state().is_running.load(std::memory_order_acquire); }

bool failed() { return state().has_failed.load(std::memory_order_acquire); }

void clear() { reset_queue(state()); }

void push(const int16_t *samples, size_t frames, uint32_t source_rate, float gain) {
    State &s = state();
    if (!samples || frames == 0 || source_rate == 0 || source_rate > kOutputRate) return;
    // Linear interpolation from source_rate up to the port rate, carrying the
    // last source frame and the phase across packets so seams stay smooth.
    const double step = static_cast<double>(source_rate) / kOutputRate;
    std::lock_guard<std::mutex> lock(s.queue_mutex);
    // Checked under the lock so nothing lands in the ring after stop() clears it.
    if (!running()) return;
    for (size_t i = 0; i < frames; ++i) {
        const float left = static_cast<float>(samples[i * 2]) * gain;
        const float right = static_cast<float>(samples[i * 2 + 1]) * gain;
        while (s.position < 1.0) {
            const float t = static_cast<float>(s.position);
            enqueue_frame(s, s.previous_left + (left - s.previous_left) * t,
                          s.previous_right + (right - s.previous_right) * t);
            s.position += step;
        }
        s.position -= 1.0;
        s.previous_left = left;
        s.previous_right = right;
    }
}

} // namespace pad_haptics
