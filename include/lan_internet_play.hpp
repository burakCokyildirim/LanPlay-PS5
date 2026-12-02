// SPDX-License-Identifier: GPL-3.0-or-later
// "Play over PSN (experimental)" on the Consoles page: the confirmation for a
// PS5 that is Offline here and has no remote address (choose_console_action),
// what it shows while connecting, and what X and Circle do. No drawing and no
// chiaki here.
#pragma once

#include "lan_discovery_model.hpp"
#include "lan_hosts.hpp"
#include "lan_psn_connect.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lanplay {

struct InternetDialog {
    std::string title;
    std::vector<std::string> lines;
};

struct InternetReady {
    LanMac mac{};  // the console to stream
    std::shared_ptr<PsnLink> link;
};

class LanInternetPlay {
public:
    LanInternetPlay(std::shared_ptr<PsnTokenStore> store, std::shared_ptr<PsnBackend> backend);

    // Opted in and signed in, for a PS5 that discovery reports as offline.
    bool available(const LanHost &host, HostPresence presence) const;
    // Opens the confirmation dialog. False when not available().
    bool offer(const LanHost &host, HostPresence presence);
    bool dialog_open() const { return mode_ != Mode::Closed; }
    std::optional<InternetDialog> dialog() const;
    // X or Circle while the dialog is open. Never blocks.
    void press(bool cross);
    // Once per frame on the UI thread: closes the dialog and returns the link
    // when the connection is ready.
    std::optional<InternetReady> poll();
    // A link from poll() that no stream took.
    void discard(std::shared_ptr<PsnLink> link);

private:
    enum class Mode { Closed, Confirm, Connecting, Failed };

    std::shared_ptr<PsnTokenStore> store_;
    PsnConnector connector_;
    Mode mode_ = Mode::Closed;
    LanMac mac_{};
    std::string nickname_;
    std::string error_;
};

} // namespace lanplay
