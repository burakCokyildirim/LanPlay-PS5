// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_regist.hpp"
#include "lan_console_target.hpp"

#include <nlohmann/json.hpp>

#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace lanplay {
namespace {

// RP-Application-Reason values (chiaki/session.h).
constexpr uint32_t kReasonRegistFailed = 0x80108b09;  // "probably invalid PIN"
constexpr uint32_t kReasonInvalidPsnId = 0x80108b02;
constexpr uint32_t kReasonInUse = 0x80108b10;

// Prefixes of the bundled regist.c log lines (third_party/chiaki-cloud/lib/src/regist.c).
constexpr std::string_view kSearchAnswered = "Regist received search response";
constexpr std::string_view kSearchRecvFailed = "Regist failed to receive search response: ";
// Upstream chiaki-ng adds this hint after a refused search; matched too in
// case the bundled library is updated.
constexpr std::string_view kUpstreamRefusedHint = "refused the registration search";
constexpr std::string_view kConnected = "Regist connected to ";
constexpr std::string_view kHttpCode = "Regist received HTTP code ";
constexpr std::string_view kAppReason = "Reported Application Reason: ";
constexpr std::string_view kNoResponse[] = {
    "Regist failed to receive response HTTP header",
    "Regist timed out receiving response content",
    "Regist failed to receive response content",
};
constexpr std::string_view kBadResponse[] = {
    "Regist failed to pare response HTTP header",  // sic, upstream typo
    "Regist failed to parse response",
    "Regist response is missing",
    "Regist response does not contain",
    "Regist response content too big",
};
constexpr std::string_view kInternal[] = {
    "Regist failed to generate random ambassador",
    "Regist failed to format",
};

bool starts_with(std::string_view text, std::string_view prefix) {
    return text.substr(0, prefix.size()) == prefix;
}

template <size_t N>
bool starts_with_any(std::string_view text, const std::string_view (&prefixes)[N]) {
    for (const std::string_view prefix : prefixes)
        if (starts_with(text, prefix)) return true;
    return false;
}

std::string hex32(uint32_t value) {
    char text[16];
    std::snprintf(text, sizeof(text), "0x%08x", static_cast<unsigned>(value));
    return text;
}

} // namespace

const char *regist_state_name(RegistState state) {
    switch (state) {
    case RegistState::Idle: return "idle";
    case RegistState::Running: return "running";
    case RegistState::Saving: return "saving";
    case RegistState::Done: return "done";
    case RegistState::Failed: return "failed";
    case RegistState::Canceled: return "canceled";
    }
    return "idle";
}

std::string regist_status_json(const RegistStatus &status) {
    const nlohmann::json body{{"state", regist_state_name(status.state)},
                              {"message", status.message},
                              {"attempt", status.attempt}};
    return body.dump(-1, ' ', false, nlohmann::json::error_handler_t::replace) + "\n";
}

RegistLogScanner::RegistLogScanner()
    : refused_line_(std::string(kSearchRecvFailed) + std::strerror(ECONNREFUSED)) {}

void RegistLogScanner::reset() {
    search_answered_ = false;
    search_refused_ = false;
    request_connected_ = false;
    no_response_ = false;
    bad_response_ = false;
    internal_ = false;
    http_code_ = 0;
    app_reason_ = 0;
}

void RegistLogScanner::feed(std::string_view message) {
    while (!message.empty() && (message.back() == '\n' || message.back() == '\r'))
        message.remove_suffix(1);
    if (starts_with(message, kSearchAnswered)) {
        search_answered_ = true;
    } else if (message == refused_line_ ||
               message.find(kUpstreamRefusedHint) != std::string_view::npos) {
        search_refused_ = true;
    } else if (starts_with(message, kConnected)) {
        request_connected_ = true;
    } else if (starts_with(message, kHttpCode)) {
        const std::string value(message.substr(kHttpCode.size()));
        http_code_ = static_cast<int>(std::strtol(value.c_str(), nullptr, 10));
    } else if (starts_with(message, kAppReason)) {
        const std::string value(message.substr(kAppReason.size()));
        app_reason_ = static_cast<uint32_t>(std::strtoul(value.c_str(), nullptr, 16));
    } else if (starts_with_any(message, kNoResponse)) {
        no_response_ = true;
    } else if (starts_with_any(message, kBadResponse)) {
        bad_response_ = true;
    } else if (starts_with_any(message, kInternal)) {
        internal_ = true;
    }
}

RegistFailure RegistLogScanner::failure() const {
    RegistFailure result;
    result.http_code = http_code_;
    result.app_reason = app_reason_;
    if (app_reason_ == kReasonRegistFailed) result.error = RegistError::WrongPin;
    else if (app_reason_ == kReasonInvalidPsnId) result.error = RegistError::AccountRejected;
    else if (app_reason_ == kReasonInUse) result.error = RegistError::ConsoleBusy;
    else if (http_code_ != 0 || app_reason_ != 0) result.error = RegistError::Rejected;
    else if (search_refused_) result.error = RegistError::LinkScreenClosed;
    else if (bad_response_) result.error = RegistError::BadResponse;
    else if (no_response_) result.error = RegistError::NoResponse;
    else if (internal_) result.error = RegistError::Internal;
    else if (request_connected_ || search_answered_) result.error = RegistError::NoResponse;
    else result.error = RegistError::Unreachable;
    return result;
}

std::string describe_regist_failure(const RegistFailure &failure, std::string_view host) {
    switch (failure.error) {
    case RegistError::None:
        return "Registration finished.";
    case RegistError::WrongPin:
        return "Wrong or expired PIN. Enter the 8-digit code the console's Link Device screen "
               "shows right now.";
    case RegistError::LinkScreenClosed:
        return "The console refused registration. On that console open Settings > System > "
               "Remote Play > Link Device, keep the screen open and use the PIN it shows.";
    case RegistError::Unreachable:
        return "No answer from " + std::string(host) +
               ". Check the address, make sure the console is on (not in rest mode) and on the "
               "same network, and keep its Link Device screen open.";
    case RegistError::NoResponse:
        return "The console stopped answering during registration. Keep the Link Device screen "
               "open and try again.";
    case RegistError::AccountRejected:
        return "The console did not accept this PSN account ID. Use the account ID of the PSN "
               "user who is signed in on that console.";
    case RegistError::ConsoleBusy:
        return "The console is busy with another Remote Play session. End it and try again.";
    case RegistError::Rejected: {
        std::string message = "The console rejected the registration";
        if (failure.http_code != 0) message += " (HTTP " + std::to_string(failure.http_code);
        if (failure.app_reason != 0)
            message += std::string(failure.http_code != 0 ? ", " : " (") + "reason " +
                       hex32(failure.app_reason);
        if (failure.http_code != 0 || failure.app_reason != 0) message += ")";
        return message + ". Reopen the Link Device screen and try again with its new PIN.";
    }
    case RegistError::BadResponse:
        return "The console sent an unexpected answer. Try again with a new PIN.";
    case RegistError::AlreadyRegistered:
        return "This console is already registered. Remove it from Consoles first to register "
               "it again.";
    case RegistError::Internal:
        return "Registration could not start on this PS5. Restart LanPlay and try again.";
    }
    return "Registration failed.";
}

std::string already_registered_message(const LanHost &existing) {
    const std::string name = existing.nickname.empty() ? existing.host : existing.nickname;
    return name + " (" + existing.host +
           ") is already registered. Remove it from Consoles first to register it again.";
}

} // namespace lanplay

#if CLOUDPLAY_PS5
#include "app_log.hpp"

#include <chiaki/regist.h>

#include <algorithm>
#include <cstddef>
#include <mutex>
#include <utility>

namespace lanplay {
namespace {

using cloudplay::app_log;
using cloudplay::app_log_text;

static_assert(kRegistTargetPs5 == CHIAKI_TARGET_PS5_1);
static_assert(kRegistTargetPs4_10 == CHIAKI_TARGET_PS4_10);
static_assert(kRegistTargetPs4_9 == CHIAKI_TARGET_PS4_9);
static_assert(kRegistTargetPs4_8 == CHIAKI_TARGET_PS4_8);
static_assert(kTargetUnknown == CHIAKI_TARGET_PS4_UNKNOWN);
static_assert(kPsnAccountIdSize == CHIAKI_PSN_ACCOUNT_ID_SIZE);
static_assert(kLanKeySize == CHIAKI_SESSION_AUTH_SIZE);
static_assert(sizeof(ChiakiRegisteredHost{}.rp_key) == kLanKeySize);
static_assert(sizeof(ChiakiRegisteredHost{}.server_mac) == sizeof(MacAddress));

// libchiaki is compiled with CHIAKI_PS5, app code is not, so ChiakiStopPipe
// (the last member of ChiakiRegist) is 20 bytes in the library and 8 here.
// The regist object therefore lives in oversized opaque storage, and app code
// only passes its address to chiaki_regist_* and never reads a field.
constexpr size_t kRegistAbiSlack = 64;

void secure_wipe(void *data, size_t size) {
    volatile unsigned char *bytes = static_cast<volatile unsigned char *>(data);
    for (size_t i = 0; i < size; ++i) bytes[i] = 0;
}

void wipe_keys(LanHost &host) {
    secure_wipe(host.regist_key.data(), host.regist_key.size());
    secure_wipe(host.morning.data(), host.morning.size());
}

// chiaki at INFO and above logs no PIN, account ID or key material in
// regist.c; VERBOSE would hexdump the decrypted response, so it stays off.
// Only warnings and errors are copied into debug.log.
void forward_chiaki_line(ChiakiLogLevel level, std::string_view message) {
    if (level != CHIAKI_LOG_ERROR && level != CHIAKI_LOG_WARNING) return;
    std::string safe(message.substr(0, 400));
    for (char &ch : safe)
        if (static_cast<unsigned char>(ch) < 0x20) ch = ' ';
    app_log_text("chiaki", level == CHIAKI_LOG_ERROR ? "error" : "warning", " message=" + safe);
}

} // namespace

struct LanRegistWorker::Impl {
    // Guards everything below except `log`, `storage` and `started`, which only
    // the UI thread touches between start() and the join in poll().
    mutable std::mutex mutex;
    RegistStatus status;
    RegistLogScanner scanner;
    std::optional<LanHost> result;
    std::string address;
    std::string nickname;
    bool finished = false;
    // Set instead of a failure when the next target is to be tried (poll()).
    bool try_next = false;
    bool more_targets = false;
    RegistFailure first_failure;

    // UI thread only. The request holds the PIN until no target is left.
    RegistRequest request{};
    std::vector<uint32_t> targets;  // still to try, in order

    bool started = false;
    ChiakiLog log{};
    alignas(std::max_align_t) unsigned char storage[sizeof(ChiakiRegist) + kRegistAbiSlack]{};

    ChiakiRegist *regist() { return reinterpret_cast<ChiakiRegist *>(storage); }

    void set_status(RegistState state, std::string message) {
        std::lock_guard<std::mutex> lock(mutex);
        status.state = state;
        status.message = std::move(message);
    }

    void join() {
        if (!started) return;
        chiaki_regist_fini(regist());
        secure_wipe(storage, sizeof(storage));
        started = false;
    }

    void forget_request() {
        secure_wipe(request.psn_account_id.data(), request.psn_account_id.size());
        secure_wipe(&request.pin, sizeof(request.pin));
        targets.clear();
    }

    bool launch_next_target();

    static void log_cb(ChiakiLogLevel level, const char *message, void *user) {
        auto *self = static_cast<Impl *>(user);
        const std::string_view text = message ? message : "";
        {
            std::lock_guard<std::mutex> lock(self->mutex);
            self->scanner.feed(text);
        }
        forward_chiaki_line(level, text);
    }

    static LanHost host_from(ChiakiRegisteredHost &registered, const std::string &address) {
        LanHost host;
        host.nickname.assign(registered.server_nickname,
                             strnlen(registered.server_nickname, sizeof(registered.server_nickname)));
        if (host.nickname.size() > kNicknameMaxBytes) host.nickname.resize(kNicknameMaxBytes);
        std::memcpy(host.mac.data(), registered.server_mac, host.mac.size());
        std::memcpy(host.regist_key.data(), registered.rp_regist_key, host.regist_key.size());
        std::memcpy(host.morning.data(), registered.rp_key, host.morning.size());
        host.target = static_cast<uint32_t>(registered.target);
        host.ps5 = host.target >= kPs5TargetMin;
        host.host = address;
        // The library does not use the event after the callback returns.
        secure_wipe(registered.rp_regist_key, sizeof(registered.rp_regist_key));
        secure_wipe(registered.rp_key, sizeof(registered.rp_key));
        return host;
    }

    // Runs once on chiaki's regist thread; logs after releasing the mutex so
    // status() never waits for a debug.log write.
    static void regist_cb(ChiakiRegistEvent *event, void *user) {
        auto *self = static_cast<Impl *>(user);
        RegistFailure failure;
        bool succeeded = false;
        bool canceled = false;
        bool next = false;
        {
            std::lock_guard<std::mutex> lock(self->mutex);
            self->finished = true;
            if (event->type == CHIAKI_REGIST_EVENT_TYPE_FINISHED_SUCCESS &&
                event->registered_host) {
                LanHost host = host_from(*event->registered_host, self->address);
                self->nickname = host.nickname.empty() ? host.host : host.nickname;
                self->result = host;
                wipe_keys(host);
                self->status.state = RegistState::Saving;
                self->status.message = "Registered " + self->nickname + ". Saving...";
                succeeded = true;
            } else if (event->type == CHIAKI_REGIST_EVENT_TYPE_FINISHED_CANCELED) {
                self->status.state = RegistState::Canceled;
                self->status.message = "Registration canceled.";
                canceled = true;
            } else if (failure = self->scanner.failure();
                       self->more_targets && regist_may_try_next_target(failure.error)) {
                self->first_failure = failure;
                self->try_next = true;
                next = true;
            } else {
                // A silent second attempt says less than why the first failed.
                if (failure.error == RegistError::Unreachable &&
                    self->first_failure.error != RegistError::None)
                    failure = self->first_failure;
                self->status.state = RegistState::Failed;
                self->status.message = describe_regist_failure(failure, self->address);
            }
        }
        if (succeeded) {
            app_log("lan", "regist_ok");
        } else if (canceled) {
            app_log("lan", "regist_canceled");
        } else if (next) {
            app_log("lan", "regist_no_search_answer", static_cast<int>(failure.error));
        } else {
            app_log("lan", "regist_failed", static_cast<int>(failure.error));
            if (failure.http_code != 0 || failure.app_reason != 0)
                app_log_text("lan", "regist_rejected",
                             " http=" + std::to_string(failure.http_code) +
                                 " reason=" + hex32(failure.app_reason));
        }
    }
};

LanRegistWorker::LanRegistWorker() : impl_(std::make_unique<Impl>()) {}

LanRegistWorker::~LanRegistWorker() {
    cancel();
    impl_->join();
    impl_->forget_request();
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->result) wipe_keys(*impl_->result);
}

RegistStart LanRegistWorker::start(const RegistRequest &request,
                                   const std::vector<LanHost> &known,
                                   const std::vector<DiscoveredConsole> &discovered) {
    Impl &d = *impl_;
    if (busy()) return RegistStart::Busy;
    d.join();
    if (const LanHost *existing = find_host_by_address(known, request.host)) {
        d.set_status(RegistState::Failed, already_registered_message(*existing));
        app_log("lan", "regist_already_registered");
        return RegistStart::AlreadyRegistered;
    }
    if (known.size() >= kLanHostsMaxCount) {
        d.set_status(RegistState::Failed,
                     "LanPlay can keep at most 32 consoles. Remove one before adding another.");
        app_log("lan", "regist_hosts_full");
        return RegistStart::Full;
    }
    std::vector<uint32_t> targets = regist_targets(request.host, discovered);
    if (targets.empty()) {
        d.set_status(RegistState::Failed, "This PS4 runs system software older than 7.00, which "
                                          "LanPlay cannot register. Update the PS4 first.");
        app_log("lan", "regist_ps4_too_old");
        return RegistStart::Failed;
    }
    {
        std::lock_guard<std::mutex> lock(d.mutex);
        d.result.reset();
        d.first_failure = {};
        d.address = request.host;
        d.nickname.clear();
        d.status.state = RegistState::Running;
        d.status.message = "Registering with " + request.host + "... Keep the Link Device screen open.";
        ++d.status.attempt;
    }
    d.request = request;
    d.targets = std::move(targets);
    if (d.launch_next_target()) return RegistStart::Started;
    return RegistStart::Failed;
}

// Starts the next attempt. On failure the status is Failed and the request is gone.
bool LanRegistWorker::Impl::launch_next_target() {
    Impl &d = *this;
    const uint32_t target = targets.front();
    targets.erase(targets.begin());
    {
        std::lock_guard<std::mutex> lock(mutex);
        scanner.reset();
        finished = false;
        try_next = false;
        more_targets = !targets.empty();
    }
    ChiakiRegistInfo info{};
    info.target = static_cast<ChiakiTarget>(target);
    info.host = request.host.c_str();  // copied by chiaki_regist_start
    info.broadcast = false;
    info.psn_online_id = nullptr;
    std::memcpy(info.psn_account_id, request.psn_account_id.data(), sizeof(info.psn_account_id));
    info.pin = request.pin;
    info.console_pin = 0;
    info.holepunch_info = nullptr;
    info.rudp = nullptr;
    chiaki_log_init(&d.log, CHIAKI_LOG_INFO | CHIAKI_LOG_WARNING | CHIAKI_LOG_ERROR, Impl::log_cb,
                    &d);
    secure_wipe(d.storage, sizeof(d.storage));
    app_log("lan", "regist_start");
    app_log("lan", "regist_target", static_cast<int>(target));
    const ChiakiErrorCode error = chiaki_regist_start(d.regist(), &d.log, &info, Impl::regist_cb, &d);
    secure_wipe(&info.psn_account_id, sizeof(info.psn_account_id));
    secure_wipe(&info.pin, sizeof(info.pin));
    if (error != CHIAKI_ERR_SUCCESS) {
        // chiaki copied the PIN and account ID into the regist object first.
        secure_wipe(d.storage, sizeof(d.storage));
        app_log("lan", "regist_start_failed", static_cast<int>(error));
        RegistFailure failure;
        failure.error = RegistError::Internal;
        d.set_status(RegistState::Failed, describe_regist_failure(failure, request.host));
        d.forget_request();
        return false;
    }
    d.started = true;
    if (targets.empty()) forget_request();  // chiaki has its own copy
    return true;
}

void LanRegistWorker::cancel() {
    Impl &d = *impl_;
    if (!d.started) return;
    bool finished = false;
    {
        std::lock_guard<std::mutex> lock(d.mutex);
        finished = d.finished;
    }
    if (!finished) chiaki_regist_stop(d.regist());
}

std::optional<LanHost> LanRegistWorker::poll() {
    Impl &d = *impl_;
    bool finished = false;
    {
        std::lock_guard<std::mutex> lock(d.mutex);
        finished = d.finished;
    }
    if (finished) {
        d.join();
        bool next = false;
        {
            std::lock_guard<std::mutex> lock(d.mutex);
            next = std::exchange(d.try_next, false);
        }
        if (next)
            (void)d.launch_next_target();
        else
            d.forget_request();
    }
    std::lock_guard<std::mutex> lock(d.mutex);
    if (!d.result) return std::nullopt;
    std::optional<LanHost> out = std::move(d.result);
    wipe_keys(*d.result);  // moved-from arrays still hold a copy
    d.result.reset();
    return out;
}

void LanRegistWorker::report_saved(bool saved, bool replaced_existing) {
    Impl &d = *impl_;
    std::lock_guard<std::mutex> lock(d.mutex);
    if (d.status.state != RegistState::Saving) return;
    if (!saved) {
        d.status.state = RegistState::Failed;
        d.status.message =
            "Registered " + d.nickname + ", but saving it failed. Register it again with a new PIN.";
        app_log("lan", "regist_save_failed");
        return;
    }
    d.status.state = RegistState::Done;
    d.status.message = replaced_existing
                           ? "Console updated: " + d.nickname +
                                 " (it was already registered; new keys saved)."
                           : "Console added: " + d.nickname;
    app_log("lan", "regist_saved", replaced_existing ? 1 : 0);
}

RegistStatus LanRegistWorker::status() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->status;
}

bool LanRegistWorker::busy() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->status.state == RegistState::Running ||
           impl_->status.state == RegistState::Saving;
}

} // namespace lanplay
#endif
