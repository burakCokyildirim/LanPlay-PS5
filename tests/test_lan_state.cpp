// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_state.hpp"
#include "storage_io.hpp"

#include <cassert>
#include <cstdlib>
#include <string>
#include <unistd.h>

using namespace lanplay;

namespace {

constexpr MacAddress kMacA{0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
constexpr MacAddress kMacB{0x00, 0x11, 0x22, 0x33, 0x44, 0x55};

void formats_mac_as_lowercase_colon_hex() {
    assert(format_mac(kMacA) == "aa:bb:cc:dd:ee:ff");
    assert(format_mac(kMacB) == "00:11:22:33:44:55");
}

void unknown_host_was_never_used() {
    const LanState state;
    assert(last_used(state, kMacA) == 0);
}

void recording_a_use_returns_a_new_state() {
    const LanState empty;
    const LanState once = with_last_used(empty, kMacA, 1000);
    assert(empty.hosts.empty());
    assert(last_used(once, kMacA) == 1000);
    assert(last_used(once, kMacB) == 0);

    const LanState twice = with_last_used(once, kMacA, 2000);
    assert(last_used(once, kMacA) == 1000);
    assert(last_used(twice, kMacA) == 2000);
    assert(twice.hosts.size() == 1);

    const LanState both = with_last_used(twice, kMacB, 1500);
    assert(both.hosts.size() == 2);
    assert(last_used(both, kMacA) == 2000 && last_used(both, kMacB) == 1500);
}

void round_trips_through_json() {
    const LanState state = with_last_used(with_last_used({}, kMacA, 1764000000), kMacB, 42);
    const std::string text = serialize_lan_state(state);
    const LanState parsed = parse_lan_state(text);
    assert(parsed.hosts.size() == 2);
    assert(last_used(parsed, kMacA) == 1764000000);
    assert(last_used(parsed, kMacB) == 42);
    // UI state only: the document never carries registration fields.
    assert(text.find("regist") == std::string::npos);
    assert(text.find("rp_key") == std::string::npos);
    assert(text.find("\"version\":1") != std::string::npos);
}

void accepts_mac_case_and_dash_separators() {
    const LanState parsed = parse_lan_state(
        R"({"version":1,"hosts":[{"mac":"AA-BB-CC-DD-EE-FF","last_used":7}]})");
    assert(last_used(parsed, kMacA) == 7);
}

void skips_bad_entries_and_keeps_the_newest_duplicate() {
    const LanState parsed = parse_lan_state(R"({"version":1,"hosts":[
        {"mac":"aa:bb:cc:dd:ee","last_used":5},
        {"mac":"aa:bb:cc:dd:ee:ff","last_used":-1},
        {"mac":"aa:bb:cc:dd:ee:ff","last_used":"12"},
        {"mac":"aa:bb:cc:dd:ee:ff","last_used":1.5},
        {"last_used":9},
        "not an object",
        {"mac":"00:11:22:33:44:55","last_used":30},
        {"mac":"00:11:22:33:44:55","last_used":40},
        {"mac":"00:11:22:33:44:55","last_used":35}
    ]})");
    assert(parsed.hosts.size() == 1);
    assert(last_used(parsed, kMacA) == 0);
    assert(last_used(parsed, kMacB) == 40);
}

void bad_documents_give_an_empty_state() {
    assert(parse_lan_state("not json").hosts.empty());
    assert(parse_lan_state("[]").hosts.empty());
    assert(parse_lan_state(R"({"version":2,"hosts":[{"mac":"aa:bb:cc:dd:ee:ff","last_used":1}]})")
               .hosts.empty());
    assert(parse_lan_state(R"({"version":1,"hosts":{}})").hosts.empty());
}

void keeps_only_the_most_recent_hosts() {
    LanState state;
    for (size_t index = 0; index < kLanStateMaxHosts + 6; ++index) {
        const MacAddress mac{0x02, 0x00, 0x00, 0x00, static_cast<uint8_t>(index >> 8),
                             static_cast<uint8_t>(index & 0xff)};
        state = with_last_used(state, mac, static_cast<int64_t>(100 + index));
    }
    assert(state.hosts.size() == kLanStateMaxHosts);
    // The six oldest uses (100..105) were dropped, the newest one is kept.
    const MacAddress oldest{0x02, 0x00, 0x00, 0x00, 0x00, 0x00};
    const MacAddress newest{0x02, 0x00, 0x00, 0x00, 0x00,
                            static_cast<uint8_t>(kLanStateMaxHosts + 5)};
    assert(last_used(state, oldest) == 0);
    assert(last_used(state, newest) == static_cast<int64_t>(100 + kLanStateMaxHosts + 5));
}

void saves_and_loads_the_file() {
    char path[] = "/tmp/lanplay-state-test-XXXXXX";
    assert(mkdtemp(path));
    const std::string file = std::string(path) + "/lan_state.json";
    assert(load_lan_state(file).hosts.empty());  // missing file

    const LanState state = with_last_used({}, kMacA, 1764000000);
    assert(save_lan_state(state, file));
    const LanState loaded = load_lan_state(file);
    assert(last_used(loaded, kMacA) == 1764000000);

    assert(cloudplay::storage_write_atomic(file, "{broken"));
    assert(load_lan_state(file).hosts.empty());
    assert(cloudplay::storage_remove(file));
    assert(rmdir(path) == 0);
}

} // namespace

int main() {
    formats_mac_as_lowercase_colon_hex();
    unknown_host_was_never_used();
    recording_a_use_returns_a_new_state();
    round_trips_through_json();
    accepts_mac_case_and_dash_separators();
    skips_bad_entries_and_keeps_the_newest_duplicate();
    bad_documents_give_an_empty_state();
    keeps_only_the_most_recent_hosts();
    saves_and_loads_the_file();
    return 0;
}
