// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_quit_messages.hpp"

#include <chiaki/session.h>

#include <cassert>
#include <cstring>
#include <set>
#include <string>

using namespace lanplay;

namespace {

constexpr int kLastKind = static_cast<int>(LanQuitKind::Generic);
constexpr int kLastReason = CHIAKI_QUIT_REASON_PSN_REGIST_FAILED;

void required_reasons() {
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE) ==
           LanQuitKind::RemotePlayInUse);
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_SESSION_REQUEST_CONNECTION_REFUSED) ==
           LanQuitKind::ConnectionRefused);
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_CTRL_CONNECTION_REFUSED) ==
           LanQuitKind::ConnectionRefused);
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_DISCONNECTED) ==
           LanQuitKind::RemoteDisconnected);
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_VERSION_MISMATCH) ==
           LanQuitKind::VersionMismatch);
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_STOPPED) == LanQuitKind::Stopped);
}

void other_reasons() {
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_SHUTDOWN) ==
           LanQuitKind::ConsoleAsleep);
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_SESSION_REQUEST_UNKNOWN) ==
           LanQuitKind::SessionFailed);
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_CTRL_CONNECT_FAILED) == LanQuitKind::SessionFailed);
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_STREAM_CONNECTION_UNKNOWN) ==
           LanQuitKind::ConnectionLost);
    assert(lan_quit_kind(CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_CRASH) ==
           LanQuitKind::RemotePlayCrashed);
    const int generic[] = {CHIAKI_QUIT_REASON_NONE, CHIAKI_QUIT_REASON_CTRL_UNKNOWN,
                           CHIAKI_QUIT_REASON_PSN_REGIST_FAILED, -1, kLastReason + 1, 255, 100000};
    for (const int reason : generic) assert(lan_quit_kind(reason) == LanQuitKind::Generic);
}

void login_pin_wins() {
    // The app stops the session after the prompt, so the reason is usually STOPPED.
    for (int reason = -1; reason <= kLastReason + 1; ++reason)
        assert(lan_quit_kind(reason, true) == LanQuitKind::LoginPinRequired);
    const LanQuitMessage message = lan_quit_message(LanQuitKind::LoginPinRequired);
    assert(message.is_error && std::strstr(message.title, "passcode") != nullptr);
}

void error_flag_matches_chiaki() {
    for (int reason = CHIAKI_QUIT_REASON_NONE; reason <= kLastReason; ++reason) {
        const LanQuitMessage message = lan_quit_message(lan_quit_kind(reason));
        assert(message.is_error ==
               chiaki_quit_reason_is_error(static_cast<ChiakiQuitReason>(reason)));
    }
}

void every_kind_has_one_line_text() {
    std::set<std::string> titles;
    for (int value = 0; value <= kLastKind; ++value) {
        const auto kind = static_cast<LanQuitKind>(value);
        const LanQuitMessage message = lan_quit_message(kind);
        assert(message.kind == kind);
        assert(message.title && message.fix);
        const std::string title = message.title;
        const std::string fix = message.fix;
        assert(!title.empty() && title.size() <= 48);
        assert(!fix.empty() && fix.size() <= kLanQuitFixMaxChars);
        assert(title.find('\n') == std::string::npos && fix.find('\n') == std::string::npos);
        assert(fix.back() == '.');
        assert(titles.insert(title).second);  // distinct rows in the README table
    }
    const LanQuitMessage unknown = lan_quit_message(static_cast<LanQuitKind>(kLastKind + 1));
    assert(unknown.kind == LanQuitKind::Generic && unknown.is_error);
}

// A stream to the remote address points at the port forwarding, not "this
// network"; titles stay the README's.
void remote_streams_get_remote_fixes() {
    for (int value = 0; value <= kLastKind; ++value) {
        const auto kind = static_cast<LanQuitKind>(value);
        const LanQuitMessage lan = lan_quit_message(kind);
        const LanQuitMessage remote = lan_quit_message(kind, true);
        assert(remote.kind == kind && remote.is_error == lan.is_error);
        assert(std::string(remote.title) == lan.title);
        const std::string fix = remote.fix;
        assert(!fix.empty() && fix.size() <= kLanQuitFixMaxChars && fix.back() == '.');
        assert(fix.find("this network") == std::string::npos);
    }
    for (const LanQuitKind kind : {LanQuitKind::SessionFailed, LanQuitKind::ConnectionRefused})
        assert(std::strstr(lan_quit_message(kind, true).fix, "port forwarding") != nullptr);
    assert(std::strstr(lan_quit_message(LanQuitKind::ConnectionLost, true).fix, "internet") != nullptr);
    assert(std::string(lan_quit_message(LanQuitKind::RemotePlayInUse, true).fix) ==
           lan_quit_message(LanQuitKind::RemotePlayInUse).fix);
}

} // namespace

int main() {
    required_reasons();
    other_reasons();
    login_pin_wins();
    error_flag_matches_chiaki();
    every_kind_has_one_line_text();
    remote_streams_get_remote_fixes();
    return 0;
}
