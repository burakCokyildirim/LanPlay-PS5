// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_branding.hpp"
#include "lan_consoles.hpp"
#include "lan_state.hpp"

#include <cassert>
#include <string>
#include <string_view>
#include <vector>

using namespace lanplay;

namespace {

constexpr int64_t kNow = 1764000000;

LanHost host(const std::string &nickname, const std::string &address, bool ps5, uint8_t last) {
    LanHost value;
    value.nickname = nickname;
    value.host = address;
    value.ps5 = ps5;
    value.target = ps5 ? 1000100 : 1000;
    value.mac = {0xae, 0xf1, 0x0c, 0x36, 0x5b, last};
    // Dummy, non-secret keys: the UI text must never contain them.
    value.regist_key.fill(0xab);
    value.morning.fill(0xcd);
    return value;
}

bool contains(std::string_view text, std::string_view needle) {
    return text.find(needle) != std::string_view::npos;
}

void formats_last_used_relative_to_now() {
    assert(format_last_used(0, kNow) == "Never used");
    assert(format_last_used(kNow, kNow) == "Used just now");
    assert(format_last_used(kNow - 59, kNow) == "Used just now");
    assert(format_last_used(kNow + 300, kNow) == "Used just now");  // clock went back
    assert(format_last_used(kNow - 60, kNow) == "Used 1 min ago");
    assert(format_last_used(kNow - 59 * 60, kNow) == "Used 59 min ago");
    assert(format_last_used(kNow - 3600, kNow) == "Used 1 h ago");
    assert(format_last_used(kNow - 23 * 3600, kNow) == "Used 23 h ago");
    assert(format_last_used(kNow - 24 * 3600, kNow) == "Used yesterday");
    assert(format_last_used(kNow - 2 * 86400, kNow) == "Used 2 days ago");
    assert(format_last_used(kNow - 364 * 86400, kNow) == "Used 364 days ago");
    assert(format_last_used(kNow - 365 * 86400, kNow) == "Used over a year ago");
}

void moves_selection_inside_the_grid() {
    static_assert(kConsoleColumns == 4);
    assert(move_console_selection(0, 0, 1, 0) == 0);  // no consoles
    assert(move_console_selection(0, 3, 1, 0) == 1);
    assert(move_console_selection(2, 3, 1, 0) == 2);  // right edge of the list
    assert(move_console_selection(0, 3, -1, 0) == 0);
    assert(move_console_selection(3, 6, 1, 0) == 3);  // end of a row stays put
    assert(move_console_selection(4, 6, -1, 0) == 4);  // start of a row stays put
    assert(move_console_selection(1, 6, 0, 1) == 5);
    assert(move_console_selection(2, 6, 0, 1) == 5);  // short last row: closest card
    assert(move_console_selection(5, 6, 0, -1) == 1);
    assert(move_console_selection(1, 6, 0, -1) == 1);
    assert(move_console_selection(9, 3, 0, 0) == 2);  // stale index is clamped
}

void scrolls_one_row_at_a_time() {
    assert(first_visible_console(0, 3) == 0);
    assert(first_visible_console(7, 12) == 0);
    assert(first_visible_console(8, 12) == 4);
    assert(first_visible_console(11, 12) == 4);
    assert(first_visible_console(20, 3) == 0);
}

void builds_one_card_per_host() {
    const std::vector<LanHost> hosts{host("PS5-STOCK", "192.168.1.223", true, 0xca),
                                     host("", "192.168.1.60", false, 0x01)};
    const LanState state = with_last_used({}, hosts[0].mac, kNow - 7200);
    const std::vector<ConsoleCard> cards = console_cards(hosts, state, 1, kNow);
    assert(cards.size() == 2);
    assert(cards[0].title == "PS5-STOCK");
    assert(cards[0].address == "192.168.1.223");
    assert(cards[0].badge == "PS5");
    assert(cards[0].last_used == "Used 2 h ago");
    assert(!cards[0].selected);
    assert(cards[1].title == "PS4 console");  // no nickname
    assert(cards[1].badge == "PS4");
    assert(cards[1].last_used == "Never used");
    assert(cards[1].selected);
}

void shows_the_scrolled_window_only() {
    std::vector<LanHost> hosts;
    for (uint8_t index = 0; index < 10; ++index)
        hosts.push_back(host("PS5-" + std::to_string(index), "10.0.0." + std::to_string(index),
                             true, index));
    const std::vector<ConsoleCard> cards = console_cards(hosts, {}, 9, kNow);
    assert(cards.size() == 6);  // hosts 4..9
    assert(cards.front().title == "PS5-4");
    assert(cards.back().title == "PS5-9" && cards.back().selected);
}

void details_show_address_and_mac_but_never_keys() {
    const LanHost console = host("PS5-STOCK", "192.168.1.223", true, 0xca);
    const LanState state = with_last_used({}, console.mac, kNow - 30);
    const std::vector<ConsoleDetail> rows = console_details(console, state, kNow);
    std::string text;
    for (const ConsoleDetail &row : rows) text += row.label + "=" + row.value + "\n";
    assert(contains(text, "Address=192.168.1.223"));
    assert(contains(text, "MAC address=ae:f1:0c:36:5b:ca"));
    assert(contains(text, "Console=PS5"));
    assert(contains(text, "Last used=Used just now"));
    assert(!contains(text, "abab") && !contains(text, "cdcd"));
    assert(!contains(text, "ABAB") && !contains(text, "CDCD"));
}

void empty_state_points_to_the_setup_page() {
    assert(consoles_empty_message("192.168.1.215", 9055) ==
           "No consoles yet. Press X to add one here, or open http://192.168.1.215:9055 on "
           "your phone.");
    assert(consoles_empty_message("", 9055) ==
           "No consoles yet. Press X to add one here, or open http://<PS5_IP>:9055 on your "
           "phone.");
}

void counts_consoles() {
    assert(console_count_label(0) == "No consoles");
    assert(console_count_label(1) == "1 console");
    assert(console_count_label(3) == "3 consoles");
}

void page_keys_move_open_and_stream() {
    const ConsolesFocus start{0, false};
    const ConsoleInput right = apply_console_key(start, 3, ConsoleKey::Right);
    assert(right.focus.selected == 1 && !right.focus.details_open && !right.stream);
    const ConsoleInput cross = apply_console_key(right.focus, 3, ConsoleKey::Cross);
    assert(cross.stream && cross.focus.selected == 1);

    const ConsoleInput open = apply_console_key(right.focus, 3, ConsoleKey::Square);
    assert(open.focus.details_open && !open.stream && !open.edit_remote);
    // Arrows do nothing while the sheet is open; Circle closes it and Square
    // edits the remote address with the sheet left open.
    const ConsoleInput still = apply_console_key(open.focus, 3, ConsoleKey::Left);
    assert(still.focus.details_open && still.focus.selected == 1 && !still.edit_remote);
    assert(!apply_console_key(open.focus, 3, ConsoleKey::Circle).focus.details_open);
    const ConsoleInput remote = apply_console_key(open.focus, 3, ConsoleKey::Square);
    assert(remote.edit_remote && remote.focus.details_open && remote.focus.selected == 1);
    assert(!remote.stream && !remote.add);
    // Cross on the sheet streams and closes it.
    const ConsoleInput sheet_cross = apply_console_key(open.focus, 3, ConsoleKey::Cross);
    assert(sheet_cross.stream && !sheet_cross.focus.details_open);
}

void page_keys_without_consoles_do_nothing() {
    const ConsoleInput cross = apply_console_key({}, 0, ConsoleKey::Cross);
    assert(!cross.stream && !cross.focus.details_open);
    assert(!apply_console_key({}, 0, ConsoleKey::Square).focus.details_open);
    // A sheet left open for a console that went away closes.
    assert(!apply_console_key({4, true}, 0, ConsoleKey::Left).focus.details_open);
    // A stale index is clamped before use.
    assert(apply_console_key({9, false}, 2, ConsoleKey::Cross).focus.selected == 1);
}

void reports_unusable_host_files_without_secrets() {
    LanHostsResult missing;
    missing.error = "missing";
    assert(hosts_notice(missing).empty());
    LanHostsResult broken;
    broken.error = "invalid_json";
    assert(hosts_notice(broken) == "Saved consoles could not be read (invalid_json)");
    LanHostsResult skipped;
    skipped.rejected = 1;
    assert(hosts_notice(skipped) == "1 saved console was skipped: its entry is invalid");
    skipped.rejected = 2;
    assert(hosts_notice(skipped) == "2 saved consoles were skipped: their entries are invalid");
    assert(hosts_notice(LanHostsResult{}).empty());
}

void about_credits_every_upstream() {
    const char *required[] = {"Cloud Play", "chiaki-ng", "chiaki-ngc", "ps5-homebrew-ui",
                              "ProsperoLight", "ps5-opengl"};
    for (const char *name : required) {
        bool found = false;
        for (const Credit &credit : kCredits) found = found || std::string_view(credit.name) == name;
        assert(found);
    }
    assert(contains(kDisclaimer, "not affiliated"));
    assert(contains(kFooter, "unofficial"));
}

} // namespace

void cards_and_details_show_discovery_state() {
    const std::vector<LanHost> hosts{host("PS5-STOCK", "192.168.1.223", true, 0xca),
                                     host("Den", "192.168.1.60", true, 0x01),
                                     host("Attic", "192.168.1.61", true, 0x02)};
    const std::vector<ConsoleLive> live{HostPresence::Standby, HostPresence::Waking};
    const std::vector<ConsoleCard> cards = console_cards(hosts, {}, 0, kNow, live);
    assert(cards[0].presence == HostPresence::Standby && cards[0].presence_label == "Standby");
    assert(cards[1].presence_label == "Waking\xE2\x80\xA6");
    assert(cards[2].presence == HostPresence::Unknown);  // no status yet
    assert(cards[2].presence_label == "Searching\xE2\x80\xA6");
    assert(!cards[0].remote && !cards[2].remote);
    assert(std::string(presence_label(HostPresence::Ready)) == "Ready");
    assert(std::string(presence_label(HostPresence::Offline)) == "Offline");
    const std::vector<ConsoleDetail> rows =
        console_details(hosts[0], {}, kNow, HostPresence::Ready);
    assert(rows.front().label == "Status" && rows.front().value == "Ready");
}

LanHost away_host() {
    LanHost value = host("PS5-STOCK", "192.168.1.223", true, 0xca);
    value.remote_host = "home.example.net";
    return value;
}

void cards_mark_the_remote_route() {
    const std::vector<LanHost> hosts{away_host(), host("Den", "192.168.1.60", true, 0x01)};
    const std::vector<ConsoleLive> live{{HostPresence::Ready, true}, {HostPresence::Offline}};
    const std::vector<ConsoleCard> cards = console_cards(hosts, {}, 0, kNow, live);
    // Found at the remote address: marked, and the address it answered at.
    assert(cards[0].remote && cards[0].presence == HostPresence::Ready);
    assert(cards[0].presence_label == "Ready \xC2\xB7 remote");
    assert(cards[0].address == "home.example.net");
    assert(!cards[1].remote && cards[1].presence_label == "Offline");
    assert(cards[1].address == "192.168.1.60");
    // On the LAN the card shows the LAN address even with a remote one set.
    const auto home = console_cards(hosts, {}, 0, kNow, {ConsoleLive{HostPresence::Standby}});
    assert(!home[0].remote && home[0].address == "192.168.1.223");
    assert(home[0].presence_label == "Standby");
    assert(console_presence_label({HostPresence::Standby, true}) == "Standby \xC2\xB7 remote");
    assert(console_presence_label({HostPresence::Waking, true}) == "Waking\xE2\x80\xA6 \xC2\xB7 remote");
    // Only Ready, Standby and Waking can come from the remote address.
    assert(console_presence_label({HostPresence::Offline, true}) == "Offline");
}

void details_list_the_remote_address() {
    const LanHost console = away_host();
    std::string text;
    for (const ConsoleDetail &row : console_details(console, {}, kNow, {HostPresence::Standby, true}))
        text += row.label + "=" + row.value + "\n";
    assert(contains(text, "Status=Standby \xC2\xB7 remote\n"));
    assert(contains(text, "Address=192.168.1.223\n"));
    assert(contains(text, "Remote address=home.example.net\n"));
    assert(!contains(text, "abab") && !contains(text, "cdcd"));
    const auto rows = console_details(host("Den", "192.168.1.60", true, 1), {}, kNow);
    assert(rows.size() == 6 && rows[2].label == "Remote address" && rows[2].value == "Not set");
    assert(rows[1].label == "Address" && rows[3].label == "MAC address");
}

void cross_picks_the_route() {
    const LanHost away = away_host();
    const LanHost lan_only = host("Den", "192.168.1.60", true, 0x01);
    // Found on the LAN: stream there, a sleeping console is woken there first.
    ConsoleAction action = choose_console_action(away, {HostPresence::Ready});
    assert(action.route == ConsoleRoute::Lan && !action.wake_first);
    action = choose_console_action(away, {HostPresence::Standby});
    assert(action.route == ConsoleRoute::Lan && action.wake_first);
    action = choose_console_action(away, {HostPresence::Waking});
    assert(action.route == ConsoleRoute::Lan && action.wake_first);
    // Found at the remote address: the same, through it.
    action = choose_console_action(away, {HostPresence::Ready, true});
    assert(action.route == ConsoleRoute::Remote && !action.wake_first);
    action = choose_console_action(away, {HostPresence::Standby, true});
    assert(action.route == ConsoleRoute::Remote && action.wake_first);
    action = choose_console_action(away, {HostPresence::Waking, true});
    assert(action.route == ConsoleRoute::Remote && action.wake_first);
    // Offline on the LAN: the remote address when there is one, else the LAN
    // address (discovery may miss a console that still streams, A3).
    action = choose_console_action(away, {HostPresence::Offline});
    assert(action.route == ConsoleRoute::Remote && !action.wake_first);
    action = choose_console_action(lan_only, {HostPresence::Offline});
    assert(action.route == ConsoleRoute::Lan && !action.wake_first);
    // Not heard from yet (the first seconds after launch): the LAN, as at home
    // the public address only works with NAT loopback.
    action = choose_console_action(away, {HostPresence::Unknown});
    assert(action.route == ConsoleRoute::Lan && !action.wake_first);
    action = choose_console_action(lan_only, {HostPresence::Unknown});
    assert(action.route == ConsoleRoute::Lan && !action.wake_first);
    // A stale remote flag without an address never picks the remote route.
    action = choose_console_action(lan_only, {HostPresence::Ready, true});
    assert(action.route == ConsoleRoute::Lan);
    assert(std::string(console_route_name(ConsoleRoute::Remote)) == "remote");
    assert(std::string(console_route_name(ConsoleRoute::Lan)) == "lan");
}

// Offline on the LAN: a remote address first, then PSN when the user signed in
// ("Play over PSN", PS5 only), else the LAN address anyway.
void cross_picks_psn_last() {
    const LanHost away = away_host();
    const LanHost lan_only = host("Den", "192.0.2.60", true, 0x01);
    ConsoleAction action = choose_console_action(away, {HostPresence::Offline}, true);
    assert(action.route == ConsoleRoute::Remote && !action.wake_first);
    action = choose_console_action(lan_only, {HostPresence::Offline}, true);
    assert(action.route == ConsoleRoute::Psn && !action.wake_first);
    assert(choose_console_action(lan_only, {HostPresence::Offline}, false).route ==
           ConsoleRoute::Lan);
    assert(choose_console_action(lan_only, {HostPresence::Offline}).route == ConsoleRoute::Lan);
    // Only for a console that is Offline here: anything discovery sees, or has
    // not heard from yet, stays on its usual route.
    for (const HostPresence presence : {HostPresence::Unknown, HostPresence::Ready,
                                        HostPresence::Standby, HostPresence::Waking})
        assert(choose_console_action(lan_only, {presence}, true).route == ConsoleRoute::Lan);
    // PS5 hosts only, and PSN finds consoles by name.
    assert(choose_console_action(host("Den", "192.0.2.61", false, 0x02),
                                 {HostPresence::Offline}, true).route == ConsoleRoute::Lan);
    assert(choose_console_action(host("", "192.0.2.62", true, 0x03), {HostPresence::Offline},
                                 true).route == ConsoleRoute::Lan);
    assert(std::string(console_route_name(ConsoleRoute::Psn)) == "psn");
}

void add_tile_follows_the_last_console() {
    const std::vector<LanHost> one{host("PS5-STOCK", "192.168.1.223", true, 0xca)};
    assert(console_cards(one, {}, 0, kNow).size() == 1);
    std::vector<ConsoleCard> cards = console_cards(one, {}, 1, kNow, {}, true);
    assert(cards.size() == 2 && !cards[0].add && !cards[0].selected);
    assert(cards[1].add && cards[1].selected && cards[1].title == "Add a console");
    assert(console_cards({}, {}, 0, kNow, {}, true).empty());  // the empty page has its own note
    // Eight consoles fill the window; the tile scrolls in with its own row.
    std::vector<LanHost> eight;
    for (uint8_t index = 0; index < 8; ++index)
        eight.push_back(host("PS5-" + std::to_string(index), "10.0.0.1", true, index));
    cards = console_cards(eight, {}, 7, kNow, {}, true);
    assert(cards.size() == 8 && !cards.back().add);
    cards = console_cards(eight, {}, 8, kNow, {}, true);
    assert(cards.size() == 5 && cards.front().title == "PS5-4" && cards.back().add &&
           cards.back().selected);
}

void page_keys_reach_the_add_tile() {
    const ConsoleInput tile = apply_consoles_page_key({1, false}, 2, ConsoleKey::Right);
    assert(tile.focus.selected == 2 && !tile.add && !tile.stream);
    const ConsoleInput add = apply_consoles_page_key(tile.focus, 2, ConsoleKey::Cross);
    assert(add.add && !add.stream && add.focus.selected == 2);
    assert(!apply_consoles_page_key(tile.focus, 2, ConsoleKey::Square).focus.details_open);
    assert(apply_consoles_page_key(tile.focus, 2, ConsoleKey::Left).focus.selected == 1);
    // Consoles keep their keys; the details sheet never opens for the tile.
    assert(apply_consoles_page_key({1, false}, 2, ConsoleKey::Cross).stream);
    const ConsoleInput details = apply_consoles_page_key({1, false}, 2, ConsoleKey::Square);
    assert(details.focus.details_open);
    assert(apply_consoles_page_key(details.focus, 2, ConsoleKey::Cross).stream);
    assert(!apply_consoles_page_key({2, true}, 2, ConsoleKey::Left).focus.details_open);
    // Empty page: Cross adds, nothing else happens.
    assert(apply_consoles_page_key({}, 0, ConsoleKey::Cross).add);
    const ConsoleInput moved = apply_consoles_page_key({}, 0, ConsoleKey::Right);
    assert(moved.focus.selected == 0 && !moved.add && !moved.stream);
    assert(!apply_consoles_page_key({}, 0, ConsoleKey::Square).focus.details_open);
}

int main() {
    add_tile_follows_the_last_console();
    page_keys_reach_the_add_tile();
    formats_last_used_relative_to_now();
    moves_selection_inside_the_grid();
    scrolls_one_row_at_a_time();
    builds_one_card_per_host();
    shows_the_scrolled_window_only();
    details_show_address_and_mac_but_never_keys();
    cards_and_details_show_discovery_state();
    cards_mark_the_remote_route();
    details_list_the_remote_address();
    cross_picks_the_route();
    cross_picks_psn_last();
    empty_state_points_to_the_setup_page();
    counts_consoles();
    page_keys_move_open_and_stream();
    page_keys_without_consoles_do_nothing();
    reports_unusable_host_files_without_secrets();
    about_credits_every_upstream();
    return 0;
}
