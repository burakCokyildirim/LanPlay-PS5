// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>

namespace lanplay {

// Makes a chiaki log line of an internet session safe for app_log: addresses,
// tokens, session, device and account IDs, quoted values, JSON, URL paths and
// hexdumps are removed. Returns "" for a line that must not be logged at all.
// Callers keep CHIAKI_LOG_VERBOSE and DEBUG off as well: holepunch.c logs whole
// notifications there, partly as printf format strings.
std::string filter_psn_log(std::string_view message);

} // namespace lanplay
