// SPDX-License-Identifier: GPL-3.0-or-later
// Which ChiakiTarget to register a console as. Pure, host-testable.
#pragma once

#include "lan_discovery_model.hpp"
#include "lan_regist.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace lanplay {

// ChiakiTarget values (static_asserts in lan_regist.cpp).
inline constexpr uint32_t kTargetUnknown = 0;     // CHIAKI_TARGET_PS4_UNKNOWN
inline constexpr uint32_t kRegistTargetPs4_8 = 800;
inline constexpr uint32_t kRegistTargetPs4_9 = 900;
inline constexpr uint32_t kRegistTargetPs4_10 = 1000;

// chiaki_discovery_host_system_version_target() for a PS4 "system-version"
// header such as "11508011"; kTargetUnknown when it is missing or not a number.
uint32_t ps4_target_from_system_version(std::string_view version);

// Targets to try, in order, for the console at `host`:
//   discovered PS5          {PS5_1}
//   discovered PS4          {its target}; PS4_10 when the version is unknown
//   PS4 older than 7.0      {}: it registers with an online ID, which the
//                           setup page does not ask for
//   not discovered (typed)  {PS5_1, PS4_10}
std::vector<uint32_t> regist_targets(std::string_view host,
                                     const std::vector<DiscoveredConsole> &discovered);

// True when an attempt failed before the console answered the search, so no
// PIN was sent and the other console type can still be tried.
bool regist_may_try_next_target(RegistError error);

} // namespace lanplay
