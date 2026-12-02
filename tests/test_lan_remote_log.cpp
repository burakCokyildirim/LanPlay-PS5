// SPDX-License-Identifier: GPL-3.0-or-later
// Redaction of chiaki log lines of a stream to a remote address. The lines
// copy the formats of chiaki's session.c and ctrl.c; addresses are
// documentation ranges and example.net names.
#include "lan_remote_log.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

using lanplay::redact_remote_log;

namespace {

void fail(const char *what, const std::string &line, const std::string &output) {
    std::fprintf(stderr, "%s\n  in:  %s\n  out: %s\n", what, line.c_str(), output.c_str());
    std::exit(1);
}

void becomes(const std::string &line, const std::string &remote, const std::string &expected) {
    const std::string output = redact_remote_log(line, remote);
    if (output != expected) fail("unexpected", line, output);
}

void hides(const std::string &line, const std::string &secret, const std::string &remote = "") {
    const std::string output = redact_remote_log(line, remote);
    if (line.find(secret) == std::string::npos) fail("bad test", line, secret);
    if (output.find(secret) != std::string::npos) fail("leaked", line, output);
}

void addresses_chiaki_logs() {
    becomes("Trying to request session from 198.51.100.7:9295", "home.example.net",
            "Trying to request session from [remote]");
    becomes("Connected to 198.51.100.7:9295", "", "Connected to [remote]");
    becomes("Ctrl connected to 203.0.113.20:9295", "198.51.100.7", "Ctrl connected to [remote]");
    becomes("Session request connect failed: Network", "home.example.net",
            "Session request connect failed: Network");
}

void the_name_in_any_case() {
    becomes("resolving HOME.Example.NET failed", "home.example.net", "resolving [remote] failed");
    becomes("home.example.net home.example.net", "home.example.net", "[remote] [remote]");
    hides("host=home.example.net:9295", "home.example", "home.example.net");
}

void every_address_form() {
    hides("fallback to [2001:db8::7]:9295", "2001:db8");
    hides("fallback to 2001:db8::7", "2001:db8");
    hides("local 192.168.1.50 too", "192.168.1.50");  // no address at all in a remote session
    hides("odd 198.51.100.7.9 form", "198.51.100.7");
    hides("glued x198.51.100.7y", "198.51.100.7");
}

void keeps_what_is_needed_to_debug() {
    const char *unchanged[] = {
        "Takion connecting (version 12, service_type: remote_play)",
        "Reported Application Reason: 0x80108b02 (don't know)",
        "Detected Server RP-Version PS5_1",
        "Takion stream route=remote_play port=9296 version=12",
        "chiaki 2.2.0 build",
        "Session has quit with reason 12",
        "",
    };
    for (const char *line : unchanged) becomes(line, "home.example.net", line);
    // An empty name redacts nothing by itself.
    becomes("Starting session request for PS5", "", "Starting session request for PS5");
}

} // namespace

int main() {
    addresses_chiaki_logs();
    the_name_in_any_case();
    every_address_form();
    keeps_what_is_needed_to_debug();
    std::puts("lan remote log tests passed");
    return 0;
}
