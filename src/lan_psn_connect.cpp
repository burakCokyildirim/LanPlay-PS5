// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_psn_connect.hpp"

#include "app_log.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <mutex>
#include <thread>
#include <utility>

namespace lanplay {
namespace {

using cloudplay::app_log;
using cloudplay::app_log_text;

constexpr int kListDevicesTries = 2;
constexpr auto kShutdownWait = std::chrono::seconds(5);

PsnConnectError error_of(PsnAuthStatus status) {
    switch (status) {
    case PsnAuthStatus::Ok: return PsnConnectError::None;
    case PsnAuthStatus::NotSignedIn: return PsnConnectError::NotSignedIn;
    case PsnAuthStatus::Rejected: return PsnConnectError::SignInRejected;
    case PsnAuthStatus::Network:
    case PsnAuthStatus::BadReply: break;
    }
    return PsnConnectError::Network;
}

PsnConnectError error_of(PsnStep step) {
    switch (step) {
    case PsnStep::Ok: return PsnConnectError::None;
    case PsnStep::NoAnswer: return PsnConnectError::ConsoleNoAnswer;
    case PsnStep::Unreachable: return PsnConnectError::Unreachable;
    case PsnStep::Network: return PsnConnectError::Network;
    case PsnStep::Canceled:
    case PsnStep::Refused:
    case PsnStep::Failed: break;
    }
    return PsnConnectError::SessionFailed;
}

std::array<uint8_t, kPsnLinkAccountSize> decode_account(const std::string &text, bool &ok) {
    std::array<uint8_t, kPsnLinkAccountSize> account{};
    const auto bytes = psn_base64_decode(text);
    ok = bytes && bytes->size() == account.size();
    if (ok) std::copy(bytes->begin(), bytes->end(), account.begin());
    return account;
}

} // namespace

// Shared with the worker thread, which may outlive the connector at app exit.
struct PsnConnector::State {
    State(std::shared_ptr<PsnTokenStore> token_store, std::shared_ptr<PsnBackend> network)
        : store(std::move(token_store)), backend(std::move(network)) {}

    std::shared_ptr<PsnTokenStore> store;
    std::shared_ptr<PsnBackend> backend;
    mutable std::mutex mutex;
    std::condition_variable finished;
    PsnConnectSnapshot current;
    bool running = false;
    bool canceled = false;
    std::shared_ptr<PsnLink> link;  // open attempt, or the result when Ready
    std::thread worker;

    bool is_canceled() const {
        std::lock_guard<std::mutex> lock(mutex);
        return canceled;
    }

    // False when the attempt was canceled before this stage.
    bool enter(PsnConnectStage stage) {
        std::lock_guard<std::mutex> lock(mutex);
        if (canceled) return false;
        current = {stage, PsnConnectError::None};
        app_log("lan", "internet_stage", static_cast<int>(stage));
        return true;
    }

    void run(const std::string &nickname);
    PsnConnectError attempt(const std::string &nickname);
    PsnConnectError find_console(const std::string &access_token, const std::string &nickname,
                                 PsnDevice &device);
    PsnConnectError connect(PsnLink &session, const PsnDevice &device);
};

PsnMatch match_psn_device(const std::vector<PsnDevice> &devices, const std::string &nickname) {
    const std::string name = nickname.substr(0, kPsnDeviceNameSize);
    PsnMatch match;
    size_t found = 0;
    for (const PsnDevice &device : devices) {
        if (name.empty() || device.name != name) continue;
        ++found;
        match.device = device;
    }
    if (found == 0) match.error = PsnConnectError::ConsoleNotFound;
    else if (found > 1) match.error = PsnConnectError::ConsoleAmbiguous;
    else if (!match.device.remote_play_enabled) match.error = PsnConnectError::RemotePlayDisabled;
    return match;
}

const char *psn_stage_text(PsnConnectStage stage) {
    switch (stage) {
    case PsnConnectStage::SigningIn: return "Signing in to PlayStation Network\xE2\x80\xA6";
    case PsnConnectStage::FindingConsole: return "Looking for the console\xE2\x80\xA6";
    case PsnConnectStage::CheckingNetwork: return "Checking your router\xE2\x80\xA6";
    case PsnConnectStage::CreatingSession: return "Creating the session\xE2\x80\xA6";
    case PsnConnectStage::ContactingConsole: return "Contacting the console\xE2\x80\xA6";
    case PsnConnectStage::OpeningConnection: return "Opening a direct connection\xE2\x80\xA6";
    case PsnConnectStage::Ready: return "Connected. Starting the stream\xE2\x80\xA6";
    case PsnConnectStage::Canceled: return "Canceled";
    case PsnConnectStage::Idle:
    case PsnConnectStage::Failed: break;
    }
    return "";
}

std::string psn_error_text(PsnConnectError error, const std::string &console) {
    switch (error) {
    case PsnConnectError::NotSignedIn:
        return "Sign in with PSN on the phone page to play over PSN.";
    case PsnConnectError::SignInRejected:
        return "The PSN sign-in expired. Sign in again on the phone page.";
    case PsnConnectError::DnsBlocked:
        return "This PS5's DNS blocks PlayStation Network, and the lookup over DNS-over-HTTPS "
               "(1.1.1.1, 8.8.8.8) failed too. Check that the PS5 is online.";
    case PsnConnectError::Network:
        return "PlayStation Network did not answer. Check the internet connection and try again.";
    case PsnConnectError::ConsoleNotFound:
        return "No PS5 named " + console + " on this account. The name must match exactly.";
    case PsnConnectError::ConsoleAmbiguous:
        return "More than one PS5 is named " + console + ". Give them different names first.";
    case PsnConnectError::RemotePlayDisabled:
        return "Remote Play is off on " + console + ". Turn it on in its system settings.";
    case PsnConnectError::SessionFailed:
        return "PlayStation Network did not start the session. Try again in a minute.";
    case PsnConnectError::ConsoleNoAnswer:
        return console + " did not answer. It must be on, or in Rest Mode with network features on.";
    case PsnConnectError::Unreachable:
        return "No direct connection to " + console + ". A router on either side may block it: "
               "forward the console's ports and set its remote address instead.";
    case PsnConnectError::None: break;
    }
    return {};
}

const char *psn_error_name(PsnConnectError error) {
    switch (error) {
    case PsnConnectError::None: return "none";
    case PsnConnectError::NotSignedIn: return "not_signed_in";
    case PsnConnectError::SignInRejected: return "sign_in_rejected";
    case PsnConnectError::DnsBlocked: return "dns_blocked";
    case PsnConnectError::Network: return "network";
    case PsnConnectError::ConsoleNotFound: return "console_not_found";
    case PsnConnectError::ConsoleAmbiguous: return "console_ambiguous";
    case PsnConnectError::RemotePlayDisabled: return "remote_play_disabled";
    case PsnConnectError::SessionFailed: return "session_failed";
    case PsnConnectError::ConsoleNoAnswer: return "console_no_answer";
    case PsnConnectError::Unreachable: return "unreachable";
    }
    return "unknown";
}

PsnConnectError PsnConnector::State::find_console(const std::string &access_token,
                                                  const std::string &nickname,
                                                  PsnDevice &device) {
    std::vector<PsnDevice> devices;
    PsnStep step = PsnStep::Failed;
    for (int tries = 0; tries < kListDevicesTries && step != PsnStep::Ok; ++tries) {
        if (is_canceled()) return PsnConnectError::None;
        devices.clear();
        step = backend->list_devices(access_token, devices);
    }
    if (step == PsnStep::Refused) return PsnConnectError::SessionFailed;
    if (step != PsnStep::Ok) return PsnConnectError::Network;
    app_log("lan", "internet_devices", static_cast<int>(devices.size()));
    PsnMatch match = match_psn_device(devices, nickname);
    device = std::move(match.device);
    return match.error;
}

PsnConnectError PsnConnector::State::connect(PsnLink &session, const PsnDevice &device) {
    if (!enter(PsnConnectStage::CheckingNetwork)) return PsnConnectError::None;
    PsnStep step = session.discover_gateway();
    if (step != PsnStep::Ok) return error_of(step);
    if (!enter(PsnConnectStage::CreatingSession)) return PsnConnectError::None;
    step = session.create();
    // No console is involved yet: a timeout is PSN's push service.
    if (step == PsnStep::NoAnswer) step = PsnStep::Network;
    if (step != PsnStep::Ok) return error_of(step);
    if (is_canceled()) return PsnConnectError::None;
    step = session.create_offer();
    if (step != PsnStep::Ok) return PsnConnectError::Network;  // STUN or a local socket
    if (!enter(PsnConnectStage::ContactingConsole)) return PsnConnectError::None;
    step = session.start(device.uid);
    if (step != PsnStep::Ok) return error_of(step);
    if (!enter(PsnConnectStage::OpeningConnection)) return PsnConnectError::None;
    step = session.punch_control();
    if (step == PsnStep::Network) step = PsnStep::Unreachable;
    return error_of(step);
}

PsnConnectError PsnConnector::State::attempt(const std::string &nickname) {
    if (!enter(PsnConnectStage::SigningIn)) return PsnConnectError::None;
    if (!store->ready()) return PsnConnectError::NotSignedIn;
    if (!backend->psn_reachable_by_dns()) return PsnConnectError::DnsBlocked;
    if (is_canceled()) return PsnConnectError::None;
    PsnTokens tokens;
    const PsnAuthStatus auth = ensure_psn_access(
        *store, [this](const PsnHttpCall &call) { return backend->http(call); },
        static_cast<int64_t>(std::time(nullptr)), tokens);
    if (auth != PsnAuthStatus::Ok) return error_of(auth);
    bool account_ok = false;
    const auto account = decode_account(tokens.account_id, account_ok);
    if (!account_ok) return PsnConnectError::SignInRejected;

    if (!enter(PsnConnectStage::FindingConsole)) return PsnConnectError::None;
    PsnDevice device;
    const PsnConnectError found = find_console(tokens.access_token, nickname, device);
    if (found != PsnConnectError::None || is_canceled()) return found;

    std::shared_ptr<PsnLink> session = backend->open(tokens.access_token);
    if (!session) return PsnConnectError::SessionFailed;
    session->account_id = account;
    {
        std::lock_guard<std::mutex> lock(mutex);
        link = session;
    }
    return connect(*session, device);
}

void PsnConnector::State::run(const std::string &nickname) {
    const PsnConnectError error = attempt(nickname);
    std::shared_ptr<PsnLink> unused;
    PsnConnectSnapshot result;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (canceled) result.stage = PsnConnectStage::Canceled;
        else if (error != PsnConnectError::None) result = {PsnConnectStage::Failed, error};
        else result.stage = PsnConnectStage::Ready;
        // Out of reach of cancel() before it is closed.
        if (result.stage != PsnConnectStage::Ready) unused = std::move(link);
        link = result.stage == PsnConnectStage::Ready ? link : nullptr;
        // The UI shows a failure at once; running stays set until the teardown is done.
        current = result;
    }
    app_log_text("lan", "internet_result",
                 " stage=" + std::to_string(static_cast<int>(result.stage)) +
                     " error=" + psn_error_name(result.error));
    if (unused) {
        unused->close();
        app_log("lan", "internet_closed");
    }
    std::lock_guard<std::mutex> lock(mutex);
    running = false;
    finished.notify_all();
}

PsnConnector::PsnConnector(std::shared_ptr<PsnTokenStore> store,
                           std::shared_ptr<PsnBackend> backend)
    : state_(std::make_shared<State>(std::move(store), std::move(backend))) {}

PsnConnector::~PsnConnector() {
    cancel();
    std::shared_ptr<PsnLink> unused = take_link();
    if (unused) discard(std::move(unused));
    bool done = false;
    {
        std::unique_lock<std::mutex> lock(state_->mutex);
        done = state_->finished.wait_for(lock, kShutdownWait, [this] { return !state_->running; });
    }
    if (!state_->worker.joinable()) return;
    // A stuck network step must not keep the app from exiting. The thread has
    // its own reference to the state.
    if (done) state_->worker.join();
    else state_->worker.detach();
}

void PsnConnector::join_finished() {
    if (state_->worker.joinable()) state_->worker.join();
}

bool PsnConnector::start(const std::string &nickname) {
    {
        std::lock_guard<std::mutex> lock(state_->mutex);
        if (state_->running || state_->link) return false;
        state_->running = true;
        state_->canceled = false;
        state_->current = {PsnConnectStage::SigningIn, PsnConnectError::None};
    }
    join_finished();
    state_->worker = std::thread([state = state_, nickname] { state->run(nickname); });
    return true;
}

void PsnConnector::cancel() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (!state_->running) return;
    const bool interruptible = state_->current.stage == PsnConnectStage::OpeningConnection;
    if (!state_->canceled) app_log("lan", "internet_cancel", interruptible ? 1 : 0);
    state_->canceled = true;
    if (interruptible && state_->link) state_->link->cancel();
}

bool PsnConnector::busy() const {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->running;
}

PsnConnectSnapshot PsnConnector::snapshot() const {
    std::lock_guard<std::mutex> lock(state_->mutex);
    return state_->current;
}

std::shared_ptr<PsnLink> PsnConnector::take_link() {
    std::lock_guard<std::mutex> lock(state_->mutex);
    if (state_->running || state_->current.stage != PsnConnectStage::Ready) return nullptr;
    state_->current = {};
    return std::exchange(state_->link, nullptr);
}

void PsnConnector::discard(std::shared_ptr<PsnLink> link) {
    if (!link) return;
    {
        std::unique_lock<std::mutex> lock(state_->mutex);
        // Only called with a link taken from a finished attempt.
        if (state_->running) return;
        state_->running = true;
        state_->canceled = true;
    }
    join_finished();
    state_->worker = std::thread([state = state_, link = std::move(link)]() mutable {
        link->close();
        link.reset();
        app_log("lan", "internet_closed", 1);
        std::lock_guard<std::mutex> lock(state->mutex);
        state->running = false;
        state->finished.notify_all();
    });
}

} // namespace lanplay
