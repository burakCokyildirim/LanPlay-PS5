// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_state.hpp"
#include "storage_io.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <optional>

namespace lanplay {
namespace {

constexpr int kStateVersion = 1;

std::optional<LanHostUse> parse_use(const nlohmann::json &entry) {
    if (!entry.is_object()) return std::nullopt;
    const auto mac = entry.find("mac");
    const auto used = entry.find("last_used");
    if (mac == entry.end() || !mac->is_string()) return std::nullopt;
    if (used == entry.end() || !used->is_number_integer()) return std::nullopt;
    const auto parsed_mac = parse_mac(mac->get<std::string>());
    const int64_t when = used->get<int64_t>();
    if (!parsed_mac || when <= 0) return std::nullopt;
    return LanHostUse{*parsed_mac, when};
}

// Newest first, one entry per MAC, at most kLanStateMaxHosts.
LanState normalized(std::vector<LanHostUse> uses) {
    std::stable_sort(uses.begin(), uses.end(), [](const LanHostUse &a, const LanHostUse &b) {
        return a.last_used > b.last_used;
    });
    LanState state;
    for (const LanHostUse &use : uses) {
        const bool seen = std::any_of(state.hosts.begin(), state.hosts.end(),
                                      [&](const LanHostUse &kept) { return kept.mac == use.mac; });
        if (!seen && state.hosts.size() < kLanStateMaxHosts) state.hosts.push_back(use);
    }
    return state;
}

} // namespace

int64_t last_used(const LanState &state, const MacAddress &mac) {
    const auto it = std::find_if(state.hosts.begin(), state.hosts.end(),
                                 [&](const LanHostUse &use) { return use.mac == mac; });
    return it == state.hosts.end() ? 0 : it->last_used;
}

LanState with_last_used(const LanState &state, const MacAddress &mac, int64_t when) {
    std::vector<LanHostUse> uses;
    uses.reserve(state.hosts.size() + 1);
    uses.push_back(LanHostUse{mac, when});
    for (const LanHostUse &use : state.hosts)
        if (use.mac != mac) uses.push_back(use);
    return normalized(std::move(uses));
}

std::string serialize_lan_state(const LanState &state) {
    nlohmann::json hosts = nlohmann::json::array();
    for (const LanHostUse &use : state.hosts)
        hosts.push_back({{"mac", format_mac(use.mac)}, {"last_used", use.last_used}});
    const nlohmann::json document{{"version", kStateVersion}, {"hosts", std::move(hosts)}};
    return document.dump();
}

LanState parse_lan_state(std::string_view json_text) {
    const nlohmann::json document = nlohmann::json::parse(json_text, nullptr, false);
    if (document.is_discarded() || !document.is_object()) return {};
    const auto version = document.find("version");
    if (version == document.end() || !version->is_number_integer() ||
        version->get<int>() != kStateVersion)
        return {};
    const auto hosts = document.find("hosts");
    if (hosts == document.end() || !hosts->is_array()) return {};
    std::vector<LanHostUse> uses;
    for (const auto &entry : *hosts)
        if (const auto use = parse_use(entry)) uses.push_back(*use);
    return normalized(std::move(uses));
}

LanState load_lan_state(const std::string &path) {
    std::string text;
    if (!cloudplay::storage_read_file(path, kLanStateMaxBytes, text)) return {};
    return parse_lan_state(text);
}

bool save_lan_state(const LanState &state, const std::string &path) {
    return cloudplay::storage_write_atomic(path, serialize_lan_state(state));
}

int64_t lan_unix_now() {
    using namespace std::chrono;
    return static_cast<int64_t>(
        duration_cast<seconds>(system_clock::now().time_since_epoch()).count());
}

} // namespace lanplay
