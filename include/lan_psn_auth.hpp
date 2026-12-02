// SPDX-License-Identifier: GPL-3.0-or-later
// Access token refresh and account ID lookup, as in chiaki-ng's PSNToken and
// PSNAccountID. The HTTP transport is passed in, so this is host-testable.
#pragma once

#include "lan_psn_tokens.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lanplay {

struct PsnHttpCall {
    bool post = false;
    std::string url;  // may contain the access token: never log it
    std::vector<std::string> headers;
    std::string body;
};

struct PsnHttpResult {
    bool connected = false;  // false: no HTTP reply at all
    int status = 0;
    std::string body;
};

using PsnHttpFn = std::function<PsnHttpResult(const PsnHttpCall &)>;

enum class PsnAuthStatus {
    Ok,
    NotSignedIn,  // no opt-in or no tokens
    Rejected,     // the sign-in expired or was revoked
    Network,
    BadReply,
};

// Pure helpers.
PsnHttpCall psn_refresh_call(const std::string &refresh_token);
PsnHttpCall psn_account_call(const std::string &access_token);
// nullopt unless the reply has a usable access token. A reply without a
// refresh token keeps `old_refresh`. `now` is Unix time.
std::optional<PsnTokens> parse_psn_token_reply(std::string_view body,
                                               const std::string &old_refresh, int64_t now);
// base64 account ID (8 bytes, little endian) from a token info reply.
std::optional<std::string> parse_psn_account_reply(std::string_view body);
std::string psn_expiry_string(int64_t unix_time);
// Expiry of an access token that lives `lifetime` seconds from `now`, five
// minutes early so it outlives a connect; never before `now`.
std::string psn_access_expiry(int64_t now, int64_t lifetime);
std::optional<std::vector<uint8_t>> psn_base64_decode(std::string_view text);

// Blocking (network). Returns tokens with a current access token and an
// account ID, refreshing and saving them as needed.
PsnAuthStatus ensure_psn_access(PsnTokenStore &store, const PsnHttpFn &http, int64_t now,
                                PsnTokens &out);

} // namespace lanplay
