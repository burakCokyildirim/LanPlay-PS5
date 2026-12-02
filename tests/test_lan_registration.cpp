// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_host_import.hpp"
#include "lan_regist.hpp"

#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

using namespace lanplay;

namespace {

// Dummy, non-secret test values.
const std::string kRegist = "00112233445566778899aabbccddeeff";
const std::string kRp = "ffeeddccbbaa99887766554433221100";
const std::string kAccount = "AQIDBAUGBwg=";  // bytes 01..08

bool contains(const std::string &text, const std::string &needle) {
    return text.find(needle) != std::string::npos;
}

std::string host_entry(const std::string &mac, const std::string &host,
                       const std::string &regist = kRegist, const std::string &rp = kRp) {
    return R"({"nickname":"PS5-123","mac":")" + mac + R"(","target":1000100,"ps5":true,"host":")" +
           host + R"(","regist_key_hex":")" + regist + R"(","rp_key_hex":")" + rp +
           R"(","rp_key_type":0})";
}

std::string import_body(const std::string &entries, int version = 1) {
    return R"({"version":)" + std::to_string(version) + R"(,"hosts":[)" + entries + "]}";
}

std::string regist_body(const std::string &host, const std::string &pin_json,
                        const std::string &account = kAccount) {
    return R"({"host":")" + host + R"(","pin":)" + pin_json + R"(,"psn_account_id":")" + account +
           R"("})";
}

LanHost make_host(uint8_t last_mac_byte, const std::string &address, const std::string &nickname,
                  uint8_t key_byte) {
    LanHost host;
    host.nickname = nickname;
    host.mac = {0xaa, 0xbb, 0xcc, 0xdd, 0xee, last_mac_byte};
    host.target = kRegistTargetPs5;
    host.ps5 = true;
    host.host = address;
    host.regist_key.fill(key_byte);
    host.morning.fill(static_cast<uint8_t>(key_byte + 1));
    return host;
}

void ipv4_addresses() {
    assert(is_lan_ipv4("192.168.1.50"));
    assert(is_lan_ipv4("10.0.0.1"));
    assert(is_lan_ipv4("172.16.255.254"));
    assert(!is_lan_ipv4(""));
    assert(!is_lan_ipv4("192.168.1"));
    assert(!is_lan_ipv4("192.168.1.50.1"));
    assert(!is_lan_ipv4("192.168.1.256"));
    assert(!is_lan_ipv4("192.168.01.50"));
    assert(!is_lan_ipv4("192.168..50"));
    assert(!is_lan_ipv4(" 192.168.1.50"));
    assert(!is_lan_ipv4("192.168.1.50 "));
    assert(!is_lan_ipv4("ps5.local"));
    assert(!is_lan_ipv4("0.1.2.3"));
    assert(!is_lan_ipv4("127.0.0.1"));
    assert(!is_lan_ipv4("224.0.0.1"));
    assert(!is_lan_ipv4("255.255.255.255"));
    assert(!is_lan_ipv4("1234.1.1.1"));
}

void account_ids() {
    const auto padded = decode_psn_account_id(kAccount);
    assert(padded);
    for (size_t i = 0; i < padded->size(); ++i) assert((*padded)[i] == i + 1);
    assert(decode_psn_account_id("AQIDBAUGBwg") == padded);
    assert(decode_psn_account_id("  AQIDBAUGBwg=\n") == padded);
    const auto standard = decode_psn_account_id("+/+/AAAAAAA=");
    assert(standard && (*standard)[0] == 0xfb && (*standard)[1] == 0xff && (*standard)[2] == 0xbf);
    assert(decode_psn_account_id("-_-_AAAAAAA=") == standard);
    // Bad base64.
    assert(!decode_psn_account_id(""));
    assert(!decode_psn_account_id("AQID*AUGBwg="));
    assert(!decode_psn_account_id("AQIDBA=GBwg="));
    assert(!decode_psn_account_id("AQIDBAUGBwg=="));
    assert(!decode_psn_account_id("AQID BAUGBwg="));
    assert(!decode_psn_account_id("AQIDBAUGBwh="));  // non-zero trailing bits
    // Wrong decoded length.
    assert(!decode_psn_account_id("AQIDBAUG"));      // 6 bytes
    assert(!decode_psn_account_id("AQIDBAUGBwgJ"));  // 9 bytes
    assert(!decode_psn_account_id("AQIDBAUGBw=="));  // 7 bytes
}

void pins() {
    assert(parse_regist_pin("12345678") == 12345678u);
    assert(parse_regist_pin("01234567") == 1234567u);
    assert(!parse_regist_pin("1234567"));
    assert(!parse_regist_pin("123456789"));
    assert(!parse_regist_pin("1234567a"));
    assert(!parse_regist_pin(" 1234567"));
    assert(!parse_regist_pin(""));
}

void macs() {
    const auto mac = parse_mac_text("AE:f1:0c:36:5B:ca");
    assert(mac && (*mac)[0] == 0xae && (*mac)[5] == 0xca);
    assert(format_mac(*mac) == "ae:f1:0c:36:5b:ca");
    assert(parse_mac_text("ae-f1-0c-36-5b-ca") == mac);
    assert(!parse_mac_text("ae:f1:0c:36:5b"));
    assert(!parse_mac_text("ae:f1-0c:36:5b:ca"));
    assert(!parse_mac_text("ae:f1:0c:36:5b:cg"));
}

std::string code_of(const ValidationError &error) { return error.code; }

void regist_bodies() {
    const auto ok = parse_regist_request(regist_body("192.168.1.223", "\"01234567\""));
    assert(ok.ok());
    assert(ok.value->host == "192.168.1.223");
    assert(ok.value->pin == 1234567u);
    assert(ok.value->psn_account_id[7] == 8);

    // Wrong PIN length or type.
    assert(code_of(parse_regist_request(regist_body("192.168.1.223", "12345678")).error) ==
           "invalid_pin");
    assert(code_of(parse_regist_request(regist_body("192.168.1.223", "\"1234567\"")).error) ==
           "invalid_pin");
    const auto long_pin = parse_regist_request(regist_body("192.168.1.223", "\"123456789\""));
    assert(code_of(long_pin.error) == "invalid_pin" && !contains(long_pin.error.message, "123456789"));

    // Bad base64 / wrong account ID length.
    assert(code_of(parse_regist_request(
                       regist_body("192.168.1.223", "\"12345678\"", "AQID*AUGBwg="))
                       .error) == "invalid_account_id");
    const auto short_account =
        parse_regist_request(regist_body("192.168.1.223", "\"12345678\"", "AQIDBAUG"));
    assert(code_of(short_account.error) == "invalid_account_id");
    assert(!contains(short_account.error.message, "AQIDBAUG"));

    assert(code_of(parse_regist_request(regist_body("192.168.1.256", "\"12345678\"")).error) ==
           "invalid_address");
    assert(code_of(parse_regist_request(R"({"host":"192.168.1.223"})").error) == "invalid_pin");
    assert(code_of(parse_regist_request("[]").error) == "invalid_json");
    assert(code_of(parse_regist_request("{").error) == "invalid_json");
    assert(code_of(parse_regist_request("").error) == "invalid_json");

    std::string deep(40, '[');
    deep += std::string(40, ']');
    assert(code_of(parse_regist_request(deep).error) == "invalid_json");
    // Brackets inside strings do not count as nesting.
    assert(parse_regist_request(R"({"host":"192.168.1.223","pin":"12345678",)"
                                R"("psn_account_id":"AQIDBAUGBwg=","note":"[[[[[[[[[[[["})")
               .ok());

    // Oversized body.
    std::string oversized = regist_body("192.168.1.223", "\"12345678\"");
    oversized.insert(1, R"("pad":")" + std::string(kSetupBodyMaxBytes, 'x') + R"(",)");
    const auto too_large = parse_regist_request(oversized);
    assert(code_of(too_large.error) == "body_too_large" && too_large.error.http_status == 413);
}

std::string import_code(const std::string &body) { return code_of(parse_hosts_import(body).error); }

std::string target_entry(const std::string &extra) {
    return R"({"nickname":"x","mac":"aa:bb:cc:dd:ee:01","host":"192.168.1.50","regist_key_hex":")" +
           kRegist + R"(","rp_key_hex":")" + kRp + "\"," + extra + "}";
}

void import_bodies() {
    const auto ok = parse_hosts_import(import_body(host_entry("aa:bb:cc:dd:ee:01", "192.168.1.50") +
                                                   "," +
                                                   host_entry("aa:bb:cc:dd:ee:02", "192.168.1.51")));
    assert(ok.ok() && ok.value->size() == 2);
    assert((*ok.value)[0].regist_key[15] == 0xff && (*ok.value)[1].mac[5] == 0x02);

    // Wrong key length or non-hex keys.
    assert(import_code(import_body(host_entry("aa:bb:cc:dd:ee:01", "192.168.1.50",
                                              kRegist.substr(0, 30)))) == "invalid_key");
    assert(import_code(import_body(host_entry("aa:bb:cc:dd:ee:01", "192.168.1.50", kRegist,
                                              kRp + "00"))) == "invalid_key");
    assert(import_code(import_body(host_entry("aa:bb:cc:dd:ee:01", "192.168.1.50",
                                              "zz" + kRegist.substr(2)))) == "invalid_key");
    // Other entry problems.
    assert(import_code(import_body(host_entry("aa:bb:cc:dd:ee:01", ""))) == "invalid_address");
    assert(import_code(import_body(host_entry("aa:bb:cc:dd:ee:01", "ps5.local"))) ==
           "invalid_address");
    assert(import_code(import_body(host_entry("00:00:00:00:00:00", "192.168.1.50"))) ==
           "invalid_mac");
    assert(import_code(import_body(host_entry("aa:bb:cc:dd:ee", "192.168.1.50"))) == "invalid_mac");
    assert(import_code(import_body(host_entry("aa:bb:cc:dd:ee:01", "192.168.1.50") + "," +
                                   host_entry("AA:BB:CC:DD:EE:01", "192.168.1.51"))) ==
           "duplicate_mac");
    assert(import_code(import_body(target_entry(R"("target":-1)"))) == "invalid_target");
    assert(import_code(import_body(target_entry(R"("target":4294967296)"))) == "invalid_target");
    assert(import_code(import_body(target_entry(R"("ps5":"yes")"))) == "invalid_target");
    assert(import_code(import_body(target_entry(R"("nickname":7)"))) == "invalid_nickname");
    assert(import_code(import_body("42")) == "invalid_host");
    // Document problems.
    assert(import_code(import_body(host_entry("aa:bb:cc:dd:ee:01", "192.168.1.50"), 2)) ==
           "unsupported_version");
    assert(import_code(R"({"version":1})") == "missing_hosts");
    assert(import_code(R"({"version":4294967297,"hosts":[]})") == "unsupported_version");
    assert(import_code(import_body("")) == "no_hosts");
    std::string many;
    for (int i = 0; i < 17; ++i) {
        char mac[18];
        std::snprintf(mac, sizeof(mac), "aa:bb:cc:dd:ee:%02x", i + 1);
        many += (i ? "," : "") + host_entry(mac, "192.168.1.50");
    }
    assert(import_code(import_body(many)) == "too_many_hosts");
    // Oversized body.
    std::string oversized = import_body(host_entry("aa:bb:cc:dd:ee:01", "192.168.1.50"));
    oversized.insert(1, R"("pad":")" + std::string(kSetupBodyMaxBytes, 'x') + R"(",)");
    const auto too_large = parse_hosts_import(oversized);
    assert(code_of(too_large.error) == "body_too_large" && too_large.error.http_status == 413);
    // Error messages never echo key material.
    const auto bad = parse_hosts_import(
        import_body(host_entry("aa:bb:cc:dd:ee:01", "192.168.1.50", kRegist, kRp + "00")));
    assert(contains(bad.error.message, "Console 1") && !contains(bad.error.message, kRp));

    // An optional remote address (chiaki-ng manual remote host), stored canonical.
    const auto remote = parse_hosts_import(import_body(target_entry(R"("remote_host":"Home.Example.NET")")));
    assert(remote.ok() && (*remote.value)[0].remote_host == "home.example.net");
    const auto remote_ip = parse_hosts_import(import_body(target_entry(R"("remote_host":"198.51.100.7")")));
    assert(remote_ip.ok() && (*remote_ip.value)[0].remote_host == "198.51.100.7");
    assert(import_code(import_body(target_entry(R"("remote_host":"not a host")"))) ==
           "invalid_remote_host");
    assert(import_code(import_body(target_entry(R"("remote_host":7)"))) == "invalid_remote_host");
    const auto refused = parse_hosts_import(import_body(target_entry(R"("remote_host":"bad_name.example.net")")));
    assert(!contains(refused.error.message, "bad_name") && contains(refused.error.message, "Console 1"));
    assert(parse_hosts_import(import_body(target_entry(R"("remote_host":"")"))).ok());  // empty: none
}

void merge_and_remove() {
    const std::vector<LanHost> existing = {make_host(1, "192.168.1.50", "Living room", 0x10),
                                           make_host(2, "192.168.1.51", "Bedroom", 0x20)};
    LanHost refreshed = make_host(1, "192.168.1.60", "", 0x30);
    const LanHost fresh = make_host(3, "192.168.1.52", "PS5-777", 0x40);

    const MergeResult merged = merge_hosts_by_mac(existing, {refreshed, fresh});
    assert(merged.ok && merged.added == 1 && merged.updated == 1);
    assert(merged.hosts.size() == 3);
    assert(merged.hosts[0].mac[5] == 1 && merged.hosts[0].host == "192.168.1.60");
    assert(merged.hosts[0].nickname == "Living room");  // kept: incoming name was empty
    assert(merged.hosts[0].regist_key[0] == 0x30 && merged.hosts[0].morning[0] == 0x31);
    assert(merged.hosts[1].nickname == "Bedroom" && merged.hosts[2].nickname == "PS5-777");
    // Inputs are not modified.
    assert(existing[0].host == "192.168.1.50" && existing[0].regist_key[0] == 0x10);

    refreshed.nickname = "Renamed";
    assert(merge_hosts_by_mac(existing, {refreshed}).hosts[0].nickname == "Renamed");
    assert(merge_hosts_by_mac({}, {fresh}).added == 1);

    // A new registration (PIN or import without one) keeps the remote address;
    // an import that has one replaces it.
    std::vector<LanHost> away = existing;
    away[0].remote_host = "home.example.net";
    assert(merge_hosts_by_mac(away, {refreshed}).hosts[0].remote_host == "home.example.net");
    LanHost moved = refreshed;
    moved.remote_host = "198.51.100.7";
    assert(merge_hosts_by_mac(away, {moved}).hosts[0].remote_host == "198.51.100.7");
    assert(merge_hosts_by_mac(away, {fresh}).hosts[2].remote_host.empty());

    std::vector<LanHost> full;
    for (size_t i = 0; i < kLanHostsMaxCount; ++i)
        full.push_back(make_host(static_cast<uint8_t>(i + 10), "192.168.1.50", "", 1));
    const MergeResult overflow = merge_hosts_by_mac(full, {fresh});
    assert(!overflow.ok && overflow.hosts.size() == kLanHostsMaxCount && overflow.added == 0);
    assert(merge_hosts_by_mac(full, {full[0]}).ok);  // updating in place still fits

    const RemoveResult removed = remove_host_by_mac(existing, existing[0].mac);
    assert(removed.removed && removed.hosts.size() == 1 && removed.hosts[0].nickname == "Bedroom");
    assert(existing.size() == 2);
    const RemoveResult missing = remove_host_by_mac(existing, fresh.mac);
    assert(!missing.removed && missing.hosts.size() == 2);

    assert(find_host_by_address(existing, "192.168.1.51") == &existing[1]);
    assert(find_host_by_address(existing, "192.168.1.99") == nullptr);
}

void responses_hold_no_keys() {
    const std::vector<LanHost> hosts = {make_host(1, "192.168.1.50", "Living room", 0xab)};
    const std::string keys_hex = "abababab";
    const ConsoleSummary discovered{"PS5-STOCK", "ae:f1:0c:36:5b:ca", "192.168.1.223", true, "standby"};
    const std::string consoles = consoles_json(hosts, {discovered});
    assert(contains(consoles, R"("registered":[{)") && contains(consoles, "Living room"));
    assert(contains(consoles, R"("mac":"aa:bb:cc:dd:ee:01")"));
    assert(contains(consoles, R"("state":"standby")"));
    assert(!contains(consoles, keys_hex) && !contains(consoles, "regist_key") &&
           !contains(consoles, "rp_key"));

    MergeResult merged;
    merged.hosts = hosts;
    merged.added = 1;
    merged.updated = 1;
    const std::string imported = import_result_json(merged);
    assert(contains(imported, R"("status":"imported")") && contains(imported, R"("added":1)"));
    assert(!contains(imported, keys_hex) && !contains(imported, "Living room"));
    MergeResult full;
    full.ok = false;
    assert(contains(import_result_json(full), "too_many_hosts"));

    const ValidationError error{"invalid_pin", "The PIN must be 8 digits.", 400};
    assert(validation_error_json(error) ==
           "{\"message\":\"The PIN must be 8 digits.\",\"status\":\"invalid_pin\"}\n");

    const std::string status =
        regist_status_json({RegistState::Saving, "Registered PS5-STOCK. Saving...", 3});
    assert(status ==
           "{\"attempt\":3,\"message\":\"Registered PS5-STOCK. Saving...\",\"state\":\"saving\"}\n");
    assert(std::string(regist_state_name(RegistState::Canceled)) == "canceled");
}

RegistFailure scan(const std::vector<std::string> &lines) {
    RegistLogScanner scanner;
    for (const std::string &line : lines) scanner.feed(line);
    return scanner.failure();
}

std::vector<std::string> after_connect(std::vector<std::string> tail) {
    std::vector<std::string> lines = {"Regist starting search", "Regist sending search packet",
                                      "Regist received search response from 192.168.1.223",
                                      "Regist connected to 192.168.1.223, sending request",
                                      "Regist waiting for response"};
    lines.insert(lines.end(), tail.begin(), tail.end());
    return lines;
}

void failure_classification() {
    const std::string host = "192.168.1.223";
    const RegistFailure wrong_pin = scan(after_connect(
        {"Regist received HTTP code 403",
         "Reported Application Reason: 0x80108b09 (Regist failed, probably invalid PIN)",
         "Regist eventually failed"}));
    assert(wrong_pin.error == RegistError::WrongPin && wrong_pin.http_code == 403);
    assert(contains(describe_regist_failure(wrong_pin, host), "PIN"));

    const std::string refused =
        std::string("Regist failed to receive search response: ") + std::strerror(ECONNREFUSED);
    const RegistFailure closed = scan({"Regist starting search", refused, "Regist search failed"});
    assert(closed.error == RegistError::LinkScreenClosed);
    assert(contains(describe_regist_failure(closed, host), "Link Device"));
    assert(scan({"The console refused the registration search, keep its Link Device (PS5) or Add "
                 "Device (PS4) screen with the code open while registering"})
               .error == RegistError::LinkScreenClosed);

    const RegistFailure timeout =
        scan({"Regist starting search", "Regist sending search packet",
              "Regist timed out waiting for search response", "Regist search failed"});
    assert(timeout.error == RegistError::Unreachable);
    assert(contains(describe_regist_failure(timeout, host), host));
    assert(scan({"Regist failed to receive search response: Host is down"}).error ==
           RegistError::Unreachable);
    assert(scan({"Regist failed to getaddrinfo on 192.168.1.223"}).error ==
           RegistError::Unreachable);

    assert(scan(after_connect({"Regist received HTTP code 403",
                               "Reported Application Reason: 0x80108b02 (Invalid PSN ID)"}))
               .error == RegistError::AccountRejected);
    assert(scan(after_connect({"Regist received HTTP code 403",
                               "Reported Application Reason: 0x80108b10 (Remote is already in use)"}))
               .error == RegistError::ConsoleBusy);
    const RegistFailure other = scan(after_connect(
        {"Regist received HTTP code 500", "Reported Application Reason: 0x80108bff (unknown)"}));
    assert(other.error == RegistError::Rejected);
    const std::string other_text = describe_regist_failure(other, host);
    assert(contains(other_text, "HTTP 500") && contains(other_text, "0x80108bff"));
    assert(contains(describe_regist_failure(scan(after_connect({"Regist received HTTP code 403"})),
                                            host),
                    "(HTTP 403)"));

    assert(scan(after_connect({"Regist failed to receive response HTTP header",
                               "Regist eventually failed"}))
               .error == RegistError::NoResponse);
    assert(scan(after_connect({"Regist response is missing RegistKey (or it was invalid)"})).error ==
           RegistError::BadResponse);
    assert(scan({"Regist failed to format payload"}).error == RegistError::Internal);
    assert(scan({}).error == RegistError::Unreachable);

    RegistLogScanner scanner;
    scanner.feed("Regist received HTTP code 403");
    scanner.reset();
    assert(scanner.failure().error == RegistError::Unreachable);

    const LanHost known = make_host(1, "192.168.1.50", "Living room", 1);
    assert(contains(already_registered_message(known),
                    "Living room (192.168.1.50) is already registered"));
}

} // namespace

int main() {
    ipv4_addresses();
    account_ids();
    pins();
    macs();
    regist_bodies();
    import_bodies();
    merge_and_remove();
    responses_hold_no_keys();
    failure_classification();
    std::puts("test_lan_registration: ok");
    return 0;
}
