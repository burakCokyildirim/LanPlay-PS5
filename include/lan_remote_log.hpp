// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>
#include <string_view>

namespace lanplay {

// Makes a chiaki log line of a stream to a remote address safe for app_log:
// IPv4 and IPv6 literals (with a port) and `remote_host` in any case become
// "[remote]". chiaki names the address it connects to at INFO level
// ("Trying to request session from <address>:9295"), and the home's public
// address must never reach debug.log. Callers keep VERBOSE and DEBUG off.
std::string redact_remote_log(std::string_view line, std::string_view remote_host);

} // namespace lanplay
