// SPDX-License-Identifier: GPL-3.0-or-later
// The lines copy the formats of chiaki's holepunch.c, rudp.c, stun.h, regist.c
// and ctrl.c; every value is made up.
#include "lan_psn_log_filter.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using lanplay::filter_psn_log;

namespace {

void fail(const char *what, const std::string &line, const std::string &output) {
    std::fprintf(stderr, "%s\n  in:  %s\n  out: %s\n", what, line.c_str(), output.c_str());
    std::exit(1);
}

void hides(const std::string &line, const std::string &secret) {
    const std::string output = filter_psn_log(line);
    if (line.find(secret) == std::string::npos) fail("bad test", line, secret);
    if (output.find(secret) != std::string::npos) fail("leaked", line, output);
}

void becomes(const std::string &line, const std::string &expected) {
    const std::string output = filter_psn_log(line);
    if (output != expected) fail("unexpected", line, output);
}

void tokens() {
    hides("Authorization: Bearer 0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0", "0f1e2d3c");
    hides("oauth header bearer abc", "abc");
    hides("token 0f1e2d3c-4b5a-6978-8796-a5b4c3d2e1f0 rejected", "0f1e2d3c");
    hides("using eyJhbGciOiJSUzI1NiIsImtpZCI6.eyJzdWIiOiIxMjM0NTY3ODkwIiwi.c2lnbmF0dXJlLXZhbHVl",
          "c2lnbmF0dXJl");
    hides("value v3.AbCdEfGhIjKlMnOpQrStUvWxYz", "AbCdEfGh");
    hides("access_token=short", "short");
    hides("{\"access_token\":\"x1\"}", "x1");
    hides("npsso=tiny", "tiny");
}

void session_and_device_ids() {
    hides("chiaki_holepunch_session_start: Starting holepunch session "
          "123e4567-e89b-42d3-a456-426614174000 for the PS5 console with duid "
          "00000007004100800123456789abcdef0123456789abcdef0123456789abcdef",
          "123e4567");
    hides("Duid: 00000007004100800123456789abcdef0123456789abcdef0123456789abcdef", "00410080");
    hides("ignoring deletion of unrelated session 123e4567-e89b-42d3-a456-426614174000 (ours is "
          "00000000-1111-4222-8333-444444444444)", "444444444444");
    hides("Invalid Session Id \"1764000000AB\" received", "1764000000AB");
    hides("account 1234567890123456789 joined", "1234567890123456789");
    hides("session_message_parse: Failed to decode skey: 'c2hvcnQ='", "c2hvcnQ");
    hides("unbalanced 'c2hvcnQ", "c2hvcnQ");
    hides("hashed id 0a1b2c3d4e5f60718293", "0a1b2c3d");
}

void addresses() {
    becomes("check_candidates: Received new candidate at 203.0.113.7:9303",
            "check_candidates: Received new candidate at [ip]");
    hides("check_candidates: Sending request failed for 192.168.1.50:9303 with error: x",
          "192.168.1.50");
    hides("addr=203.0.113.7,", "203.0.113.7");
    hides("local [2001:db8::17]:3478 ok", "2001:db8");
    hides("local 2001:db8:0:1::17 ok", "2001:db8");
    hides("fe80::1%en0", "fe80");
    hides("mac aa:bb:cc:dd:ee:ff", "aa:bb");
    hides("mac aabbccddeeff", "aabbccddeeff");
    hides("http://203.0.113.7:1900/igd.xml", "203.0.113.7");
}

void urls_keep_only_the_host() {
    becomes("Fetching device list from https://web.np.playstation.com/api/x?platform=PS5&a=b "
            "failed with HTTP code 401",
            "Fetching device list from https://web.np.playstation.com/[path] failed with HTTP "
            "code 401");
    hides("https://user@host.example/secretpath", "user");
    hides("wss://push.example.net/np/pushNotification", "pushNotification");
}

void data_and_dumps() {
    becomes("offset 0  1  2  3  4  5  6  7  8  9  a  b  c  d  e  f  0123456789abcdef", "");
    becomes("000000 de ad be ef 00 11 22 33 44 55 66 77 88 99 aa bb ................", "");
    becomes("     0 de ad be ef de                                  Xy7..           ", "");
    becomes("10 de                                               Q", "");
    hides("deadbeefdeadbeefdeadbeef", "deadbeef");
    hides("JSON was: { \"to\": { \"onlineId\": \"somebody\" } }", "somebody");
    hides("first line\n\"accountId\": \"42\"", "42");
    becomes("", "");
    becomes("   ", "");
    hides("My-PS5 successfully registered for Remote Play", "My-PS5");
}

void keeps_what_is_needed_to_debug() {
    becomes("chiaki_holepunch_session_create: Timed out after 30 seconds waiting for the push "
            "notification websocket to open",
            "chiaki_holepunch_session_create: Timed out after 30 seconds waiting for the push "
            "notification websocket to open");
    becomes("http_ps4_session_wakeup: failed with error 5",
            "http_ps4_session_wakeup: failed with error 5");
    becomes("PSN regist failed, exiting...", "PSN regist failed, exiting...");
    becomes("websocket_thread_func: CURL error SSL peer certificate or SSH remote key was not OK",
            "websocket_thread_func: CURL error SSL peer certificate or SSH remote key was not OK");
    becomes("Reported Application Reason: 0x80108b02 (don't know)",
            "Reported Application Reason: 0x80108b02 (don't know)");
    becomes("tab\there", "tab here");
    const std::string longest = filter_psn_log(std::string(2000, ' ') + "x " +
                                               std::string(2000, '!'));
    if (longest.size() > 400) fail("too long", "", longest);
}

} // namespace

int main() {
    tokens();
    session_and_device_ids();
    addresses();
    urls_keep_only_the_host();
    data_and_dumps();
    keeps_what_is_needed_to_debug();
    std::puts("lan psn log filter tests passed");
    return 0;
}
