// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

// DualSense voice-coil haptics through the controller's vibration audio port
// (sceAudioOutOpen port type 10), the path PS5 games use. Remote Play sends
// haptics as stereo PCM at 3 kHz; push() resamples it to the port's 48 kHz.
// The pad must be in advanced vibration mode for the actuators to play it.
namespace pad_haptics {

// Opens the vibration port for user_id and starts the feeder thread.
// Returns the port handle (>= 0) or the sceAudioOutOpen error (< 0).
int start(int32_t user_id);
void stop();
bool running();
// True once the feeder gave up because the port kept rejecting buffers.
bool failed();
// Drops queued samples (e.g. when the console turns haptics off).
void clear();
// Queues interleaved stereo S16 frames sampled at source_rate Hz, scaled by gain.
void push(const int16_t *samples, size_t frames, uint32_t source_rate, float gain);

} // namespace pad_haptics
