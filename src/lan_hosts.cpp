// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_hosts.hpp"
#include "storage_io.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <mutex>

namespace lanplay {
namespace {

// Serializes every read-modify-write of lan_hosts.json in this process
// (discovery IP healing, registration, manual edits).
std::mutex g_hosts_file_mutex;

constexpr const char *kRemoteHostMember = "remote_host";
constexpr size_t kDnsLabelMaxLength = 63;

int hex_value(char ch) {
    if (ch >= '0' && ch <= '9') return ch - '0';
    if (ch >= 'a' && ch <= 'f') return ch - 'a' + 10;
    if (ch >= 'A' && ch <= 'F') return ch - 'A' + 10;
    return -1;
}

// Decodes exactly out.size() bytes of hex; separators ':' or '-' are allowed
// only when `allow_separators` is set (MAC addresses).
template <size_t N>
bool decode_hex(std::string_view text, std::array<uint8_t, N> &out, bool allow_separators) {
    std::array<uint8_t, N> result{};
    size_t written = 0;
    int high = -1;
    for (const char ch : text) {
        if (allow_separators && (ch == ':' || ch == '-')) {
            if (high >= 0) return false;
            continue;
        }
        const int value = hex_value(ch);
        if (value < 0) return false;
        if (high < 0) {
            high = value;
            continue;
        }
        if (written >= N) return false;
        result[written++] = static_cast<uint8_t>((high << 4) | value);
        high = -1;
    }
    if (high >= 0 || written != N) return false;
    out = result;
    return true;
}

template <size_t N>
std::string encode_hex(const std::array<uint8_t, N> &bytes, char separator = '\0') {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string text;
    text.reserve(N * 3);
    for (size_t i = 0; i < N; ++i) {
        if (separator && i > 0) text += separator;
        text += kDigits[bytes[i] >> 4];
        text += kDigits[bytes[i] & 0x0f];
    }
    return text;
}

// Best-effort scrub of buffers that held key material.
void wipe(std::string &text) {
    volatile char *data = text.data();
    for (size_t i = 0; i < text.size(); ++i) data[i] = 0;
    text.clear();
}

bool read_string(const nlohmann::json &entry, const char *key, std::string &out) {
    const auto it = entry.find(key);
    if (it == entry.end() || !it->is_string()) return false;
    out = it->get<std::string>();
    return true;
}

bool parse_entry(const nlohmann::json &entry, LanHost &host) {
    if (!entry.is_object()) return false;
    LanHost parsed;
    std::string mac;
    std::string regist_hex;
    std::string rp_hex;
    if (!read_string(entry, "host", parsed.host) || parsed.host.empty() ||
        parsed.host.size() > 253)
        return false;
    if (!read_string(entry, "mac", mac) || !decode_hex(mac, parsed.mac, true)) return false;
    if (!read_string(entry, "regist_key_hex", regist_hex) ||
        !decode_hex(regist_hex, parsed.regist_key, false))
        return false;
    if (!read_string(entry, "rp_key_hex", rp_hex) || !decode_hex(rp_hex, parsed.morning, false))
        return false;
    std::string remote;
    if (read_string(entry, kRemoteHostMember, remote)) {
        if (auto canonical = normalize_remote_address(remote))
            parsed.remote_host = std::move(*canonical);
    }
    (void)read_string(entry, "nickname", parsed.nickname);
    if (parsed.nickname.size() > 64) parsed.nickname.resize(64);
    const auto target = entry.find("target");
    if (target != entry.end() && target->is_number_unsigned())
        parsed.target = target->get<uint32_t>();
    const auto ps5 = entry.find("ps5");
    parsed.ps5 = ps5 != entry.end() && ps5->is_boolean() ? ps5->get<bool>()
                                                          : parsed.target >= kPs5TargetMin;
    const auto key_type = entry.find("rp_key_type");
    if (key_type != entry.end() && key_type->is_number_unsigned() &&
        key_type->get<uint64_t>() <= UINT32_MAX)
        parsed.rp_key_type = key_type->get<uint32_t>();
    host = std::move(parsed);
    return true;
}

template <typename Json>
bool is_version_1(const Json &document) {
    const auto version = document.find("version");
    return version != document.end() && version->is_number_unsigned() &&
           version->template get<uint64_t>() == 1;
}

bool is_space(char ch) {
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

std::string_view trim(std::string_view input) {
    while (!input.empty() && is_space(input.front())) input.remove_prefix(1);
    while (!input.empty() && is_space(input.back())) input.remove_suffix(1);
    return input;
}

bool is_digit(char ch) { return ch >= '0' && ch <= '9'; }

// A label inet_aton reads as a number: digits, or "0x" and hex digits.
bool numeric_label(std::string_view label) {
    if (label.size() >= 2 && label[0] == '0' && label[1] == 'x')
        return std::all_of(label.begin() + 2, label.end(),
                           [](char ch) { return is_digit(ch) || (ch >= 'a' && ch <= 'f'); });
    return std::all_of(label.begin(), label.end(), is_digit);
}

// Every label numeric: an address in disguise ("0xc0.0xa8.1.0x32"), not a name.
bool numeric_name(std::string_view name) {
    size_t start = 0;
    for (;;) {
        const size_t dot = name.find('.', start);
        if (!numeric_label(name.substr(start, dot == std::string_view::npos ? dot : dot - start)))
            return false;
        if (dot == std::string_view::npos) return true;
        start = dot + 1;
    }
}

// Applies `change` to every entry whose MAC is `mac`; it returns true when it
// modified the entry. The document is written back only after a change, with
// every other member kept as parsed (key strings keep their exact text).
template <typename Change>
HostIpUpdate update_entries(std::string &json_text, const LanMac &mac, Change change) {
    using Json = nlohmann::ordered_json;
    try {
        Json document = Json::parse(json_text, nullptr, false);
        if (document.is_discarded() || !document.is_object()) return HostIpUpdate::InvalidDocument;
        if (!is_version_1(document)) return HostIpUpdate::InvalidDocument;
        const auto hosts = document.find("hosts");
        if (hosts == document.end() || !hosts->is_array()) return HostIpUpdate::InvalidDocument;

        bool found = false;
        bool changed = false;
        for (auto &entry : *hosts) {
            if (!entry.is_object()) continue;
            const auto entry_mac = entry.find("mac");
            if (entry_mac == entry.end() || !entry_mac->is_string()) continue;
            const auto decoded = parse_mac(entry_mac->get<std::string>());
            if (!decoded || *decoded != mac) continue;
            found = true;
            changed = change(entry) || changed;
        }
        if (!found) return HostIpUpdate::NotFound;
        if (!changed) return HostIpUpdate::Unchanged;
        std::string updated = document.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
        if (updated.size() > kLanHostsMaxBytes) {  // would not load back
            wipe(updated);
            return HostIpUpdate::InvalidDocument;
        }
        wipe(json_text);
        json_text = std::move(updated);
        return HostIpUpdate::Updated;
    } catch (const nlohmann::json::exception &) {
        return HostIpUpdate::InvalidDocument;
    }
}

// Read-modify-write of `path` under the file lock, saved atomically.
template <typename Update>
HostIpUpdate update_file(const std::string &path, Update update) {
    std::lock_guard<std::mutex> lock(g_hosts_file_mutex);
    std::string text;
    if (!cloudplay::storage_read_file(path, kLanHostsMaxBytes, text)) return HostIpUpdate::ReadFailed;
    HostIpUpdate result = update(text);
    if (result == HostIpUpdate::Updated && !cloudplay::storage_write_atomic(path, text))
        result = HostIpUpdate::WriteFailed;
    wipe(text);
    return result;
}

} // namespace

LanHostsResult parse_lan_hosts(std::string_view json_text) {
    LanHostsResult result;
    const nlohmann::json document = nlohmann::json::parse(json_text, nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
        result.error = "invalid_json";
        return result;
    }
    if (!is_version_1(document)) {
        result.error = "unsupported_version";
        return result;
    }
    const auto hosts = document.find("hosts");
    if (hosts == document.end() || !hosts->is_array()) {
        result.error = "missing_hosts";
        return result;
    }
    for (const auto &entry : *hosts) {
        LanHost host;
        if (parse_entry(entry, host))
            result.hosts.push_back(std::move(host));
        else
            ++result.rejected;
    }
    return result;
}

LanHostsResult load_lan_hosts(const std::string &path) {
    std::string text;
    if (!cloudplay::storage_read_file(path, kLanHostsMaxBytes, text)) {
        LanHostsResult result;
        result.error = "missing";
        return result;
    }
    LanHostsResult result = parse_lan_hosts(text);
    wipe(text);
    return result;
}

std::string serialize_lan_hosts(const std::vector<LanHost> &hosts) {
    using Json = nlohmann::ordered_json;
    Json entries = Json::array();
    for (const LanHost &host : hosts) {
        Json entry = Json::object();
        entry["nickname"] = host.nickname;
        entry["mac"] = format_mac(host.mac);
        entry["target"] = host.target;
        entry["ps5"] = host.ps5;
        entry["host"] = host.host;
        if (!host.remote_host.empty()) entry[kRemoteHostMember] = host.remote_host;
        entry["regist_key_hex"] = encode_hex(host.regist_key);
        entry["rp_key_hex"] = encode_hex(host.morning);
        entry["rp_key_type"] = host.rp_key_type;
        entries.push_back(std::move(entry));
    }
    Json document = Json::object();
    document["version"] = 1;
    document["hosts"] = std::move(entries);
    return document.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
}

bool save_lan_hosts(const std::vector<LanHost> &hosts, const std::string &path) {
    std::string text = serialize_lan_hosts(hosts);
    bool saved = false;
    {
        std::lock_guard<std::mutex> lock(g_hosts_file_mutex);
        saved = cloudplay::storage_write_atomic(path, text);
    }
    wipe(text);
    return saved;
}

const char *host_ip_update_name(HostIpUpdate result) {
    switch (result) {
    case HostIpUpdate::Updated: return "updated";
    case HostIpUpdate::Unchanged: return "unchanged";
    case HostIpUpdate::NotFound: return "not_found";
    case HostIpUpdate::InvalidAddress: return "invalid_address";
    case HostIpUpdate::InvalidDocument: return "invalid_document";
    case HostIpUpdate::ReadFailed: return "read_failed";
    case HostIpUpdate::WriteFailed: return "write_failed";
    }
    return "unknown";
}

HostIpUpdate update_host_ip_in_document(std::string &json_text, const LanMac &mac,
                                        std::string_view address) {
    const auto parsed_address = parse_ipv4(address);
    if (!parsed_address || !is_host_ipv4(*parsed_address)) return HostIpUpdate::InvalidAddress;
    const std::string canonical = format_ipv4(*parsed_address);
    return update_entries(json_text, mac, [&](nlohmann::ordered_json &entry) {
        const auto host = entry.find("host");
        if (host != entry.end() && host->is_string() && host->get<std::string>() == canonical)
            return false;
        entry["host"] = canonical;
        return true;
    });
}

HostIpUpdate update_host_ip(const LanMac &mac, std::string_view address, const std::string &path) {
    return update_file(path, [&](std::string &text) {
        return update_host_ip_in_document(text, mac, address);
    });
}

HostIpUpdate update_host_remote_in_document(std::string &json_text, const LanMac &mac,
                                            std::string_view remote) {
    if (!remote.empty()) {
        const auto canonical = normalize_remote_address(remote);
        if (!canonical || *canonical != remote) return HostIpUpdate::InvalidAddress;
    }
    using Json = nlohmann::ordered_json;
    const std::string value(remote);
    return update_entries(json_text, mac, [&](Json &entry) {
        const auto current = entry.find(kRemoteHostMember);
        if (value.empty()) {
            if (current == entry.end()) return false;
            entry.erase(current);
            return true;
        }
        if (current != entry.end() && current->is_string() && current->get<std::string>() == value)
            return false;
        // Rebuilt so the member sits right after "host", as serialize_lan_hosts writes it.
        Json rebuilt = Json::object();
        bool placed = false;
        for (auto it = entry.begin(); it != entry.end(); ++it) {
            if (it.key() == kRemoteHostMember) continue;
            rebuilt[it.key()] = std::move(it.value());
            if (it.key() == "host") {
                rebuilt[kRemoteHostMember] = value;
                placed = true;
            }
        }
        if (!placed) rebuilt[kRemoteHostMember] = value;
        entry = std::move(rebuilt);
        return true;
    });
}

HostIpUpdate update_host_remote(const LanMac &mac, std::string_view remote,
                                const std::string &path) {
    return update_file(path, [&](std::string &text) {
        return update_host_remote_in_document(text, mac, remote);
    });
}

std::optional<LanMac> parse_mac(std::string_view text) {
    LanMac mac{};
    if (!decode_hex(text, mac, true)) return std::nullopt;
    return mac;
}

std::string format_mac(const LanMac &mac) {
    return encode_hex(mac, ':');
}

std::optional<uint32_t> parse_ipv4(std::string_view text) {
    uint32_t address = 0;
    size_t at = 0;
    for (int part = 0; part < 4; ++part) {
        if (part > 0) {
            if (at >= text.size() || text[at] != '.') return std::nullopt;
            ++at;
        }
        const size_t start = at;
        uint32_t value = 0;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
            if (at - start == 3) return std::nullopt;
            value = value * 10 + static_cast<uint32_t>(text[at] - '0');
            ++at;
        }
        const size_t digits = at - start;
        if (digits == 0 || value > 255) return std::nullopt;
        if (digits > 1 && text[start] == '0') return std::nullopt;
        address = (address << 8) | value;
    }
    if (at != text.size()) return std::nullopt;
    return address;
}

std::string format_ipv4(uint32_t address) {
    return std::to_string(address >> 24) + '.' + std::to_string((address >> 16) & 0xff) + '.' +
           std::to_string((address >> 8) & 0xff) + '.' + std::to_string(address & 0xff);
}

bool is_host_ipv4(uint32_t address) {
    const uint32_t first = address >> 24;
    return first != 0 && first != 127 && first < 224;
}

std::optional<std::string> normalize_host_ipv4(std::string_view input) {
    const auto address = parse_ipv4(trim(input));
    if (!address || !is_host_ipv4(*address)) return std::nullopt;
    return format_ipv4(*address);
}

bool is_private_ipv4(uint32_t address) {
    return (address >> 24) == 10 || (address >> 20) == 0xac1 || (address >> 16) == 0xc0a8 ||
           (address >> 16) == 0xa9fe;
}

std::optional<std::string> normalize_remote_address(std::string_view input) {
    input = trim(input);
    if (input.empty() || input.size() > kRemoteAddressMaxLength + 1) return std::nullopt;
    if (const auto address = parse_ipv4(input)) {
        if (!is_host_ipv4(*address)) return std::nullopt;
        return format_ipv4(*address);
    }
    std::string name(input);
    if (name.back() == '.') name.pop_back();  // fully qualified form
    if (name.empty() || name.size() > kRemoteAddressMaxLength) return std::nullopt;
    size_t label = 0;
    for (size_t at = 0; at <= name.size(); ++at) {
        if (at == name.size() || name[at] == '.') {
            const size_t length = at - label;
            if (length == 0 || length > kDnsLabelMaxLength) return std::nullopt;
            if (name[label] == '-' || name[at - 1] == '-') return std::nullopt;
            label = at + 1;
            continue;
        }
        char &ch = name[at];
        if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
        if (!(ch >= 'a' && ch <= 'z') && !is_digit(ch) && ch != '-') return std::nullopt;
    }
    // "198.51.100" or "1.2.3.4.5" is a mistyped address, not a name.
    const size_t last_dot = name.rfind('.');
    const std::string_view top = std::string_view(name).substr(
        last_dot == std::string::npos ? 0 : last_dot + 1);
    if (std::all_of(top.begin(), top.end(), is_digit) || numeric_name(name)) return std::nullopt;
    if (name == "localhost") return std::nullopt;
    return name;
}

std::optional<std::string> parse_remote_address_input(std::string_view input) {
    if (trim(input).empty()) return std::string();
    return normalize_remote_address(input);
}

} // namespace lanplay
