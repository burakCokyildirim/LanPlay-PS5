// SPDX-License-Identifier: GPL-3.0-or-later
#include "cloud_access_setup.hpp"

#include "psn_account_exchange.hpp"
#include "psn_resolve.h"

#include <nlohmann/json.hpp>

#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iterator>
#include <random>
#include <vector>

#if CLOUDPLAY_PS5
#include <chiaki/random.h>
#endif

namespace cloudplay {
namespace {

constexpr const char *setup_hosts[] = {
    "auth.api.sonyentertainmentnetwork.com",
    "psnow.playstation.com",
    "www.playstation.com",
    "commerce.api.np.km.playstation.net",
    "web.np.playstation.com",
    "accounts.api.playstation.com",
    "apollo2.dl.playstation.net",
    "vulcan.dl.playstation.net",
    "image.api.playstation.com",
    "gs2-sec.ww.prod.dl.playstation.net"
};

bool printable_secret(const std::string &value) {
    if (value.empty() || value.size() > 2048) return false;
    for (unsigned char ch : value)
        if (ch < 0x21 || ch > 0x7e) return false;
    return true;
}

bool public_ipv4(const std::string &value) {
    unsigned parts[4]{};
    size_t at = 0;
    for (size_t index = 0; index < 4; ++index) {
        unsigned digits = 0;
        while (at < value.size() && value[at] >= '0' && value[at] <= '9') {
            parts[index] = parts[index] * 10 + static_cast<unsigned>(value[at++] - '0');
            if (++digits > 3 || parts[index] > 255) return false;
        }
        if (!digits) return false;
        if (index != 3 && (at == value.size() || value[at++] != '.')) return false;
    }
    return at == value.size() && parts[0] > 0 && parts[0] != 10 &&
        parts[0] != 127 && parts[0] < 224 &&
        !(parts[0] == 100 && parts[1] >= 64 && parts[1] <= 127) &&
        !(parts[0] == 169 && parts[1] == 254) &&
        !(parts[0] == 172 && parts[1] >= 16 && parts[1] <= 31) &&
        !(parts[0] == 192 && parts[1] == 168);
}

bool parse_npsso(const nlohmann::json &value, std::string &npsso) {
    if (!value.is_string()) return false;
    npsso = value.get<std::string>();
    if (!npsso.empty() && npsso.front() == '{') {
        const auto document = nlohmann::json::parse(npsso, nullptr, false);
        if (!document.is_object()) return false;
        const auto found = document.find("npsso");
        if (found == document.end() || !found->is_string()) return false;
        npsso = found->get<std::string>();
    }
    if (npsso.size() >= 6 && npsso.substr(0, 6) == "npsso=") npsso.erase(0, 6);
    return printable_secret(npsso);
}

std::string random_duid() {
    std::array<uint8_t, 16> bytes{};
#if CLOUDPLAY_PS5
    if (chiaki_random_bytes_crypt(bytes.data(), bytes.size()) != CHIAKI_ERR_SUCCESS)
        return {};
#else
    std::random_device source;
    for (uint8_t &byte : bytes) byte = static_cast<uint8_t>(source());
#endif
    std::string result = "0000000700410080";
    char pair[3];
    for (uint8_t byte : bytes) {
        std::snprintf(pair, sizeof(pair), "%02x", byte);
        result += pair;
    }
    return result;
}

#if CLOUDPLAY_PS5
std::string expiry_string(int seconds) {
    const std::time_t expiry = std::time(nullptr) + seconds;
    std::tm utc{};
    gmtime_r(&expiry, &utc);
    char result[64];
    std::strftime(result, sizeof(result), "%Y-%m-%d %H:%M:%S GMT+0", &utc);
    return result;
}
#endif

} // namespace

bool parse_cloud_setup_request(std::string_view json, CloudSetupInput &input) {
    const auto document = nlohmann::json::parse(json.begin(), json.end(), nullptr, false);
    if (!document.is_object() || document.size() != 3) return false;
    const auto redirect = document.find("redirectUrl");
    const auto npsso = document.find("npsso");
    const auto resolves = document.find("dnsResolves");
    if (redirect == document.end() || !redirect->is_string() ||
        npsso == document.end() || resolves == document.end() ||
        !resolves->is_object() || resolves->size() != std::size(setup_hosts)) return false;
    CloudSetupInput parsed;
    parsed.redirect_url = redirect->get<std::string>();
    if (!valid_psn_redirect(parsed.redirect_url) || !parse_npsso(*npsso, parsed.npsso))
        return false;
    for (const char *host : setup_hosts) {
        const auto found = resolves->find(host);
        if (found == resolves->end() || !found->is_array() || found->empty() ||
            found->size() > 4) return false;
        std::string joined;
        for (const auto &address : *found) {
            if (!address.is_string()) return false;
            const std::string ip = address.get<std::string>();
            if (!public_ipv4(ip)) return false;
            if (!joined.empty()) joined += ',';
            joined += ip;
        }
        parsed.dns_resolves.emplace(host, std::move(joined));
    }
    input = std::move(parsed);
    return true;
}

std::string cloud_setup_login_url() {
    const std::string duid = random_duid();
    if (duid.empty()) return {};
    return std::string("https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?") +
        "service_entity=urn%3Aservice-entity%3Apsn&response_type=code&client_id=" +
        kPsnClientId + "&redirect_uri=https%3A%2F%2Fremoteplay.dl.playstation.net%2F"
        "remoteplay%2Fredirect&scope=psn%3Aclientapp%20referenceDataService%3A"
        "countryConfig.read%20pushNotification%3AwebSocket.desktop.connect%20"
        "sessionManager%3AremotePlaySession.system.update&request_locale=en_US&ui=pr&"
        "service_logo=ps&layout_type=popup&smcid=remoteplay&prompt=always&"
        "PlatformPrivacyWs1=minimal&duid=" + duid;
}

bool provision_cloud_access(const CloudSetupInput &input, Credentials &credentials,
                            const std::function<void(const char *)> &progress,
                            std::string &error) {
#if !CLOUDPLAY_PS5
    (void)input; (void)credentials; (void)progress;
    error = "Setup provisioning is available on PS5";
    return false;
#else
    psn_set_resolve_rules(input.dns_resolves);
    PsnAccountTokens tokens;
    if (exchange_psn_code(input.redirect_url, psn_https_transport, progress, tokens, error) !=
        PsnExchangeError::None) return false;
    Credentials result;
    result.npsso = input.npsso;
    result.psn_access_token = std::move(tokens.access_token);
    result.psn_refresh_token = std::move(tokens.refresh_token);
    result.psn_auth_token_expiry = expiry_string(tokens.expires_in);
    result.psn_account_id = std::move(tokens.account_id);
    if (!valid_credentials(result)) { error = "The generated credentials are incomplete"; return false; }
    credentials = std::move(result);
    progress("Saving settings...");
    return true;
#endif
}

} // namespace cloudplay
