// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "lan_hosts.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace lanplay {

// UI state per console, kept apart from lan_hosts.json so that file (which
// holds the registration keys) is never rewritten for UI changes.
//
//   {"version":1,"hosts":[{"mac":"aa:bb:cc:dd:ee:ff","last_used":1764000000}]}
//
// last_used is Unix time in seconds. Hosts are matched by MAC, which survives
// IP changes; entries for removed consoles are harmless and age out.
inline constexpr const char *kLanStatePath = "/download0/lan_state.json";
inline constexpr size_t kLanStateMaxBytes = 64 * 1024;
inline constexpr size_t kLanStateMaxHosts = 64;

using MacAddress = LanMac;

struct LanHostUse {
    MacAddress mac{};
    int64_t last_used = 0;
};

struct LanState {
    std::vector<LanHostUse> hosts;  // newest use first, at most kLanStateMaxHosts
};

// Unix seconds of the last stream start, 0 if the console was never used.
int64_t last_used(const LanState &state, const MacAddress &mac);

// Copy of `state` with `mac` used at `when` (the oldest entries beyond
// kLanStateMaxHosts are dropped).
[[nodiscard]] LanState with_last_used(const LanState &state, const MacAddress &mac, int64_t when);

std::string serialize_lan_state(const LanState &state);
// Tolerant: a broken document gives an empty state, bad entries are skipped.
LanState parse_lan_state(std::string_view json_text);

// Missing or unreadable file -> empty state.
LanState load_lan_state(const std::string &path = kLanStatePath);
// Atomic write through storage_io.
bool save_lan_state(const LanState &state, const std::string &path = kLanStatePath);

// Current Unix time in seconds.
int64_t lan_unix_now();

} // namespace lanplay
