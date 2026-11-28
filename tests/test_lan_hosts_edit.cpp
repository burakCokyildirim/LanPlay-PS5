// SPDX-License-Identifier: GPL-3.0-or-later
// lan_hosts.json writer, IP update (discovery healing / manual edit) and the
// IPv4 / MAC helpers. Synthetic, non-secret keys only.
#include "lan_hosts.hpp"
#include "storage_io.hpp"

#include <nlohmann/json.hpp>

#include <cassert>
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
    return 0;
}
