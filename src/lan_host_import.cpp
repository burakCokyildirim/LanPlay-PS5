// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_host_import.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdio>
#include <limits>
#include <utility>

namespace lanplay {
namespace {

using nlohmann::json;

ValidationError make_error(const char *code, std::string message, int http_status = 400) {
    return ValidationError{code, std::move(message), http_status};
}

template <typename T>
Validated<T> fail(const char *code, std::string message, int http_status = 400) {
    Validated<T> result;
    result.error = make_error(code, std::move(message), http_status);
    return result;
}

std::string entry_message(size_t index, const char *text) {
    return "Console " + std::to_string(index + 1) + ": " + text;
}

bool is_ascii_space(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' || ch == '\v' || ch == '\f';
}

std::string_view trim_ascii(std::string_view text) {
    while (!text.empty() && is_ascii_space(text.front())) text.remove_prefix(1);
    while (!text.empty() && is_ascii_space(text.back())) text.remove_suffix(1);
    return text;
}

int hex_digit(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

int base64_value(char ch) {
    if (ch >= 'A' && ch <= 'Z') return ch - 'A';
    if (ch >= 'a' && ch <= 'z') return ch - 'a' + 26;
    if (ch >= '0' && ch <= '9') return ch - '0' + 52;
    if (ch == '+' || ch == '-') return 62;
    if (ch == '/' || ch == '_') return 63;
    return -1;
}

// nlohmann 3.9 destroys nested values recursively, so cap nesting before
// parsing a 64 KiB body from the network.
bool json_depth_within(std::string_view text, size_t max_depth) {
    size_t depth = 0;
    bool in_string = false;
    bool escaped = false;
    for (const char ch : text) {
        if (in_string) {
            if (escaped) escaped = false;
            else if (ch == '\\') escaped = true;
            else if (ch == '"') in_string = false;
            continue;
        }
        if (ch == '"') {
            in_string = true;
        } else if (ch == '[' || ch == '{') {
            if (++depth > max_depth) return false;
        } else if ((ch == ']' || ch == '}') && depth > 0) {
            --depth;
        }
    }
    return true;
}

// Shared size, depth and syntax checks for both POST bodies.
std::optional<json> parse_body(std::string_view body, ValidationError &error) {
    if (auto refused = check_setup_body(body)) {
        error = std::move(*refused);
        return std::nullopt;
    }
    json document = json::parse(body.begin(), body.end(), nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
        error = make_error("invalid_json", "The request is not valid JSON.");
        return std::nullopt;
    }
    return document;
}

const std::string *string_field(const json &object, const char *key) {
    const auto it = object.find(key);
    if (it == object.end() || !it->is_string()) return nullptr;
    return it->get_ptr<const std::string *>();
}

bool is_hex_key(const std::string *text) {
    if (!text || text->size() != kLanKeySize * 2) return false;
    return std::all_of(text->begin(), text->end(), [](char ch) { return hex_digit(ch) >= 0; });
}

bool is_zero_mac(const MacAddress &mac) {
    return std::all_of(mac.begin(), mac.end(), [](uint8_t byte) { return byte == 0; });
}

// Checks one import entry; the actual decoding is left to parse_lan_hosts().
std::optional<ValidationError> check_import_entry(const json &entry, size_t index,
                                                  std::vector<MacAddress> &seen_macs) {
    if (!entry.is_object())
        return make_error("invalid_host", entry_message(index, "not a console object."));
    const auto nickname = entry.find("nickname");
    if (nickname != entry.end() &&
        (!nickname->is_string() || nickname->get_ref<const std::string &>().size() > kNicknameMaxBytes))
        return make_error("invalid_nickname",
                          entry_message(index, "nickname must be text of at most 64 bytes."));
    const std::string *mac_text = string_field(entry, "mac");
    const auto mac = mac_text ? parse_mac_text(*mac_text) : std::nullopt;
    if (!mac || is_zero_mac(*mac))
        return make_error("invalid_mac", entry_message(index, "mac must be a MAC address."));
    if (std::find(seen_macs.begin(), seen_macs.end(), *mac) != seen_macs.end())
        return make_error("duplicate_mac", entry_message(index, "the same console is listed twice."));
    seen_macs.push_back(*mac);
    const std::string *host = string_field(entry, "host");
    if (!host || !is_lan_ipv4(*host))
        return make_error("invalid_address", entry_message(index, "host must be an IPv4 address."));
    if (entry.contains("remote_host")) {
        const std::string *remote = string_field(entry, "remote_host");
        if (!remote || (!remote->empty() && !normalize_remote_address(*remote)))
            return make_error("invalid_remote_host",
                              entry_message(index, "remote_host must be an IPv4 address or a host "
                                                   "name such as home.example.net."));
    }
    if (!is_hex_key(string_field(entry, "regist_key_hex")))
        return make_error("invalid_key",
                          entry_message(index, "regist_key_hex must be 32 hex characters."));
    if (!is_hex_key(string_field(entry, "rp_key_hex")))
        return make_error("invalid_key", entry_message(index, "rp_key_hex must be 32 hex characters."));
    const auto target = entry.find("target");
    if (target != entry.end() &&
        (!target->is_number_unsigned() ||
         target->get<uint64_t>() > std::numeric_limits<uint32_t>::max()))
        return make_error("invalid_target", entry_message(index, "target must be a console target number."));
    const auto ps5 = entry.find("ps5");
    if (ps5 != entry.end() && !ps5->is_boolean())
        return make_error("invalid_target", entry_message(index, "ps5 must be true or false."));
    return std::nullopt;
}

json summary_json(const ConsoleSummary &summary) {
    json object{{"nickname", summary.nickname},
                {"mac", summary.mac},
                {"host", summary.host},
                {"ps5", summary.ps5}};
    if (!summary.state.empty()) object["state"] = summary.state;
    return object;
}

std::string dump(const json &value) {
    // Replace invalid UTF-8 (e.g. a mangled nickname) instead of throwing.
    return value.dump(-1, ' ', false, json::error_handler_t::replace) + "\n";
}

// The account ID of a POST /regist body: typed, or the one kept on this PS5.
Validated<PsnAccountId> regist_account(const json &document,
                                       const std::optional<PsnAccountId> &saved) {
    const std::string *text = string_field(document, "psn_account_id");
    const auto use_saved = document.find("use_saved_account");
    const bool wants_saved =
        use_saved != document.end() && use_saved->is_boolean() && use_saved->get<bool>();
    const bool valid_flag = use_saved == document.end() || use_saved->is_boolean();
    if (wants_saved && !document.contains("psn_account_id")) {
        if (!saved)
            return fail<PsnAccountId>(
                "no_saved_account",
                "The PS5 has no saved PSN account ID. Enter the account ID.", 409);
        Validated<PsnAccountId> result;
        result.value = saved;
        return result;
    }
    Validated<PsnAccountId> result;
    if (text && valid_flag && !wants_saved) result.value = decode_psn_account_id(*text);
    if (!result.value)
        return fail<PsnAccountId>(
            "invalid_account_id",
            "The PSN account ID must be base64 for 8 bytes (12 characters, ending in =).");
    return result;
}

} // namespace

std::optional<ValidationError> check_setup_body(std::string_view body) {
    if (body.size() > kSetupBodyMaxBytes)
        return make_error("body_too_large", "The request is larger than 64 KiB.", 413);
    if (body.empty() || !json_depth_within(body, kSetupJsonMaxDepth))
        return make_error("invalid_json", "The request is not valid JSON.");
    return std::nullopt;
}

bool is_self_address(std::string_view host, std::string_view local_ip) {
    const auto address = parse_ipv4(host);
    if (address && (*address >> 24) == 127) return true;
    if (local_ip.empty()) return false;
    const auto own = parse_ipv4(local_ip);
    return address && own ? *address == *own : host == local_ip;
}

ValidationError self_host_error() {
    ValidationError error;
    error.code = "self_host";
    error.message = kSelfHostMessage;
    error.http_status = 400;
    return error;
}

bool is_lan_ipv4(std::string_view text) {
    std::array<unsigned, 4> octets{};
    size_t part = 0;
    size_t digits = 0;
    unsigned value = 0;
    for (size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '.') {
            if (digits == 0 || part >= octets.size()) return false;
            octets[part++] = value;
            digits = 0;
            value = 0;
            continue;
        }
        const char ch = text[i];
        if (ch < '0' || ch > '9') return false;
        if (digits == 1 && value == 0) return false;  // leading zero
        if (++digits > 3) return false;
        value = value * 10 + static_cast<unsigned>(ch - '0');
        if (value > 255) return false;
    }
    if (part != octets.size()) return false;
    return octets[0] != 0 && octets[0] != 127 && octets[0] < 224;
}

std::optional<PsnAccountId> decode_psn_account_id(std::string_view text) {
    text = trim_ascii(text);
    size_t padding = 0;
    while (!text.empty() && text.back() == '=') {
        text.remove_suffix(1);
        ++padding;
    }
    // 8 bytes are 11 base64 digits (66 bits, the last 2 must be zero).
    constexpr size_t kDigits = 11;
    if (text.size() != kDigits || (padding != 0 && padding != 1)) return std::nullopt;
    PsnAccountId out{};
    uint32_t bits = 0;
    int bit_count = 0;
    size_t written = 0;
    for (const char ch : text) {
        const int value = base64_value(ch);
        if (value < 0) return std::nullopt;
        bits = (bits << 6) | static_cast<uint32_t>(value);
        bit_count += 6;
        if (bit_count >= 8) {
            bit_count -= 8;
            out[written++] = static_cast<uint8_t>((bits >> bit_count) & 0xff);
        }
    }
    if (written != out.size() || (bits & ((1u << bit_count) - 1)) != 0) return std::nullopt;
    return out;
}

std::optional<PsnAccountId> parse_account_text(std::string_view text) {
    constexpr size_t kNumericMinDigits = 12;
    constexpr size_t kNumericMaxDigits = 20;
    text = trim_ascii(text);
    const bool digits_only = text.find_first_not_of("0123456789") == std::string_view::npos;
    if (!digits_only || text.size() < kNumericMinDigits || text.size() > kNumericMaxDigits)
        return decode_psn_account_id(text);
    uint64_t number = 0;
    for (const char ch : text) {
        const uint64_t digit = static_cast<uint64_t>(ch - '0');
        if (number > (std::numeric_limits<uint64_t>::max() - digit) / 10) return std::nullopt;
        number = number * 10 + digit;
    }
    PsnAccountId id{};
    for (size_t i = 0; i < id.size(); ++i) id[i] = static_cast<uint8_t>(number >> (i * 8));
    return id;
}

std::optional<uint32_t> parse_regist_pin(std::string_view text) {
    if (text.size() != kRegistPinDigits) return std::nullopt;
    uint32_t pin = 0;
    for (const char ch : text) {
        if (ch < '0' || ch > '9') return std::nullopt;
        pin = pin * 10 + static_cast<uint32_t>(ch - '0');
    }
    return pin;
}

std::optional<MacAddress> parse_mac_text(std::string_view text) {
    if (text.size() != 17) return std::nullopt;
    const char separator = text[2];
    if (separator != ':' && separator != '-') return std::nullopt;
    MacAddress mac{};
    for (size_t i = 0; i < mac.size(); ++i) {
        const size_t at = i * 3;
        if (i > 0 && text[at - 1] != separator) return std::nullopt;
        const int high = hex_digit(text[at]);
        const int low = hex_digit(text[at + 1]);
        if (high < 0 || low < 0) return std::nullopt;
        mac[i] = static_cast<uint8_t>((high << 4) | low);
    }
    return mac;
}

Validated<RegistRequest> parse_regist_request(std::string_view body,
                                              const std::optional<PsnAccountId> &saved) {
    ValidationError error;
    const auto document = parse_body(body, error);
    if (!document) return fail<RegistRequest>(error.code, error.message, error.http_status);
    RegistRequest request;
    const std::string *host = string_field(*document, "host");
    if (!host || !is_lan_ipv4(*host))
        return fail<RegistRequest>("invalid_address", "Enter the console's IPv4 address, e.g. 192.168.1.50.");
    request.host = *host;
    const std::string *pin_text = string_field(*document, "pin");
    const auto pin = pin_text ? parse_regist_pin(*pin_text) : std::nullopt;
    if (!pin)
        return fail<RegistRequest>("invalid_pin", "The PIN must be the 8 digits shown on the console.");
    request.pin = *pin;
    const Validated<PsnAccountId> account = regist_account(*document, saved);
    if (!account.ok())
        return fail<RegistRequest>(account.error.code, account.error.message,
                                   account.error.http_status);
    request.psn_account_id = *account.value;
    Validated<RegistRequest> result;
    result.value = std::move(request);
    return result;
}

Validated<std::vector<LanHost>> parse_hosts_import(std::string_view body) {
    using Hosts = std::vector<LanHost>;
    ValidationError error;
    const auto document = parse_body(body, error);
    if (!document) return fail<Hosts>(error.code, error.message, error.http_status);
    const auto version = document->find("version");
    if (version == document->end() || !version->is_number_integer() ||
        version->get<int64_t>() != 1)
        return fail<Hosts>("unsupported_version", "Only lan_hosts version 1 can be imported.");
    const auto entries = document->find("hosts");
    if (entries == document->end() || !entries->is_array())
        return fail<Hosts>("missing_hosts", "The import has no hosts list.");
    if (entries->empty()) return fail<Hosts>("no_hosts", "Select at least one console to import.");
    if (entries->size() > kImportMaxHosts)
        return fail<Hosts>("too_many_hosts", "Import at most 16 consoles at a time.");
    std::vector<MacAddress> seen_macs;
    for (size_t i = 0; i < entries->size(); ++i) {
        if (auto entry_error = check_import_entry((*entries)[i], i, seen_macs))
            return fail<Hosts>(entry_error->code, entry_error->message, entry_error->http_status);
    }
    LanHostsResult parsed = parse_lan_hosts(body);
    if (!parsed.error.empty() || parsed.rejected != 0 || parsed.hosts.size() != entries->size())
        return fail<Hosts>("invalid_host", "The import contains an invalid console.");
    Validated<Hosts> result;
    result.value = std::move(parsed.hosts);
    return result;
}

MergeResult merge_hosts_by_mac(const std::vector<LanHost> &existing,
                               const std::vector<LanHost> &incoming) {
    MergeResult result;
    result.hosts = existing;
    for (const LanHost &host : incoming) {
        const auto match = std::find_if(result.hosts.begin(), result.hosts.end(),
                                        [&](const LanHost &known) { return known.mac == host.mac; });
        if (match == result.hosts.end()) {
            result.hosts.push_back(host);
            ++result.added;
            continue;
        }
        LanHost replacement = host;
        if (replacement.nickname.empty()) replacement.nickname = match->nickname;
        if (replacement.remote_host.empty()) replacement.remote_host = match->remote_host;
        *match = std::move(replacement);
        ++result.updated;
    }
    if (result.hosts.size() > kLanHostsMaxCount) {
        MergeResult full;
        full.hosts = existing;
        full.ok = false;
        return full;
    }
    return result;
}

RemoveResult remove_host_by_mac(const std::vector<LanHost> &hosts, const MacAddress &mac) {
    RemoveResult result;
    result.hosts.reserve(hosts.size());
    for (const LanHost &host : hosts) {
        if (host.mac == mac) result.removed = true;
        else result.hosts.push_back(host);
    }
    return result;
}

const LanHost *find_host_by_address(const std::vector<LanHost> &hosts, std::string_view address) {
    const auto match = std::find_if(hosts.begin(), hosts.end(),
                                    [&](const LanHost &host) { return host.host == address; });
    return match == hosts.end() ? nullptr : &*match;
}

ConsoleSummary summarize_host(const LanHost &host) {
    return ConsoleSummary{host.nickname, format_mac(host.mac), host.host, host.ps5, {}};
}

std::string validation_error_json(const ValidationError &error) {
    return dump(json{{"status", error.code}, {"message", error.message}});
}

std::string import_result_json(const MergeResult &result) {
    if (!result.ok)
        return dump(json{{"status", "too_many_hosts"},
                         {"message", "LanPlay can keep at most 32 consoles. Remove one first."}});
    std::string message = "Added " + std::to_string(result.added) +
                          (result.added == 1 ? " console" : " consoles");
    if (result.updated > 0)
        message += ", updated " + std::to_string(result.updated) + " already registered";
    message += ".";
    return dump(json{{"status", "imported"},
                     {"added", result.added},
                     {"updated", result.updated},
                     {"message", message}});
}

std::string consoles_json(const std::vector<LanHost> &registered,
                          const std::vector<ConsoleSummary> &discovered) {
    json registered_list = json::array();
    for (const LanHost &host : registered) registered_list.push_back(summary_json(summarize_host(host)));
    json discovered_list = json::array();
    for (const ConsoleSummary &summary : discovered) discovered_list.push_back(summary_json(summary));
    return dump(json{{"registered", std::move(registered_list)},
                     {"discovered", std::move(discovered_list)}});
}

} // namespace lanplay
