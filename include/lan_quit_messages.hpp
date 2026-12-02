// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>

namespace lanplay {

// Why a LAN stream ended, grouped by what the user can do about it. The
// README troubleshooting table lists the same titles and fixes.
enum class LanQuitKind : uint8_t {
    Stopped,             // ended from this side (Options+Circle); not an error
    ConsoleAsleep,       // console shut down or entered Rest Mode; not an error
    RemotePlayInUse,     // another device is streaming from the console
    ConnectionRefused,   // nothing accepts Remote Play on the console's address
    SessionFailed,       // session request failed: console unreachable or registration stale
    RemoteDisconnected,  // the console closed a running stream
    ConnectionLost,      // the stream connection failed on this side
    VersionMismatch,     // no Remote Play version both sides accept
    RemotePlayCrashed,   // Remote Play crashed on the console
    LoginPinRequired,    // the console user has a login passcode
    Generic,             // anything else
};

inline constexpr size_t kLanQuitFixMaxChars = 100;

struct LanQuitMessage {
    LanQuitKind kind = LanQuitKind::Generic;
    const char *title = "";  // static string: short headline for the error screen
    const char *fix = "";    // static string: one line, at most kLanQuitFixMaxChars
    bool is_error = true;    // false: a normal end that needs no error screen
};

// `chiaki_quit_reason` is the ChiakiQuitReason of CHIAKI_EVENT_QUIT. Pass
// `login_pin_requested` when CHIAKI_EVENT_LOGIN_PIN_REQUEST arrived during the
// session: the app then stops the session itself, so the quit reason is
// STOPPED although the passcode prompt is the cause. Unknown values -> Generic.
LanQuitKind lan_quit_kind(int chiaki_quit_reason, bool login_pin_requested = false);

LanQuitMessage lan_quit_message(LanQuitKind kind);
// The same for a stream to the console's remote address: the fixes that
// point at "this network" point at the port forwarding instead.
LanQuitMessage lan_quit_message(LanQuitKind kind, bool remote);

} // namespace lanplay
