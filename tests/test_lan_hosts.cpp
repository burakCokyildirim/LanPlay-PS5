// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_hosts.hpp"

#include <cassert>
#include <string>

using namespace lanplay;

namespace {

// Dummy, non-secret test keys.
const std::string kRegist = "00112233445566778899aabbccddeeff";
const std::string kRp = "ffeeddccbbaa99887766554433221100";

std::string entry(const std::string &host, const std::string &regist, const std::string &rp,
                  const std::string &mac = "aa:bb:cc:dd:ee:ff") {
    return R"({"nickname":"PS5-123","mac":")" + mac + R"(","target":1000100,"ps5":true,"host":")" +
           host + R"(","regist_key_hex":")" + regist + R"(","rp_key_hex":")" + rp +
           R"(","rp_key_type":0})";
}

std::string document(const std::string &entries) {
    return R"({"version":1,"hosts":[)" + entries + "]}";
}

void valid_file() {
    const auto result = parse_lan_hosts(document(entry("192.168.1.50", kRegist, kRp)));
    assert(result.error.empty());
    assert(result.rejected == 0);
    assert(result.hosts.size() == 1);
    const LanHost &host = result.hosts[0];
    assert(host.nickname == "PS5-123");
    assert(host.host == "192.168.1.50");
    assert(host.ps5);
    assert(host.target == 1000100);
    assert(host.mac[0] == 0xaa && host.mac[5] == 0xff);
    assert(host.regist_key[0] == 0x00 && host.regist_key[15] == 0xff);
    assert(host.morning[0] == 0xff && host.morning[15] == 0x00);
}

void wrong_key_length() {
    const auto short_regist = parse_lan_hosts(
        document(entry("192.168.1.50", kRegist.substr(0, 30), kRp)));
    assert(short_regist.hosts.empty() && short_regist.rejected == 1);
    const auto long_rp = parse_lan_hosts(document(entry("192.168.1.50", kRegist, kRp + "00")));
    assert(long_rp.hosts.empty() && long_rp.rejected == 1);
    const auto not_hex = parse_lan_hosts(
        document(entry("192.168.1.50", "zz" + kRegist.substr(2), kRp)));
    assert(not_hex.hosts.empty() && not_hex.rejected == 1);
    const auto bad_mac = parse_lan_hosts(
        document(entry("192.168.1.50", kRegist, kRp, "aa:bb:cc:dd:ee")));
    assert(bad_mac.hosts.empty() && bad_mac.rejected == 1);
}

void missing_host_ip() {
    const auto result = parse_lan_hosts(
        document(entry("", kRegist, kRp) + "," + entry("10.0.0.2", kRegist, kRp)));
    assert(result.rejected == 1);
    assert(result.hosts.size() == 1 && result.hosts[0].host == "10.0.0.2");
}

void bad_documents() {
    assert(parse_lan_hosts("not json").error == "invalid_json");
    assert(parse_lan_hosts(R"({"version":2,"hosts":[]})").error == "unsupported_version");
    assert(parse_lan_hosts(R"({"version":1})").error == "missing_hosts");
    assert(load_lan_hosts("/nonexistent/lan_hosts.json").error == "missing");
}

} // namespace

int main() {
    valid_file();
    wrong_key_length();
    missing_host_ip();
    bad_documents();
    return 0;
}
