// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_quit_messages.hpp"

#include <chiaki/session.h>

namespace lanplay {

LanQuitKind lan_quit_kind(int chiaki_quit_reason, bool login_pin_requested) {
    if (login_pin_requested) return LanQuitKind::LoginPinRequired;
    // Casting an int outside the enum's values is undefined, so range-check
    // first. The upper bound is the last ChiakiQuitReason enumerator.
    if (chiaki_quit_reason < CHIAKI_QUIT_REASON_NONE ||
        chiaki_quit_reason > CHIAKI_QUIT_REASON_PSN_REGIST_FAILED)
        return LanQuitKind::Generic;
    // No default label: -Wswitch flags a reason added to the bundled chiaki.
    switch (static_cast<ChiakiQuitReason>(chiaki_quit_reason)) {
    case CHIAKI_QUIT_REASON_STOPPED:
        return LanQuitKind::Stopped;
    case CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_SHUTDOWN:
        return LanQuitKind::ConsoleAsleep;
    case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_IN_USE:
        return LanQuitKind::RemotePlayInUse;
    // ctrl_failed() overwrites CTRL_CONNECTION_REFUSED with CTRL_CONNECT_FAILED
    // today; the mapping stays in case chiaki keeps the precise reason.
    case CHIAKI_QUIT_REASON_SESSION_REQUEST_CONNECTION_REFUSED:
    case CHIAKI_QUIT_REASON_CTRL_CONNECTION_REFUSED:
        return LanQuitKind::ConnectionRefused;
    // chiaki also reports an unreachable console and a rejected registration
    // (application reasons 0x80108b09 and 0x80108b02) as SESSION_REQUEST_UNKNOWN.
    // CTRL_CONNECT_FAILED ends every failed ctrl connect, including a ctrl
    // auth failure from a stale rp_key.
    case CHIAKI_QUIT_REASON_SESSION_REQUEST_UNKNOWN:
    case CHIAKI_QUIT_REASON_CTRL_CONNECT_FAILED:
        return LanQuitKind::SessionFailed;
    case CHIAKI_QUIT_REASON_STREAM_CONNECTION_REMOTE_DISCONNECTED:
        return LanQuitKind::RemoteDisconnected;
    case CHIAKI_QUIT_REASON_STREAM_CONNECTION_UNKNOWN:
        return LanQuitKind::ConnectionLost;
    case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_VERSION_MISMATCH:
        return LanQuitKind::VersionMismatch;
    case CHIAKI_QUIT_REASON_SESSION_REQUEST_RP_CRASH:
        return LanQuitKind::RemotePlayCrashed;
    case CHIAKI_QUIT_REASON_NONE:
    case CHIAKI_QUIT_REASON_CTRL_UNKNOWN:
    case CHIAKI_QUIT_REASON_PSN_REGIST_FAILED:
        return LanQuitKind::Generic;
    }
    return LanQuitKind::Generic;
}

LanQuitMessage lan_quit_message(LanQuitKind kind) {
    switch (kind) {
    case LanQuitKind::Stopped:
        return {kind, "Stream ended", "Select the console to start a new stream.", false};
    case LanQuitKind::ConsoleAsleep:
        return {kind, "Console is off or in Rest Mode",
                "Wake it from the Consoles page or turn it on, then start the stream again.",
                false};
    case LanQuitKind::RemotePlayInUse:
        return {kind, "Remote Play is in use on another device",
                "End Remote Play on the other phone, PC or handheld, then try again.", true};
    case LanQuitKind::ConnectionRefused:
        return {kind, "Console refused the connection",
                "Turn the console on and enable Remote Play in Settings > System > Remote Play.",
                true};
    case LanQuitKind::SessionFailed:
        return {kind, "Console did not start Remote Play",
                "Check that it is on and on this network; if it keeps failing, remove and add "
                "it again.",
                true};
    case LanQuitKind::RemoteDisconnected:
        return {kind, "Console ended the stream",
                "Check the console's screen for a message, then start the stream again.", true};
    case LanQuitKind::ConnectionLost:
        return {kind, "Connection to the console was lost",
                "Use a cable or 5 GHz Wi-Fi, or lower the bitrate or resolution in Settings.",
                true};
    case LanQuitKind::VersionMismatch:
        return {kind, "Remote Play version not supported",
                "Install the latest release of this app; if it persists, remove and add the "
                "console again.",
                true};
    case LanQuitKind::RemotePlayCrashed:
        return {kind, "Remote Play crashed on the console", "Restart the console, then try again.",
                true};
    case LanQuitKind::LoginPinRequired:
        return {kind, "Console user has a login passcode",
                "Passcode entry is not supported yet: remove it in Users and Accounts > Login "
                "Settings.",
                true};
    case LanQuitKind::Generic:
        break;
    }
    return {LanQuitKind::Generic, "Stream stopped unexpectedly",
            "Try again; if it keeps happening, restart both consoles.", true};
}

LanQuitMessage lan_quit_message(LanQuitKind kind, bool remote) {
    LanQuitMessage message = lan_quit_message(kind);
    if (!remote) return message;
    switch (message.kind) {
    case LanQuitKind::ConnectionRefused:
        message.fix = "Turn the console on and check the router's port forwarding (TCP and UDP 9295).";
        break;
    case LanQuitKind::SessionFailed:
        message.fix =
            "Check the remote address and the router's port forwarding; test from outside the home.";
        break;
    case LanQuitKind::ConnectionLost:
        message.fix = "The internet connection is too slow: lower the bitrate or resolution in Settings.";
        break;
    default:
        break;
    }
    return message;
}

} // namespace lanplay
