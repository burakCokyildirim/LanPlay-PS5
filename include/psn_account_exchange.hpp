// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// The PSN authorization-code exchange, shared by the Cloud Play setup and the
// LAN account sign-in. Everything here except psn_https_transport() is pure,
// so it is host-tested with a fake transport. Never log any of these values.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

namespace cloudplay {

inline constexpr const char *kPsnClientId = "ba495a24-818c-472b-b12d-ff231c1b5745";

enum class PsnExchangeError {
    None,
    BadRedirect,  // not the Remote Play redirect URL, or no code in it
    DnsBlocked,   // Sony's host name did not resolve to a public address
    Unreachable,  // no connection, TLS failure or timeout
    Rejected,     // HTTP 4xx: the code is wrong, used or expired
    BadResponse,  // any other answer
};

struct PsnAccountTokens {
    std::string access_token;
    std::string refresh_token;
    int expires_in = 0;
    std::string account_id;  // base64 of the 8-byte little-endian account ID
};

struct PsnHttpCall {
    bool post = false;
    std::string url;
    std::vector<std::string> headers;
    std::string payload;
};

struct PsnHttpOutcome {
    PsnExchangeError error = PsnExchangeError::None;  // DnsBlocked or Unreachable: no reply
    int status = 0;
    std::string body;
};

using PsnHttpFn = std::function<PsnHttpOutcome(const PsnHttpCall &)>;

// Overwrites the characters, then empties the string.
void wipe_secret(std::string &value);

std::string base64_encode(const uint8_t *data, size_t size);

// True for https://remoteplay.dl.playstation.net/remoteplay/redirect?...code=...
bool valid_psn_redirect(const std::string &url);
// The decoded `code` parameter, or empty.
std::string psn_redirect_code(const std::string &url);

// Code -> tokens -> account ID. On failure `tokens` stays empty and `error`
// holds an English sentence without any request or response data.
PsnExchangeError exchange_psn_code(const std::string &redirect_url, const PsnHttpFn &http,
                                   const std::function<void(const char *)> &progress,
                                   PsnAccountTokens &tokens, std::string &error);

#if CLOUDPLAY_PS5
// HTTPS through libchiaki's PSN transport (blocking; worker threads only).
PsnHttpOutcome psn_https_transport(const PsnHttpCall &call);
#endif

} // namespace cloudplay
