// SPDX-License-Identifier: GPL-3.0-or-later
#include "psn_account_exchange.hpp"

#include <nlohmann/json.hpp>

#include <array>
#include <limits>
#include <optional>
#include <utility>

#if CLOUDPLAY_PS5
#include "psn_resolve.h"
extern "C" {
#include "../third_party/chiaki-cloud/lib/src/psn_transport.h"
}
#endif

namespace cloudplay {
namespace {

// The Remote Play client's published OAuth identity, as in chiaki-ng.
constexpr const char *kClientSecret = "mvaiZkRsAsI1IBkY";
constexpr const char *kTokenUrl = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token";
constexpr const char *kRedirectUri = "https://remoteplay.dl.playstation.net/remoteplay/redirect";
constexpr const char *kScope =
    "psn:clientapp referenceDataService:countryConfig.read "
    "pushNotification:webSocket.desktop.connect "
    "sessionManager:remotePlaySession.system.update";
constexpr size_t kRedirectMaxBytes = 8192;

bool unreserved(unsigned char ch) {
    return (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
           ch == '-' || ch == '.' || ch == '_' || ch == '~';
}

std::string url_escape(const std::string &value) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(value.size() * 3);
    for (const unsigned char ch : value) {
        if (unreserved(ch)) {
            out += static_cast<char>(ch);
            continue;
        }
        out += '%';
        out += digits[ch >> 4];
        out += digits[ch & 15];
    }
    return out;
}

int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

std::string url_unescape(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (size_t at = 0; at < value.size(); ++at) {
        const int high = value[at] == '%' && at + 2 < value.size() ? hex_digit(value[at + 1]) : -1;
        const int low = high >= 0 ? hex_digit(value[at + 2]) : -1;
        if (low < 0) {
            out += value[at];
            continue;
        }
        out += static_cast<char>(high * 16 + low);
        at += 2;
    }
    return out;
}

// Raw (still escaped) value of the query parameter `code`.
std::string_view raw_code(std::string_view url) {
    constexpr std::string_view name = "code=";
    for (size_t at = url.find(name); at != std::string_view::npos; at = url.find(name, at + 1)) {
        if (at == 0 || (url[at - 1] != '?' && url[at - 1] != '&')) continue;
        const std::string_view value = url.substr(at + name.size());
        return value.substr(0, value.find_first_of("&#"));
    }
    return {};
}

// Overwrites every string in a parsed reply.
void wipe_json(nlohmann::json &value) {
    if (value.is_string()) {
        wipe_secret(value.get_ref<std::string &>());
    } else if (value.is_structured()) {
        for (auto &child : value) wipe_json(child);
    }
}

// A parsed reply that is overwritten when it goes out of scope.
struct SecretJson {
    nlohmann::json value;
    SecretJson() = default;
    SecretJson(const SecretJson &) = delete;
    SecretJson &operator=(const SecretJson &) = delete;
    ~SecretJson() { wipe_json(value); }

    std::string take_string(const char *key) {
        const auto found = value.find(key);
        if (found == value.end() || !found->is_string()) return {};
        std::string out;
        out.swap(found->get_ref<std::string &>());
        return out;
    }
};

PsnExchangeError request_json(const PsnHttpFn &http, PsnHttpCall call, SecretJson &document,
                              std::string &error) {
    PsnHttpOutcome outcome = http(call);
    wipe_secret(call.url);
    wipe_secret(call.payload);
    if (outcome.error != PsnExchangeError::None) {
        error = "Could not connect to the account service";
        return outcome.error;
    }
    const bool success = outcome.status >= 200 && outcome.status < 300;
    if (success)
        document.value = nlohmann::json::parse(outcome.body.begin(), outcome.body.end(), nullptr, false);
    wipe_secret(outcome.body);
    if (success && document.value.is_object()) return PsnExchangeError::None;
    error = "The account service rejected the setup request";
    return outcome.status >= 400 && outcome.status < 500 ? PsnExchangeError::Rejected
                                                         : PsnExchangeError::BadResponse;
}

std::optional<uint64_t> user_id_number(const nlohmann::json &account) {
    const auto user = account.find("user_id");
    if (user == account.end()) return std::nullopt;
    uint64_t id = 0;
    if (user->is_number_unsigned()) {
        id = user->get<uint64_t>();
    } else if (user->is_string()) {
        constexpr uint64_t kMax = std::numeric_limits<uint64_t>::max();
        for (const char ch : user->get_ref<const std::string &>()) {
            if (ch < '0' || ch > '9') return std::nullopt;
            const uint64_t digit = static_cast<uint64_t>(ch - '0');
            if (id > (kMax - digit) / 10) return std::nullopt;
            id = id * 10 + digit;
        }
    }
    return id == 0 ? std::nullopt : std::optional<uint64_t>(id);
}

std::string account_id_text(uint64_t id) {
    std::array<uint8_t, 8> little_endian{};
    for (size_t index = 0; index < little_endian.size(); ++index)
        little_endian[index] = static_cast<uint8_t>(id >> (index * 8));
    return base64_encode(little_endian.data(), little_endian.size());
}

void wipe_tokens(PsnAccountTokens &tokens) {
    wipe_secret(tokens.access_token);
    wipe_secret(tokens.refresh_token);
    wipe_secret(tokens.account_id);
    tokens.expires_in = 0;
}

PsnExchangeError request_tokens(const std::string &code, const std::string &auth,
                                const PsnHttpFn &http, PsnAccountTokens &tokens,
                                std::string &error) {
    PsnHttpCall call;
    call.post = true;
    call.url = kTokenUrl;
    call.headers = {"Authorization: Basic " + auth,
                    "Content-Type: application/x-www-form-urlencoded", "Accept: application/json"};
    call.payload = "grant_type=authorization_code&code=" + url_escape(code) +
                   "&scope=" + url_escape(kScope) + "&redirect_uri=" + url_escape(kRedirectUri);
    SecretJson reply;
    const PsnExchangeError failure = request_json(http, std::move(call), reply, error);
    if (failure != PsnExchangeError::None) return failure;
    tokens.access_token = reply.take_string("access_token");
    tokens.refresh_token = reply.take_string("refresh_token");
    const auto expires = reply.value.find("expires_in");
    if (expires != reply.value.end() && expires->is_number_integer())
        tokens.expires_in = expires->get<int>();
    if (!tokens.access_token.empty() && !tokens.refresh_token.empty() && tokens.expires_in > 0)
        return PsnExchangeError::None;
    error = "The token response is incomplete";
    return PsnExchangeError::BadResponse;
}

PsnExchangeError request_account(const std::string &auth, const PsnHttpFn &http,
                                 PsnAccountTokens &tokens, std::string &error) {
    PsnHttpCall call;
    call.url = std::string(kTokenUrl) + "/" + url_escape(tokens.access_token);
    call.headers = {"Authorization: Basic " + auth, "Accept: application/json"};
    SecretJson reply;
    const PsnExchangeError failure = request_json(http, std::move(call), reply, error);
    if (failure != PsnExchangeError::None) return failure;
    const std::optional<uint64_t> id = user_id_number(reply.value);
    if (!id) {
        error = "The account response has no valid user ID";
        return PsnExchangeError::BadResponse;
    }
    tokens.account_id = account_id_text(*id);
    return PsnExchangeError::None;
}

} // namespace

void wipe_secret(std::string &value) {
    value.resize(value.capacity());  // a moved-from string may still hold its text
    volatile char *bytes = value.data();
    for (size_t i = 0; i < value.size(); ++i) bytes[i] = 0;
    value.clear();
}

std::string base64_encode(const uint8_t *data, size_t size) {
    static constexpr char digits[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((size + 2) / 3 * 4);
    for (size_t at = 0; at < size; at += 3) {
        const size_t count = size - at < 3 ? size - at : 3;
        uint32_t chunk = static_cast<uint32_t>(data[at]) << 16;
        if (count > 1) chunk |= static_cast<uint32_t>(data[at + 1]) << 8;
        if (count > 2) chunk |= data[at + 2];
        for (size_t digit = 0; digit < 4; ++digit)
            out += digit <= count ? digits[(chunk >> (18 - 6 * digit)) & 63] : '=';
    }
    return out;
}

bool valid_psn_redirect(const std::string &url) {
    const std::string prefix = std::string(kRedirectUri) + "?";
    if (url.size() > kRedirectMaxBytes || url.compare(0, prefix.size(), prefix) != 0) return false;
    for (const unsigned char ch : url)
        if (ch <= 0x20 || ch >= 0x7f) return false;
    return !raw_code(url).empty();
}

std::string psn_redirect_code(const std::string &url) {
    std::string code = url_unescape(raw_code(url));
    if (code.find('\0') != std::string::npos) wipe_secret(code);
    return code;
}

PsnExchangeError exchange_psn_code(const std::string &redirect_url, const PsnHttpFn &http,
                                   const std::function<void(const char *)> &progress,
                                   PsnAccountTokens &tokens, std::string &error) {
    error.clear();
    wipe_tokens(tokens);
    std::string code = valid_psn_redirect(redirect_url) ? psn_redirect_code(redirect_url) : "";
    if (code.empty()) {
        error = "The redirect URL has no authorization code";
        return PsnExchangeError::BadRedirect;
    }
    const std::string client = std::string(kPsnClientId) + ":" + kClientSecret;
    const std::string auth =
        base64_encode(reinterpret_cast<const uint8_t *>(client.data()), client.size());
    progress("Exchanging authorization code...");
    PsnExchangeError failure = request_tokens(code, auth, http, tokens, error);
    wipe_secret(code);
    if (failure == PsnExchangeError::None) {
        progress("Getting account information...");
        failure = request_account(auth, http, tokens, error);
    }
    if (failure != PsnExchangeError::None) wipe_tokens(tokens);
    return failure;
}

#if CLOUDPLAY_PS5
PsnHttpOutcome psn_https_transport(const PsnHttpCall &call) {
    PsnHttpOutcome outcome;
    // The transport reports a name that does not resolve like any other network
    // error; look it up first (the answer is cached) to tell the two apart.
    if (curl_slist *resolves = cloudplay_psn_resolves(call.url.c_str())) {
        curl_slist_free_all(resolves);
    } else {
        outcome.error = PsnExchangeError::DnsBlocked;
        return outcome;
    }
    std::vector<const char *> headers;
    for (const std::string &value : call.headers) headers.push_back(value.c_str());
    PsnHttpRequest request{};
    request.method = call.post ? PSN_HTTP_POST : PSN_HTTP_GET;
    request.url = call.url.c_str();
    request.headers = headers.data();
    request.headers_count = headers.size();
    request.payload = call.payload.empty() ? nullptr : call.payload.data();
    request.payload_size = call.payload.size();
    request.deadline_ms = 30000;
    request.follow_redirects = false;
    PsnHttpReply reply{};
    if (psn_http_execute(nullptr, &request, &reply) != CHIAKI_ERR_SUCCESS) {
        outcome.error = PsnExchangeError::Unreachable;
        return outcome;
    }
    outcome.status = static_cast<int>(reply.status);
    if (reply.body) {
        outcome.body.assign(reply.body, reply.body_size);
        volatile char *bytes = reply.body;
        for (size_t i = 0; i < reply.body_size; ++i) bytes[i] = 0;
    }
    psn_http_reply_clear(&reply);
    return outcome;
}
#endif

} // namespace cloudplay
