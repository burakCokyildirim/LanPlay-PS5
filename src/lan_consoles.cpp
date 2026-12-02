// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_consoles.hpp"

#include <algorithm>

namespace lanplay {
namespace {

constexpr size_t kColumns = static_cast<size_t>(kConsoleColumns);
constexpr size_t kVisibleRows = static_cast<size_t>(kConsoleVisibleRows);
constexpr int64_t kMinute = 60;
constexpr int64_t kHour = 60 * kMinute;
constexpr int64_t kDay = 24 * kHour;
constexpr int64_t kYear = 365 * kDay;

size_t clamp_index(size_t index, size_t count) {
    return count == 0 ? 0 : std::min(index, count - 1);
}

const char *console_badge(const LanHost &host) {
    return host.ps5 ? "PS5" : "PS4";
}

// States a console can show at its remote address.
bool answers(HostPresence presence) {
    return presence == HostPresence::Ready || presence == HostPresence::Standby ||
           presence == HostPresence::Waking;
}

// Found at the remote address, and still has one.
bool shown_remote(const LanHost &host, const ConsoleLive &live) {
    return live.remote && answers(live.presence) && !host.remote_host.empty();
}

} // namespace

const char *console_route_name(ConsoleRoute route) {
    switch (route) {
    case ConsoleRoute::Remote: return "remote";
    case ConsoleRoute::Psn: return "psn";
    case ConsoleRoute::Lan: break;
    }
    return "lan";
}

ConsoleAction choose_console_action(const LanHost &host, const ConsoleLive &live, bool psn_ready) {
    if (answers(live.presence)) {
        const ConsoleRoute route = shown_remote(host, live) ? ConsoleRoute::Remote : ConsoleRoute::Lan;
        return ConsoleAction{route, live.presence != HostPresence::Ready};
    }
    // Not heard from yet: the LAN, as at home the public address only works
    // with NAT loopback. Offline on the LAN: the remote address, else PSN.
    if (live.presence != HostPresence::Offline) return ConsoleAction{ConsoleRoute::Lan, false};
    if (!host.remote_host.empty()) return ConsoleAction{ConsoleRoute::Remote, false};
    // PSN lists PS5 consoles by name only (match_psn_device).
    if (psn_ready && host.ps5 && !host.nickname.empty()) return ConsoleAction{ConsoleRoute::Psn, false};
    return ConsoleAction{ConsoleRoute::Lan, false};
}

std::string console_presence_label(const ConsoleLive &live) {
    std::string label = presence_label(live.presence);
    if (live.remote && answers(live.presence)) label += " \xC2\xB7 remote";
    return label;
}

size_t move_console_selection(size_t index, size_t count, int dx, int dy) {
    if (count == 0) return 0;
    index = clamp_index(index, count);
    const size_t row = index / kColumns;
    const size_t column = index % kColumns;
    if (dx > 0 && column + 1 < kColumns && index + 1 < count) return index + 1;
    if (dx < 0 && column > 0) return index - 1;
    if (dy > 0) {
        if (index + kColumns < count) return index + kColumns;
        const size_t last_row = (count - 1) / kColumns;
        return row < last_row ? count - 1 : index;
    }
    if (dy < 0 && row > 0) return index - kColumns;
    return index;
}

ConsoleInput apply_console_key(const ConsolesFocus &focus, size_t count, ConsoleKey key) {
    ConsolesFocus next{clamp_index(focus.selected, count), focus.details_open && count > 0};
    if (count == 0) return {next};
    if (next.details_open) {
        if (key == ConsoleKey::Cross) return {ConsolesFocus{next.selected, false}, true};
        if (key == ConsoleKey::Square) return {next, false, false, true};
        if (key == ConsoleKey::Circle) next.details_open = false;
        return {next, false};
    }
    switch (key) {
    case ConsoleKey::Left: next.selected = move_console_selection(next.selected, count, -1, 0); break;
    case ConsoleKey::Right: next.selected = move_console_selection(next.selected, count, 1, 0); break;
    case ConsoleKey::Up: next.selected = move_console_selection(next.selected, count, 0, -1); break;
    case ConsoleKey::Down: next.selected = move_console_selection(next.selected, count, 0, 1); break;
    case ConsoleKey::Cross: return {next, true};
    case ConsoleKey::Square: next.details_open = true; break;
    case ConsoleKey::Circle: break;
    }
    return {next, false};
}

ConsoleInput apply_consoles_page_key(const ConsolesFocus &focus, size_t host_count,
                                     ConsoleKey key) {
    const size_t at = std::min(focus.selected, host_count);
    const bool on_tile = at == host_count;
    if (on_tile && key == ConsoleKey::Cross) return {ConsolesFocus{at, false}, false, true};
    if (on_tile && key == ConsoleKey::Square) return {ConsolesFocus{at, false}, false, false};
    if (on_tile || !focus.details_open)
        return apply_console_key(ConsolesFocus{at, false}, host_count + 1, key);
    return apply_console_key(ConsolesFocus{at, true}, host_count, key);
}

size_t first_visible_console(size_t selected, size_t count) {
    if (count == 0) return 0;
    const size_t row = clamp_index(selected, count) / kColumns;
    const size_t first_row = row >= kVisibleRows ? row - (kVisibleRows - 1) : 0;
    return first_row * kColumns;
}

std::vector<ConsoleCard> console_cards(const std::vector<LanHost> &hosts, const LanState &state,
                                       size_t selected, int64_t now,
                                       const std::vector<ConsoleLive> &live,
                                       bool add_tile) {
    std::vector<ConsoleCard> cards;
    if (hosts.empty()) return cards;
    const size_t slots = hosts.size() + (add_tile ? 1 : 0);
    const size_t focused = clamp_index(selected, slots);
    const size_t first = first_visible_console(focused, slots);
    const size_t end = std::min(hosts.size(), first + kConsoleVisibleCards);
    for (size_t index = first; index < end; ++index) {
        const LanHost &host = hosts[index];
        const ConsoleLive state_now = index < live.size() ? live[index] : ConsoleLive{};
        const bool remote = shown_remote(host, state_now);
        ConsoleCard card{console_title(host), remote ? host.remote_host : host.host,
                         console_badge(host), format_last_used(last_used(state, host.mac), now),
                         index == focused, state_now.presence,
                         console_presence_label(ConsoleLive{state_now.presence, remote})};
        card.remote = remote;
        cards.push_back(std::move(card));
    }
    if (add_tile && hosts.size() < first + kConsoleVisibleCards) {
        ConsoleCard tile;
        tile.title = "Add a console";
        tile.selected = focused == hosts.size();
        tile.add = true;
        cards.push_back(std::move(tile));
    }
    return cards;
}

std::vector<ConsoleDetail> console_details(const LanHost &host, const LanState &state,
                                           int64_t now, const ConsoleLive &live) {
    return {
        {"Status", console_presence_label(ConsoleLive{live.presence, shown_remote(host, live)})},
        {"Address", host.host},
        {"Remote address", host.remote_host.empty() ? "Not set" : host.remote_host},
        {"MAC address", format_mac(host.mac)},
        {"Console", console_badge(host)},
        {"Last used", format_last_used(last_used(state, host.mac), now)},
    };
}

const char *presence_label(HostPresence presence) {
    switch (presence) {
    case HostPresence::Ready: return "Ready";
    case HostPresence::Standby: return "Standby";
    case HostPresence::Offline: return "Offline";
    case HostPresence::Waking: return "Waking\xE2\x80\xA6";
    case HostPresence::Unknown: break;
    }
    return "Searching\xE2\x80\xA6";
}

std::string console_title(const LanHost &host) {
    if (!host.nickname.empty()) return host.nickname;
    return std::string(console_badge(host)) + " console";
}

std::string console_count_label(size_t count) {
    if (count == 0) return "No consoles";
    return std::to_string(count) + (count == 1 ? " console" : " consoles");
}

std::string format_last_used(int64_t last_used, int64_t now) {
    if (last_used <= 0) return "Never used";
    const int64_t elapsed = std::max<int64_t>(0, now - last_used);
    if (elapsed < kMinute) return "Used just now";
    if (elapsed < kHour) return "Used " + std::to_string(elapsed / kMinute) + " min ago";
    if (elapsed < kDay) return "Used " + std::to_string(elapsed / kHour) + " h ago";
    if (elapsed < 2 * kDay) return "Used yesterday";
    if (elapsed < kYear) return "Used " + std::to_string(elapsed / kDay) + " days ago";
    return "Used over a year ago";
}

std::string hosts_notice(const LanHostsResult &hosts) {
    if (!hosts.error.empty() && hosts.error != "missing")
        return "Saved consoles could not be read (" + hosts.error + ")";
    if (hosts.rejected == 1) return "1 saved console was skipped: its entry is invalid";
    if (hosts.rejected > 1)
        return std::to_string(hosts.rejected) +
               " saved consoles were skipped: their entries are invalid";
    return {};
}

std::string consoles_empty_message(const std::string &local_ip, uint16_t port,
                                   const std::string &path) {
    const std::string address = local_ip.empty() ? "<PS5_IP>" : local_ip;
    return "No consoles yet. Press X to add one here, or open http://" + address + ":" +
           std::to_string(port) + path + " on your phone.";
}

} // namespace lanplay
