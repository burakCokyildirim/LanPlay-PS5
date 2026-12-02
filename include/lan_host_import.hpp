// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "lan_hosts.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lanplay {

// Limits for the "Add console" endpoints of the setup HTTP server.
inline constexpr size_t kSetupBodyMaxBytes = 64 * 1024;
inline constexpr size_t kSetupJsonMaxDepth = 8;
inline constexpr size_t kPsnAccountIdSize = 8;  // CHIAKI_PSN_ACCOUNT_ID_SIZE
inline constexpr size_t kRegistPinDigits = 8;
inline constexpr size_t kImportMaxHosts = 16;
inline constexpr size_t kLanHostsMaxCount = 32;
inline constexpr size_t kNicknameMaxBytes = 64;

using MacAddress = LanMac;
using PsnAccountId = std::array<uint8_t, kPsnAccountIdSize>;

// A validated POST /regist body. Never log `pin` or `psn_account_id`.
struct RegistRequest {
    std::string host;  // IPv4 dotted quad
    uint32_t pin = 0;
    PsnAccountId psn_account_id{};
};

// Why a request body was refused. `code` is a stable snake_case id (the
// response's "status"), `message` English text for people. Neither ever
// contains request data; import errors only add the 1-based entry number.
struct ValidationError {
    const char *code = "";
    std::string message;
    int http_status = 400;
};

template <typename T>
struct Validated {
    std::optional<T> value;
    ValidationError error;
    bool ok() const { return value.has_value(); }
};

// Strict dotted-quad IPv4 for a console on the LAN: four decimal octets, no
// leading zeros; rejects 0.x, loopback, multicast/reserved and broadcast.
bool is_lan_ipv4(std::string_view text);

// Base64 (standard or URL-safe alphabet, padding optional) that decodes to
// exactly 8 bytes, in canonical form. Surrounding ASCII whitespace is ignored.
std::optional<PsnAccountId> decode_psn_account_id(std::string_view text);
// What a person may type: base64 for 8 bytes, or the numeric account ID (12 to
// 20 digits, converted to 8 little-endian bytes like chiaki-ng does).
std::optional<PsnAccountId> parse_account_text(std::string_view text);

// Exactly eight ASCII digits ("01234567" is valid).
std::optional<uint32_t> parse_regist_pin(std::string_view text);

// Strict form for request bodies: "aa:bb:cc:dd:ee:ff" or with '-', one separator
// kind throughout. lan_hosts.hpp's parse_mac is the lenient form (bare hex too).
std::optional<MacAddress> parse_mac_text(std::string_view text);

// Size and nesting limits for a setup POST body; nullopt when it may be parsed.
std::optional<ValidationError> check_setup_body(std::string_view body);

// POST /regist: {"host":"192.168.1.50","pin":"12345678","psn_account_id":"<base64>"},
// or "use_saved_account":true in place of psn_account_id (needs `saved`).
Validated<RegistRequest> parse_regist_request(
    std::string_view body, const std::optional<PsnAccountId> &saved = std::nullopt);

// POST /hosts/import: a lan_hosts.json v1 document ({"version":1,"hosts":[...]})
// with 1..kImportMaxHosts entries. All-or-nothing: one bad entry rejects the
// body. Entries need a non-zero MAC, an IPv4 host and 32-hex-digit keys; an
// optional "remote_host" must pass normalize_remote_address (or be empty).
Validated<std::vector<LanHost>> parse_hosts_import(std::string_view body);

struct MergeResult {
    std::vector<LanHost> hosts;
    size_t added = 0;
    size_t updated = 0;  // MAC was already registered: keys, target and address replaced
    bool ok = true;      // false if the result would exceed kLanHostsMaxCount (hosts unchanged)
};

// Returns `existing` with `incoming` merged in by MAC. A replaced entry keeps
// its position, and its nickname and remote address when the incoming ones
// are empty.
MergeResult merge_hosts_by_mac(const std::vector<LanHost> &existing,
                               const std::vector<LanHost> &incoming);

struct RemoveResult {
    std::vector<LanHost> hosts;
    bool removed = false;
};

RemoveResult remove_host_by_mac(const std::vector<LanHost> &hosts, const MacAddress &mac);

// True when `host` is the PS5 running LanPlay: a loopback address or
// `local_ip` (this PS5's own LAN address, empty when unknown). Streaming to
// itself sends the console into a video feedback loop.
bool is_self_address(std::string_view host, std::string_view local_ip);
inline constexpr const char *kSelfHostMessage = "That is this PS5. Add the other console.";
// 400 "self_host" with kSelfHostMessage.
ValidationError self_host_error();

// The registered console that uses `address`, if any.
const LanHost *find_host_by_address(const std::vector<LanHost> &hosts, std::string_view address);

// Non-secret view of a console for HTTP responses.
struct ConsoleSummary {
    std::string nickname;
    std::string mac;  // format_mac()
    std::string host;
    bool ps5 = true;
    std::string state;  // discovered consoles: "ready" / "standby"; empty for registered ones
};

ConsoleSummary summarize_host(const LanHost &host);  // drops both keys

// Response bodies. None of them can carry key material.
std::string validation_error_json(const ValidationError &error);
std::string import_result_json(const MergeResult &result);
// GET /consoles: {"registered":[...],"discovered":[...]}
std::string consoles_json(const std::vector<LanHost> &registered,
                          const std::vector<ConsoleSummary> &discovered);

} // namespace lanplay
