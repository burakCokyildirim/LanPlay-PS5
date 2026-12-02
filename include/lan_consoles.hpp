// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "lan_discovery_model.hpp"
#include "lan_hosts.hpp"
#include "lan_state.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace lanplay {

// The Consoles page: one card per registered host in a grid that scrolls by
// row. Pure functions, so the page logic is host-testable; the Paper view only
// draws what these return.
inline constexpr int kConsoleColumns = 4;
inline constexpr int kConsoleVisibleRows = 2;
inline constexpr size_t kConsoleVisibleCards =
    static_cast<size_t>(kConsoleColumns) * static_cast<size_t>(kConsoleVisibleRows);

// What discovery knows about one console right now (HostStatus of the
// snapshot): its badge, and whether it was found at its remote address.
struct ConsoleLive {
    HostPresence presence = HostPresence::Unknown;
    // Ready, Standby or Waking came from the remote address (LanHost::remote_host)
    // because the console did not answer on this network.
    bool remote = false;

    ConsoleLive() = default;
    ConsoleLive(HostPresence state, bool at_remote = false)  // NOLINT: implicit on purpose
        : presence(state), remote(at_remote) {}
};

// Where Cross streams a console: its LAN address, its remote address, or
// over PSN ("Play over PSN", experimental: asks first, see lan_internet_play.hpp).
enum class ConsoleRoute : uint8_t { Lan, Remote, Psn };
const char *console_route_name(ConsoleRoute route);  // "lan" / "remote" / "psn"

struct ConsoleAction {
    ConsoleRoute route = ConsoleRoute::Lan;
    bool wake_first = false;  // Rest Mode (or waking): wake through `route`, stream once Ready
};

// Cross on a console: the LAN when discovery found it there or has not heard
// from it yet; its remote address when it was found there, or when it is
// Offline on the LAN and has one (wake-and-play through it if it is in Rest
// Mode); otherwise, for a named PS5 when `psn_ready` (opted in and signed in),
// PSN; otherwise the LAN address anyway, as discovery may miss a console that
// still streams.
ConsoleAction choose_console_action(const LanHost &host, const ConsoleLive &live,
                                    bool psn_ready = false);

struct ConsoleCard {
    std::string title;      // nickname, or "PS5 console" when the host has none
    std::string address;    // LAN address, or the remote one when found there
    std::string badge;      // "PS5" / "PS4"
    std::string last_used;  // "Used 2 h ago", "Never used"
    bool selected = false;
    // Live state from discovery (phase 03): "Ready", "Standby", "Waking…",
    // with " · remote" when found at the remote address.
    HostPresence presence = HostPresence::Unknown;
    std::string presence_label;
    bool remote = false;
    bool add = false;  // the "Add a console" tile after the last console
};

struct ConsoleDetail {
    std::string label;
    std::string value;
};

// Focus on the Consoles page; the details sheet is a modal over the grid.
struct ConsolesFocus {
    size_t selected = 0;
    bool details_open = false;
};

enum class ConsoleKey { Left, Right, Up, Down, Cross, Square, Circle };

struct ConsoleInput {
    ConsolesFocus focus;
    bool stream = false;       // start the focused console
    bool add = false;          // open the "Add a console" sheet
    bool edit_remote = false;  // edit the focused console's remote address
};

// One button press on the Consoles page: arrows move, Square opens the
// details sheet and, in it, edits the remote address; Circle closes it, Cross
// streams (from the grid or the sheet).
[[nodiscard]] ConsoleInput apply_console_key(const ConsolesFocus &focus, size_t count,
                                             ConsoleKey key);

// The same for the whole page, where one "Add a console" tile follows the
// consoles (and is all there is on an empty page): Cross on it sets `add`.
[[nodiscard]] ConsoleInput apply_consoles_page_key(const ConsolesFocus &focus, size_t host_count,
                                                   ConsoleKey key);

// Grid navigation. dx/dy are -1, 0 or 1; moves never wrap and a move down
// onto a short last row lands on its last card.
size_t move_console_selection(size_t index, size_t count, int dx, int dy);

// Index of the first card shown when `selected` is focused.
size_t first_visible_console(size_t selected, size_t count);

// Cards for the visible window only.
// `live` is indexed like `hosts`; missing entries count as Unknown.
// With `add_tile` the "Add a console" tile follows the last console.
std::vector<ConsoleCard> console_cards(const std::vector<LanHost> &hosts, const LanState &state,
                                       size_t selected, int64_t now,
                                       const std::vector<ConsoleLive> &live = {},
                                       bool add_tile = false);

// Details sheet rows: status, address, remote address ("Not set"), MAC,
// console type, last use. Keys are never part of these rows.
std::vector<ConsoleDetail> console_details(const LanHost &host, const LanState &state,
                                           int64_t now, const ConsoleLive &live = {});

// Badge text: "Searching…", "Ready", "Standby", "Offline", "Waking…".
const char *presence_label(HostPresence presence);
// The same with " · remote" for a console found at its remote address.
std::string console_presence_label(const ConsoleLive &live);

std::string console_title(const LanHost &host);
std::string console_count_label(size_t count);
std::string format_last_used(int64_t last_used, int64_t now);
// `local_ip` empty -> a placeholder address.
// `path` is appended to the URL ("/lan" when the Cloud Play setup owns "/").
std::string consoles_empty_message(const std::string &local_ip, uint16_t port,
                                   const std::string &path = "");
// Status line for a lan_hosts.json that could not be used in full, or empty.
// The parser's error codes never contain key material.
std::string hosts_notice(const LanHostsResult &hosts);

} // namespace lanplay
