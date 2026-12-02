// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace lanplay {

// Touchpad sizes from chiaki-ng (gui/src/streamsession.cpp): DualSense
// 1919 x 1079, DualShock 4 1920 x 942. The pad of the PS5 running LanPlay
// reports DualSense coordinates.
inline constexpr uint32_t kDualSenseTouchMaxX = 1919;
inline constexpr uint32_t kDualSenseTouchMaxY = 1079;
inline constexpr uint32_t kDualShock4TouchMaxX = 1920;
inline constexpr uint32_t kDualShock4TouchMaxY = 942;

constexpr uint16_t scale_touch(uint16_t value, uint32_t from_max, uint32_t to_max) {
    const uint32_t clamped = value > from_max ? from_max : value;
    return static_cast<uint16_t>((clamped * to_max + from_max / 2) / from_max);
}

// Coordinates to send to the console. A PS5 takes them unchanged; a PS4
// expects its own, smaller pad.
constexpr uint16_t console_touch_x(uint16_t x, bool ps5) {
    return ps5 ? x : scale_touch(x, kDualSenseTouchMaxX, kDualShock4TouchMaxX);
}
constexpr uint16_t console_touch_y(uint16_t y, bool ps5) {
    return ps5 ? y : scale_touch(y, kDualSenseTouchMaxY, kDualShock4TouchMaxY);
}

} // namespace lanplay
