// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "lan_hosts.hpp"
#include "lan_psn_connect.hpp"
#include "lan_settings.hpp"
#include "radio_input.hpp"

#include <memory>
#include <string>

namespace lanplay {

struct LanStreamOptions {
    bool show_stream_stats = false;
    // Send finger positions on the touchpad; when false they are sent only while
    // the touchpad is physically pressed (see CloudSettings::touchpad_touch).
    bool forward_touchpad_touch = false;
    // Requested video (lan_video_profile of the stream settings). A zero
    // width means the defaults of LanStreamSettings for the host.
    LanVideoProfile video{};
    // Connect to the host's remote address (LanHost::remote_host, through the
    // home router's port forwarding) instead of its LAN address. A name is
    // resolved by chiaki on the worker thread; chiaki's log lines lose every
    // address and the name, and app events only say " remote=1".
    bool remote = false;
    // Set for a stream over the internet: a link with its control hole open.
    // start() takes it over when it returns true.
    std::shared_ptr<PsnLink> internet;
};

// Owns one local Remote Play session to a registered console. Modelled on
// cloudplay::CloudStreamClient without provisioning: the worker thread builds
// a REMOTE_PLAY ChiakiConnectInfo from imported keys and runs the session.
// VideoDec2 and AGC own decode and presentation while the stream is active,
// so the caller must release the UI's EGL surface before start().
class LanStreamClient {
public:
    LanStreamClient();
    ~LanStreamClient();
    LanStreamClient(const LanStreamClient &) = delete;
    LanStreamClient &operator=(const LanStreamClient &) = delete;

    bool start(const LanHost &host, const LanStreamOptions &options);
    void stop();
    // For internet streams, whose teardown needs the network: asks the session
    // to end without blocking. active() turns false when it is done; call
    // stop() then. False when there is nothing to end this way.
    bool request_internet_stop();
    bool internet_stop_pending() const;
    // Asks the console to enter Rest Mode over the live session; call stop()
    // afterwards. Returns false when no session is live or the send fails.
    bool request_rest_mode();
    // Exit prompt while the UI is released: video frames are no longer shown
    // and the loading screen displays `text` (at most 64 characters). The
    // stream cannot be resumed afterwards; stop() it. False if not shown.
    bool show_exit_prompt(const std::string &text);
    // Call once per UI frame while streaming: applies stop requests raised by
    // chiaki callbacks (e.g. a login passcode prompt) from the UI thread.
    void poll();
    bool active() const;
    std::string status() const;
    // ChiakiQuitReason of the last session's CHIAKI_EVENT_QUIT, -1 if none
    // arrived; and whether that session asked for a login passcode.
    int last_quit_reason() const;
    bool login_pin_requested() const;
    void send_pad(const radio_input_pad_state_t &pad);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lanplay
