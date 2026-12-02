// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_internet_play.hpp"

#include <utility>

namespace lanplay {

LanInternetPlay::LanInternetPlay(std::shared_ptr<PsnTokenStore> store,
                                 std::shared_ptr<PsnBackend> backend)
    : store_(store), connector_(std::move(store), std::move(backend)) {}

bool LanInternetPlay::available(const LanHost &host, HostPresence presence) const {
    return host.ps5 && !host.nickname.empty() && presence == HostPresence::Offline &&
           store_->ready();
}

bool LanInternetPlay::offer(const LanHost &host, HostPresence presence) {
    if (dialog_open() || !available(host, presence)) return false;
    mode_ = Mode::Confirm;
    mac_ = host.mac;
    nickname_ = host.nickname;
    error_.clear();
    return true;
}

std::optional<InternetDialog> LanInternetPlay::dialog() const {
    switch (mode_) {
    case Mode::Closed: return std::nullopt;
    case Mode::Confirm:
        return InternetDialog{
            "Play " + nickname_ + " over the internet?",
            {"Experimental. Uses your PlayStation Network sign-in to reach the console from "
             "another network. The console registers LanPlay anew for every session.",
             "Press X to connect, or Circle to go back."}};
    case Mode::Connecting:
        return InternetDialog{"Connecting to " + nickname_,
                              {psn_stage_text(connector_.snapshot().stage),
                               "This can take up to two minutes. Press Circle to cancel."}};
    case Mode::Failed: return InternetDialog{"Could not connect to " + nickname_, {error_}};
    }
    return std::nullopt;
}

void LanInternetPlay::press(bool cross) {
    switch (mode_) {
    case Mode::Closed: return;
    case Mode::Confirm:
        if (!cross) {
            mode_ = Mode::Closed;
        } else if (connector_.start(nickname_)) {
            mode_ = Mode::Connecting;
        } else {
            mode_ = Mode::Failed;
            error_ = "The previous internet session is still closing. Try again in a moment.";
        }
        return;
    case Mode::Connecting:
        if (cross) return;
        connector_.cancel();
        mode_ = Mode::Closed;
        return;
    case Mode::Failed: mode_ = Mode::Closed; return;
    }
}

std::optional<InternetReady> LanInternetPlay::poll() {
    const PsnConnectSnapshot now = connector_.snapshot();
    if (now.stage == PsnConnectStage::Ready) {
        std::shared_ptr<PsnLink> link = connector_.take_link();
        if (!link) return std::nullopt;  // the worker is about to finish
        if (mode_ != Mode::Connecting) {  // canceled just as it got ready
            connector_.discard(std::move(link));
            return std::nullopt;
        }
        mode_ = Mode::Closed;
        return InternetReady{mac_, std::move(link)};
    }
    if (mode_ == Mode::Connecting && now.stage == PsnConnectStage::Failed) {
        mode_ = Mode::Failed;
        error_ = psn_error_text(now.error, nickname_);
    }
    return std::nullopt;
}

void LanInternetPlay::discard(std::shared_ptr<PsnLink> link) { connector_.discard(std::move(link)); }

} // namespace lanplay
