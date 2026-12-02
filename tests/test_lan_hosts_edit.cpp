// SPDX-License-Identifier: GPL-3.0-or-later
// lan_hosts.json writer, IP update (discovery healing / manual edit), the
// remote address (validation, schema, edit) and the IPv4 / MAC helpers.
// Synthetic, non-secret keys and documentation addresses only.
#include "lan_hosts.hpp"
#include "storage_io.hpp"

#include <nlohmann/json.hpp>

#include <cassert>
#include <iterator>
#include <string>
#include <unistd.h>

using namespace lanplay;

namespace {

const std::string kRegistA = "31613262336334640000000000000000";  // ASCII "1a2b3c4d" + NULs
const std::string kRpA = "ffeeddccbbaa99887766554433221100";
const std::string kRegistB = "00112233445566778899AABBCCDDEEFF";  // uppercase on purpose
const std::string kRpB = "0102030405060708090a0b0c0d0e0f10";

std::string temp_path(const char *name) {
    return "/tmp/lanplay_test_" + std::to_string(getpid()) + "_" + name + ".json";
}

std::string two_host_document() {
    return R"({
  "version": 1,
  "hosts": [
    {"nickname": "PS5-123", "mac": "AA:BB:CC:DD:EE:FF", "target": 1000100, "ps5": true,
     "host": "192.168.1.50", "regist_key_hex": ")" + kRegistA + R"(", "rp_key_hex": ")" + kRpA +
           R"(", "rp_key_type": 0, "comment": "kept"},
    {"nickname": "PS4", "mac": "11-22-33-44-55-66", "target": 900, "ps5": false,
     "host": "192.168.1.60", "regist_key_hex": ")" + kRegistB + R"(", "rp_key_hex": ")" + kRpB +
           R"(", "rp_key_type": 2}
  ]
})";
}

LanHost sample_host() {
    LanHost host;
    host.nickname = "PS5-123";
    host.mac = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    host.target = 1000100;
    host.ps5 = true;
    host.host = "192.168.1.50";
    for (size_t i = 0; i < kLanKeySize; ++i) {
        host.regist_key[i] = static_cast<uint8_t>(i * 7);
        host.morning[i] = static_cast<uint8_t>(255 - i);
    }
    host.rp_key_type = 1;
    return host;
}

void assert_same_host(const LanHost &a, const LanHost &b) {
    assert(a.nickname == b.nickname);
    assert(a.mac == b.mac);
    assert(a.target == b.target);
    assert(a.ps5 == b.ps5);
    assert(a.host == b.host);
    assert(a.remote_host == b.remote_host);
    assert(a.regist_key == b.regist_key);
    assert(a.morning == b.morning);
    assert(a.rp_key_type == b.rp_key_type);
}

void serialize_round_trip() {
    LanHost second = sample_host();
    second.nickname = "Living room";
    second.mac = {1, 2, 3, 4, 5, 6};
    second.ps5 = false;
    second.target = 900;
    second.host = "10.0.0.9";
    second.regist_key.fill(0);
    second.morning.fill(0xff);
    const std::vector<LanHost> hosts{sample_host(), second};

    const std::string text = serialize_lan_hosts(hosts);
    const auto parsed = parse_lan_hosts(text);
    assert(parsed.error.empty() && parsed.rejected == 0 && parsed.hosts.size() == 2);
    assert_same_host(parsed.hosts[0], hosts[0]);
    assert_same_host(parsed.hosts[1], hosts[1]);

    // Schema field names and order (docs/ARCHITECTURE.md).
    const auto document = nlohmann::ordered_json::parse(text);
    assert(document["version"] == 1);
    const auto &entry = document["hosts"][0];
    const char *order[] = {"nickname", "mac", "target", "ps5", "host",
                           "regist_key_hex", "rp_key_hex", "rp_key_type"};
    size_t index = 0;
    for (auto it = entry.begin(); it != entry.end(); ++it, ++index)
        assert(index < 8 && it.key() == order[index]);
    assert(index == 8);
    assert(entry["mac"] == "aa:bb:cc:dd:ee:ff");
    assert(entry["regist_key_hex"] == "00070e151c232a31383f464d545b6269");

    assert(parse_lan_hosts(serialize_lan_hosts({})).hosts.empty());
    assert(parse_lan_hosts(serialize_lan_hosts({})).error.empty());
}

void save_and_load() {
    const std::string path = temp_path("save");
    const std::vector<LanHost> hosts{sample_host()};
    assert(save_lan_hosts(hosts, path));
    const auto loaded = load_lan_hosts(path);
    assert(loaded.error.empty() && loaded.hosts.size() == 1);
    assert_same_host(loaded.hosts[0], hosts[0]);
    assert(!cloudplay::storage_exists(path + ".tmp"));
    assert(!save_lan_hosts(hosts, "/nonexistent_dir/lan_hosts.json"));
    cloudplay::storage_remove(path);
}

void update_document_keeps_everything_else() {
    std::string text = two_host_document();
    const auto before = nlohmann::ordered_json::parse(text);
    const LanMac mac{0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};

    assert(update_host_ip_in_document(text, mac, "192.168.1.77") == HostIpUpdate::Updated);
    const auto after = nlohmann::ordered_json::parse(text);
    assert(after["hosts"][0]["host"] == "192.168.1.77");
    // Key strings keep their exact text (case included), other members too.
    assert(after["hosts"][0]["regist_key_hex"] == kRegistA);
    assert(after["hosts"][0]["rp_key_hex"] == kRpA);
    assert(after["hosts"][1]["regist_key_hex"] == kRegistB);
    assert(after["hosts"][1]["rp_key_hex"] == kRpB);
    assert(after["hosts"][0]["mac"] == "AA:BB:CC:DD:EE:FF");
    assert(after["hosts"][0]["comment"] == "kept");
    assert(after["hosts"][1] == before["hosts"][1]);
    auto expected = before;
    expected["hosts"][0]["host"] = "192.168.1.77";
    assert(after == expected);
    assert(after["hosts"][0].begin().key() == "nickname");  // order kept

    // Parsed bytes are identical to the original document's.
    const auto original_hosts = parse_lan_hosts(two_host_document()).hosts;
    const auto updated_hosts = parse_lan_hosts(text).hosts;
    assert(original_hosts.size() == 2 && updated_hosts.size() == 2);
    assert(updated_hosts[0].regist_key == original_hosts[0].regist_key);
    assert(updated_hosts[0].morning == original_hosts[0].morning);
    assert(updated_hosts[1].regist_key == original_hosts[1].regist_key);
    assert(updated_hosts[0].rp_key_type == 0 && updated_hosts[1].rp_key_type == 2);

    const std::string updated = text;
    assert(update_host_ip_in_document(text, mac, "192.168.1.77") == HostIpUpdate::Unchanged);
    assert(text == updated);
    // MAC in another notation matches; canonical address is stored.
    const LanMac ps4{0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    assert(update_host_ip_in_document(text, ps4, " 10.0.0.2") == HostIpUpdate::InvalidAddress);
    assert(update_host_ip_in_document(text, ps4, "10.0.0.2") == HostIpUpdate::Updated);
    assert(nlohmann::json::parse(text)["hosts"][1]["host"] == "10.0.0.2");
}

void update_document_rejections() {
    std::string text = two_host_document();
    const std::string original = text;
    const LanMac unknown{9, 9, 9, 9, 9, 9};
    const LanMac mac{0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    assert(update_host_ip_in_document(text, unknown, "192.168.1.5") == HostIpUpdate::NotFound);
    assert(update_host_ip_in_document(text, mac, "192.168.1") == HostIpUpdate::InvalidAddress);
    assert(update_host_ip_in_document(text, mac, "255.255.255.255") == HostIpUpdate::InvalidAddress);
    assert(update_host_ip_in_document(text, mac, "127.0.0.1") == HostIpUpdate::InvalidAddress);
    assert(update_host_ip_in_document(text, mac, "ps5.local") == HostIpUpdate::InvalidAddress);
    assert(text == original);

    std::string bad = "not json";
    assert(update_host_ip_in_document(bad, mac, "192.168.1.5") == HostIpUpdate::InvalidDocument);
    bad = R"({"version":2,"hosts":[]})";
    assert(update_host_ip_in_document(bad, mac, "192.168.1.5") == HostIpUpdate::InvalidDocument);
    bad = R"({"version":1,"hosts":{}})";
    assert(update_host_ip_in_document(bad, mac, "192.168.1.5") == HostIpUpdate::InvalidDocument);
    bad = R"({"version":1,"hosts":[1,"x",{"mac":5}]})";
    assert(update_host_ip_in_document(bad, mac, "192.168.1.5") == HostIpUpdate::NotFound);
}

void update_file() {
    const std::string path = temp_path("update");
    assert(cloudplay::storage_write_atomic(path, two_host_document()));
    const LanMac mac{0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    assert(update_host_ip(mac, "192.168.1.88", path) == HostIpUpdate::Updated);
    const auto loaded = load_lan_hosts(path);
    assert(loaded.hosts.size() == 2 && loaded.hosts[0].host == "192.168.1.88");
    assert(loaded.hosts[1].host == "192.168.1.60");
    const auto original = parse_lan_hosts(two_host_document()).hosts;
    assert(loaded.hosts[0].regist_key == original[0].regist_key);
    assert(loaded.hosts[0].morning == original[0].morning);
    assert(update_host_ip(mac, "192.168.1.88", path) == HostIpUpdate::Unchanged);
    assert(update_host_ip(mac, "192.168.1.88", path + ".missing") == HostIpUpdate::ReadFailed);
    assert(std::string(host_ip_update_name(HostIpUpdate::Updated)) == "updated");
    cloudplay::storage_remove(path);
}

void mac_helpers() {
    const LanMac expected{0xae, 0xf1, 0x0c, 0x36, 0x5b, 0xca};
    assert(parse_mac("AEF10C365BCA") == expected);
    assert(parse_mac("ae:f1:0c:36:5b:ca") == expected);
    assert(parse_mac("AE-F1-0C-36-5B-CA") == expected);
    assert(!parse_mac("AEF10C365B"));
    assert(!parse_mac("AEF10C365BCA00"));
    assert(!parse_mac("AEF10C365BCG"));
    assert(!parse_mac(""));
    assert(format_mac(expected) == "ae:f1:0c:36:5b:ca");
}

void ipv4_helpers() {
    assert(parse_ipv4("192.168.1.50") == 0xc0a80132u);
    assert(parse_ipv4("0.0.0.0") == 0u);
    assert(parse_ipv4("255.255.255.255") == 0xffffffffu);
    const char *invalid[] = {"", "1.2.3", "1.2.3.4.5", "256.1.1.1", "1.2.3.-4", "01.2.3.4",
                             "1.2.3.04", "1.2.3.4 ", " 1.2.3.4", "1..2.3", "1.2.3.4.",
                             "a.b.c.d", "1.2.3.1000", "1.2.3.0004", "192.168.1.5/24"};
    for (const char *text : invalid) assert(!parse_ipv4(text));
    assert(format_ipv4(0xc0a80132u) == "192.168.1.50");
    assert(format_ipv4(0) == "0.0.0.0");

    assert(is_host_ipv4(*parse_ipv4("192.168.1.50")));
    assert(is_host_ipv4(*parse_ipv4("10.0.0.1")));
    assert(is_host_ipv4(*parse_ipv4("169.254.3.4")));
    assert(!is_host_ipv4(*parse_ipv4("0.1.2.3")));
    assert(!is_host_ipv4(*parse_ipv4("127.0.0.1")));
    assert(!is_host_ipv4(*parse_ipv4("224.0.0.1")));
    assert(!is_host_ipv4(*parse_ipv4("255.255.255.255")));

    assert(normalize_host_ipv4("  192.168.1.50\n") == "192.168.1.50");
    assert(!normalize_host_ipv4("192.168.1.050"));
    assert(!normalize_host_ipv4("239.1.1.1"));
    assert(!normalize_host_ipv4("   "));

    assert(is_private_ipv4(*parse_ipv4("10.0.0.1")));
    assert(is_private_ipv4(*parse_ipv4("172.16.0.1")) && is_private_ipv4(*parse_ipv4("172.31.255.254")));
    assert(!is_private_ipv4(*parse_ipv4("172.15.255.255")) && !is_private_ipv4(*parse_ipv4("172.32.0.1")));
    assert(is_private_ipv4(*parse_ipv4("192.168.1.50")));
    assert(is_private_ipv4(*parse_ipv4("169.254.3.4")));
    assert(!is_private_ipv4(*parse_ipv4("198.51.100.7")));
    assert(!is_private_ipv4(*parse_ipv4("100.64.0.1")));  // carrier-grade NAT is not a home LAN
    assert(!is_private_ipv4(*parse_ipv4("127.0.0.1")));
}

// ------------------------------------------------------------ remote address

std::string labels(size_t count, size_t length) {
    std::string text;
    for (size_t i = 0; i < count; ++i) {
        if (i) text += '.';
        text += std::string(length, static_cast<char>('a' + i));
    }
    return text;
}

void remote_address_validation() {
    // IPv4 host addresses in canonical form (documentation ranges stand in
    // for a home's public address); a VPN address is fine too.
    assert(normalize_remote_address("198.51.100.7") == "198.51.100.7");
    assert(normalize_remote_address("  203.0.113.20\n") == "203.0.113.20");
    assert(normalize_remote_address("10.8.0.5") == "10.8.0.5");
    // DNS names such as a DDNS hostname: lowercase, no trailing dot.
    assert(normalize_remote_address("home.example.net") == "home.example.net");
    assert(normalize_remote_address("\tHome.Example.NET. ") == "home.example.net");
    assert(normalize_remote_address("my-ps5.example.net") == "my-ps5.example.net");
    assert(normalize_remote_address("1a.example.net") == "1a.example.net");
    assert(normalize_remote_address("xn--bcher-kva.example") == "xn--bcher-kva.example");
    assert(normalize_remote_address("vpn-ps5") == "vpn-ps5");  // one label: a VPN or LAN name
    assert(normalize_remote_address("0xbox.example.net") == "0xbox.example.net");
    assert(normalize_remote_address("0x1.example.net") == "0x1.example.net");

    // 253 characters at most, 63 per label (RFC 1035).
    const std::string longest = labels(3, 63) + "." + std::string(61, 'd');
    assert(longest.size() == 253 && kRemoteAddressMaxLength == 253);
    assert(normalize_remote_address(longest) == longest);
    assert(normalize_remote_address(longest + ".") == longest);
    assert(!normalize_remote_address(longest + "d"));
    assert(normalize_remote_address(std::string(63, 'a') + ".example.net"));
    assert(!normalize_remote_address(std::string(64, 'a') + ".example.net"));

    const char *invalid[] = {"", "   ", "198.51.100", "198.51.100.7.1", "198.51.100.256",
                             "198.051.100.7", "0.1.2.3", "127.0.0.1", "224.0.0.1",
                             "255.255.255.255", "-home.example.net", "home-.example.net",
                             "home..example.net", ".example.net", "home.example.net..",
                             "home_ps5.example.net", "home example.net", "2001:db8::7",
                             "[2001:db8::7]", "home.example.net:9295", "http://home.example.net",
                             "localhost", "LOCALHOST.", "home.example.123", "caf\xC3\xA9.example.net",
                             "home.example.net/ps5", "0xc0a80132", "0XC0.0xA8.1.0x32",
                             "0x7f.0x1", "0300.0250.1.0x32"};
    for (const char *text : invalid) assert(!normalize_remote_address(text));
    assert(!normalize_remote_address(std::string("home\0.example.net", 17)));

    // The edit: blank text clears the address, anything else must be valid.
    assert(parse_remote_address_input("  ") == "");
    assert(parse_remote_address_input("") == "");
    assert(parse_remote_address_input(" Home.Example.net ") == "home.example.net");
    assert(!parse_remote_address_input("not a host"));
}

void remote_host_round_trip() {
    LanHost remote = sample_host();
    remote.remote_host = "home.example.net";
    LanHost local = sample_host();
    local.mac = {1, 2, 3, 4, 5, 6};
    const std::string text = serialize_lan_hosts({remote, local});
    const auto document = nlohmann::ordered_json::parse(text);

    // "remote_host" follows "host" and only exists when set.
    const char *with_remote[] = {"nickname", "mac", "target", "ps5", "host", "remote_host",
                                 "regist_key_hex", "rp_key_hex", "rp_key_type"};
    size_t index = 0;
    for (auto it = document["hosts"][0].begin(); it != document["hosts"][0].end(); ++it, ++index)
        assert(index < 9 && it.key() == with_remote[index]);
    assert(index == 9 && document["hosts"][0]["remote_host"] == "home.example.net");
    assert(!document["hosts"][1].contains("remote_host") && document["hosts"][1].size() == 8);

    const auto parsed = parse_lan_hosts(text);
    assert(parsed.error.empty() && parsed.rejected == 0 && parsed.hosts.size() == 2);
    assert(parsed.hosts[0].remote_host == "home.example.net");
    assert(parsed.hosts[1].remote_host.empty());
    assert_same_host(parsed.hosts[0], remote);

    // Files without the member load unchanged.
    for (const LanHost &host : parse_lan_hosts(two_host_document()).hosts)
        assert(host.remote_host.empty());

    // A bad value is dropped; the console and its keys stay usable.
    auto damaged = nlohmann::ordered_json::parse(two_host_document());
    damaged["hosts"][0]["remote_host"] = 42;
    damaged["hosts"][1]["remote_host"] = "not a host!";
    auto loaded = parse_lan_hosts(damaged.dump());
    assert(loaded.rejected == 0 && loaded.hosts.size() == 2);
    assert(loaded.hosts[0].remote_host.empty() && loaded.hosts[1].remote_host.empty());
    damaged["hosts"][1]["remote_host"] = "Home.Example.NET";
    loaded = parse_lan_hosts(damaged.dump());
    assert(loaded.hosts[1].remote_host == "home.example.net");
}

void remote_update_keeps_keys() {
    std::string text = two_host_document();
    const auto before = nlohmann::ordered_json::parse(text);
    const LanMac ps4{0x11, 0x22, 0x33, 0x44, 0x55, 0x66};

    assert(update_host_remote_in_document(text, ps4, "home.example.net") == HostIpUpdate::Updated);
    auto after = nlohmann::ordered_json::parse(text);
    const auto &entry = after["hosts"][1];
    assert(entry["remote_host"] == "home.example.net");
    // Key strings keep their exact text (uppercase included); the other console is untouched.
    assert(entry["regist_key_hex"] == kRegistB && entry["rp_key_hex"] == kRpB);
    assert(entry["mac"] == "11-22-33-44-55-66" && entry["host"] == "192.168.1.60");
    assert(after["hosts"][0] == before["hosts"][0]);
    const char *order[] = {"nickname", "mac",           "target",     "ps5",        "host",
                           "remote_host", "regist_key_hex", "rp_key_hex", "rp_key_type"};
    size_t index = 0;
    for (auto it = entry.begin(); it != entry.end(); ++it, ++index)
        assert(index < 9 && it.key() == order[index]);
    assert(index == 9);
    const auto keys_before = parse_lan_hosts(two_host_document()).hosts;
    const auto keys_after = parse_lan_hosts(text).hosts;
    assert(keys_after[1].regist_key == keys_before[1].regist_key);
    assert(keys_after[1].morning == keys_before[1].morning && keys_after[1].rp_key_type == 2);
    assert(keys_after[1].remote_host == "home.example.net");

    const std::string updated = text;
    assert(update_host_remote_in_document(text, ps4, "home.example.net") == HostIpUpdate::Unchanged);
    assert(text == updated);
    // A new value replaces the old one in place.
    assert(update_host_remote_in_document(text, ps4, "198.51.100.7") == HostIpUpdate::Updated);
    after = nlohmann::ordered_json::parse(text);
    assert(after["hosts"][1]["remote_host"] == "198.51.100.7" && after["hosts"][1].size() == 9);
    auto it = after["hosts"][1].begin();
    std::advance(it, 5);
    assert(it.key() == "remote_host");

    // Empty clears it: the entry is the original one again.
    assert(update_host_remote_in_document(text, ps4, "") == HostIpUpdate::Updated);
    assert(nlohmann::ordered_json::parse(text) == before);
    assert(update_host_remote_in_document(text, ps4, "") == HostIpUpdate::Unchanged);

    // Only canonical values (callers normalize first); nothing changes otherwise.
    const std::string original = text;
    assert(update_host_remote_in_document(text, ps4, "Home.Example.net") == HostIpUpdate::InvalidAddress);
    assert(update_host_remote_in_document(text, ps4, " home.example.net") == HostIpUpdate::InvalidAddress);
    assert(update_host_remote_in_document(text, ps4, "127.0.0.1") == HostIpUpdate::InvalidAddress);
    const LanMac unknown{9, 9, 9, 9, 9, 9};
    assert(update_host_remote_in_document(text, unknown, "home.example.net") == HostIpUpdate::NotFound);
    assert(text == original);
    std::string bad = R"({"version":2,"hosts":[]})";
    assert(update_host_remote_in_document(bad, ps4, "") == HostIpUpdate::InvalidDocument);

    // An entry without "host" gets the member at its end.
    std::string hostless = R"({"version":1,"hosts":[{"mac":"11:22:33:44:55:66","x":1}]})";
    assert(update_host_remote_in_document(hostless, ps4, "home.example.net") == HostIpUpdate::Updated);
    assert(nlohmann::ordered_json::parse(hostless)["hosts"][0].back() == "home.example.net");
}

void remote_update_file() {
    const std::string path = temp_path("remote");
    assert(cloudplay::storage_write_atomic(path, two_host_document()));
    const LanMac mac{0xaa, 0xbb, 0xcc, 0xdd, 0xee, 0xff};
    assert(update_host_remote(mac, "home.example.net", path) == HostIpUpdate::Updated);
    auto loaded = load_lan_hosts(path);
    assert(loaded.hosts.size() == 2 && loaded.hosts[0].remote_host == "home.example.net");
    assert(loaded.hosts[1].remote_host.empty());
    const auto original = parse_lan_hosts(two_host_document()).hosts;
    assert(loaded.hosts[0].regist_key == original[0].regist_key);
    assert(loaded.hosts[0].morning == original[0].morning);
    assert(!cloudplay::storage_exists(path + ".tmp"));
    // The IP edit keeps the remote address, and the other way round.
    assert(update_host_ip(mac, "192.168.1.88", path) == HostIpUpdate::Updated);
    loaded = load_lan_hosts(path);
    assert(loaded.hosts[0].host == "192.168.1.88" && loaded.hosts[0].remote_host == "home.example.net");
    assert(update_host_remote(mac, "", path) == HostIpUpdate::Updated);
    loaded = load_lan_hosts(path);
    assert(loaded.hosts[0].host == "192.168.1.88" && loaded.hosts[0].remote_host.empty());
    assert(update_host_remote(mac, "home.example.net", path + ".missing") == HostIpUpdate::ReadFailed);
    cloudplay::storage_remove(path);
}

} // namespace

int main() {
    serialize_round_trip();
    save_and_load();
    update_document_keeps_everything_else();
    update_document_rejections();
    update_file();
    mac_helpers();
    ipv4_helpers();
    remote_address_validation();
    remote_host_round_trip();
    remote_update_keeps_keys();
    remote_update_file();
    return 0;
}
