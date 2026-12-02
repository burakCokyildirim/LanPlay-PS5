// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_psn_auth.hpp"

#include "credentials.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <utility>

namespace lanplay {
namespace {

using nlohmann::json;

// The public Remote Play client identity, as in src/cloud_access_setup.cpp and
// chiaki-ng (gui/include/psnaccountid.h). It is not a user secret.
constexpr std::string_view kClient = "ba495a24-818c-472b-b12d-ff231c1b5745:mvaiZkRsAsI1IBkY";
constexpr const char *kTokenUrl = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token";
constexpr const char *kRedirectUri = "https://remoteplay.dl.playstation.net/remoteplay/redirect";
constexpr const char *kScope =
    "psn:clientapp referenceDataService:countryConfig.read "
    "pushNotification:webSocket.desktop.connect "
    "sessionManager:remotePlaySession.system.update";
// Treat the access token as expired a little early, so it outlives the connect.
constexpr int64_t kExpiryMarginSeconds = 300;
constexpr int64_t kMaxLifetimeSeconds = 400LL * 24 * 3600;
constexpr std::string_view kBase64 =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64_encode(std::string_view input) {
    std::string output;
    for (size_t at = 0; at < input.size(); at += 3) {
        uint32_t group = 0;
        for (size_t offset = 0; offset < 3; ++offset)
            group = (group << 8) |
                    (at + offset < input.size() ? static_cast<uint8_t>(input[at + offset]) : 0U);
        output += kBase64[(group >> 18) & 63];
        output += kBase64[(group >> 12) & 63];
        output += at + 1 < input.size() ? kBase64[(group >> 6) & 63] : '=';
        output += at + 2 < input.size() ? kBase64[group & 63] : '=';
    }
    return output;
}

std::string url_escape(std::string_view input) {
    std::string output;
    for (const unsigned char ch : input) {
        const bool plain = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                           (ch >= '0' && ch <= '9') || ch == '-' || ch == '.' || ch == '_' ||
                           ch == '~';
        if (plain) {
            output += static_cast<char>(ch);
        } else {
            char encoded[4];
            std::snprintf(encoded, sizeof(encoded), "%%%02X", ch);
            output += encoded;
        }
    }
    return output;
}

std::vector<std::string> common_headers() {
    return {"Authorization: Basic " + base64_encode(kClient), "Accept: application/json"};
}

PsnAuthStatus status_of(const PsnHttpResult &result) {
    if (!result.connected) return PsnAuthStatus::Network;
    if (result.status >= 200 && result.status < 300) return PsnAuthStatus::Ok;
    // OAuth reports an expired or revoked refresh token as 400 invalid_grant.
    if (result.status == 400 || result.status == 401 || result.status == 403)
        return PsnAuthStatus::Rejected;
    return PsnAuthStatus::Network;
}

bool access_active(const PsnTokens &tokens) {
    cloudplay::Credentials credentials;
    credentials.psn_auth_token_expiry = tokens.access_expiry;
    return cloudplay::psn_token_expiry_state(credentials) ==
           cloudplay::PsnTokenExpiryState::Active;
}

PsnAuthStatus refresh(PsnTokenStore &store, const PsnHttpFn &http, int64_t now,
                      PsnTokens &tokens) {
    const PsnHttpResult reply = http(psn_refresh_call(tokens.refresh_token));
    if (const PsnAuthStatus status = status_of(reply); status != PsnAuthStatus::Ok) return status;
    std::optional<PsnTokens> fresh = parse_psn_token_reply(reply.body, tokens.refresh_token, now);
    if (!fresh) return PsnAuthStatus::BadReply;
    fresh->account_id = tokens.account_id;
    // Saved before anything else: the old refresh token may be spent now.
    (void)store.replace_after_refresh(tokens.refresh_token, *fresh);
    tokens = std::move(*fresh);
    return PsnAuthStatus::Ok;
}

PsnAuthStatus look_up_account(PsnTokenStore &store, const PsnHttpFn &http, PsnTokens &tokens) {
    const PsnHttpResult reply = http(psn_account_call(tokens.access_token));
    if (const PsnAuthStatus status = status_of(reply); status != PsnAuthStatus::Ok) return status;
    std::optional<std::string> account = parse_psn_account_reply(reply.body);
    if (!account) return PsnAuthStatus::BadReply;
    tokens.account_id = std::move(*account);
    (void)store.replace_after_refresh(tokens.refresh_token, tokens);
    return PsnAuthStatus::Ok;
}

} // namespace

PsnHttpCall psn_refresh_call(const std::string &refresh_token) {
    PsnHttpCall call;
    call.post = true;
    call.url = kTokenUrl;
    call.headers = common_headers();
    call.headers.emplace_back("Content-Type: application/x-www-form-urlencoded");
    call.body = "grant_type=refresh_token&refresh_token=" + url_escape(refresh_token) +
                "&scope=" + url_escape(kScope) + "&redirect_uri=" + url_escape(kRedirectUri);
    return call;
}

PsnHttpCall psn_account_call(const std::string &access_token) {
    PsnHttpCall call;
    call.url = std::string(kTokenUrl) + "/" + url_escape(access_token);
    call.headers = common_headers();
    return call;
}

std::optional<PsnTokens> parse_psn_token_reply(std::string_view body,
                                               const std::string &old_refresh, int64_t now) {
    const json document = json::parse(body.begin(), body.end(), nullptr, false);
    if (!document.is_object()) return std::nullopt;
    const auto access = document.find("access_token");
    const auto refresh_token = document.find("refresh_token");
    const auto expires = document.find("expires_in");
    if (access == document.end() || !access->is_string() || expires == document.end() ||
        !expires->is_number_integer())
        return std::nullopt;
    const int64_t lifetime = expires->get<int64_t>();
    if (lifetime <= 0 || lifetime > kMaxLifetimeSeconds) return std::nullopt;
    PsnTokens tokens;
    tokens.access_token = access->get<std::string>();
    tokens.refresh_token = refresh_token != document.end() && refresh_token->is_string()
                               ? refresh_token->get<std::string>()
                               : old_refresh;
    tokens.access_expiry = psn_access_expiry(now, lifetime);
    if (!valid_psn_tokens(tokens)) return std::nullopt;
    return tokens;
}

std::optional<std::string> parse_psn_account_reply(std::string_view body) {
    const json document = json::parse(body.begin(), body.end(), nullptr, false);
    if (!document.is_object()) return std::nullopt;
    const auto user = document.find("user_id");
    if (user == document.end()) return std::nullopt;
    uint64_t account_id = 0;
    if (user->is_number_unsigned()) {
        account_id = user->get<uint64_t>();
    } else if (user->is_string()) {
        const std::string &text = user->get_ref<const std::string &>();
        if (text.empty() || text.size() > 20) return std::nullopt;
        for (const char ch : text) {
            if (ch < '0' || ch > '9') return std::nullopt;
            const uint64_t digit = static_cast<uint64_t>(ch - '0');
            if (account_id > (UINT64_MAX - digit) / 10) return std::nullopt;
            account_id = account_id * 10 + digit;
        }
    } else {
        return std::nullopt;
    }
    if (account_id == 0) return std::nullopt;
    std::string little_endian;
    for (int index = 0; index < 8; ++index)
        little_endian += static_cast<char>((account_id >> (index * 8)) & 0xff);
    return base64_encode(little_endian);
}

std::string psn_expiry_string(int64_t unix_time) {
    const std::time_t value = static_cast<std::time_t>(unix_time);
    std::tm utc{};
    if (!gmtime_r(&value, &utc)) return {};
    char text[64];
    const size_t size = std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M:%S GMT+0", &utc);
    return std::string(text, size);
}

std::string psn_access_expiry(int64_t now, int64_t lifetime) {
    return psn_expiry_string(std::max(now, now + lifetime - kExpiryMarginSeconds));
}

std::optional<std::vector<uint8_t>> psn_base64_decode(std::string_view text) {
    if (text.empty() || text.size() % 4 != 0) return std::nullopt;
    std::vector<uint8_t> bytes;
    uint32_t group = 0;
    size_t padding = 0;
    for (size_t index = 0; index < text.size(); ++index) {
        size_t value = 0;
        if (text[index] == '=') {
            if (index + 2 < text.size()) return std::nullopt;
            ++padding;
        } else {
            value = kBase64.find(text[index]);
            if (value == std::string_view::npos || padding) return std::nullopt;
        }
        group = (group << 6) | static_cast<uint32_t>(value);
        if (index % 4 != 3) continue;
        for (size_t byte = 0; byte < 3 - padding; ++byte)
            bytes.push_back(static_cast<uint8_t>(group >> (16 - 8 * byte)));
        group = 0;
    }
    return bytes;
}

PsnAuthStatus ensure_psn_access(PsnTokenStore &store, const PsnHttpFn &http, int64_t now,
                                PsnTokens &out) {
    std::optional<PsnTokens> saved = store.tokens();
    if (!store.ready() || !saved) return PsnAuthStatus::NotSignedIn;
    PsnTokens tokens = std::move(*saved);
    if (!access_active(tokens)) {
        const PsnAuthStatus status = refresh(store, http, now, tokens);
        if (status != PsnAuthStatus::Ok) return status;
    }
    if (tokens.account_id.empty()) {
        const PsnAuthStatus status = look_up_account(store, http, tokens);
        if (status != PsnAuthStatus::Ok) return status;
    }
    out = std::move(tokens);
    return PsnAuthStatus::Ok;
}

} // namespace lanplay
