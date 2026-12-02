// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_account.hpp"

#include "app_log.hpp"
#include "http_trace_quiet.hpp"

#include <nlohmann/json.hpp>

#include <ctime>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace lanplay {
namespace {

using cloudplay::PsnExchangeError;
using nlohmann::json;

std::string_view trim_ascii(std::string_view text) {
    constexpr std::string_view kSpace = " \t\r\n\v\f";
    const size_t first = text.find_first_not_of(kSpace);
    if (first == std::string_view::npos) return {};
    return text.substr(first, text.find_last_not_of(kSpace) - first + 1);
}

Validated<SigninRequest> fail(ValidationError error) {
    Validated<SigninRequest> result;
    result.error = std::move(error);
    return result;
}

void wipe_tokens(PsnTokens &tokens) {
    cloudplay::wipe_secret(tokens.refresh_token);
    cloudplay::wipe_secret(tokens.access_token);
    cloudplay::wipe_secret(tokens.account_id);
    tokens.access_expiry.clear();
}

std::optional<PsnAccountId> account_of(const PsnTokenStore &store) {
    if (!store.ready()) return std::nullopt;
    std::optional<PsnTokens> tokens = store.tokens();
    if (!tokens) return std::nullopt;
    std::optional<PsnAccountId> id = decode_psn_account_id(tokens->account_id);
    wipe_tokens(*tokens);
    return id;
}

} // namespace

Validated<SigninRequest> parse_signin_request(std::string_view body) {
    if (auto error = check_setup_body(body)) return fail(std::move(*error));
    json document = json::parse(body.begin(), body.end(), nullptr, false);
    if (!document.is_object())
        return fail({"invalid_json", "The request is not valid JSON.", 400});
    SigninRequest request;
    const auto redirect = document.find("redirect_url");
    if (redirect != document.end() && redirect->is_string()) {
        std::string &text = redirect->get_ref<std::string &>();
        request.redirect_url = trim_ascii(text);
        cloudplay::wipe_secret(text);
    }
    if (!cloudplay::valid_psn_redirect(request.redirect_url)) {
        cloudplay::wipe_secret(request.redirect_url);
        return fail({"invalid_redirect",
                     "Paste the whole address of the page that says \"redirect\" after signing in. "
                     "It starts with https://remoteplay.dl.playstation.net/remoteplay/redirect and "
                     "contains code=.",
                     400});
    }
    Validated<SigninRequest> result;
    result.value = std::move(request);
    return result;
}

std::string psn_login_url() {
    // chiaki-ng's PSNAuth::LOGIN_URL with its spaces and reserved characters escaped.
    return std::string("https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?"
                       "service_entity=urn%3Aservice-entity%3Apsn&response_type=code&client_id=") +
           cloudplay::kPsnClientId +
           "&redirect_uri=https%3A%2F%2Fremoteplay.dl.playstation.net%2Fremoteplay%2Fredirect"
           "&scope=psn%3Aclientapp%20referenceDataService%3AcountryConfig.read%20"
           "pushNotification%3AwebSocket.desktop.connect%20"
           "sessionManager%3AremotePlaySession.system.update"
           "&request_locale=en_US&ui=pr&service_logo=ps&layout_type=popup&smcid=remoteplay"
           "&prompt=always&PlatformPrivacyWs1=minimal";
}

const char *signin_state_name(SigninState state) {
    switch (state) {
    case SigninState::Idle: return "idle";
    case SigninState::Running: return "running";
    case SigninState::Done: return "done";
    case SigninState::Failed: return "failed";
    }
    return "idle";
}

std::string account_status_json(const AccountStatus &status) {
    return json{{"state", signin_state_name(status.state)},
                {"message", status.message},
                {"attempt", status.attempt},
                {"enabled", status.enabled},
                {"signed_in", status.signed_in}}
        .dump() + "\n";
}

std::string describe_signin_failure(PsnExchangeError error) {
    switch (error) {
    case PsnExchangeError::DnsBlocked:
        return "The PS5 could not look up Sony's sign-in server: its DNS blocks Sony, and the "
               "lookup over DNS-over-HTTPS (1.1.1.1, 8.8.8.8) failed too. Check that the PS5 is "
               "online, then try again.";
    case PsnExchangeError::Unreachable:
        return "The PS5 could not connect to Sony's sign-in server. Check that it is online, then "
               "try again.";
    case PsnExchangeError::Rejected:
        return "Sony did not accept this sign-in. The address works only once and for a few "
               "minutes: sign in again and paste the new one.";
    case PsnExchangeError::BadRedirect:
        return "That address has no sign-in code. Sign in again and paste the whole address.";
    case PsnExchangeError::None:
    case PsnExchangeError::BadResponse:
        break;
    }
    return "Sony's sign-in server sent an unexpected answer. Try again later.";
}

PsnSettingText psn_setting_text(const AccountStatus &status) {
    PsnSettingText text;
    text.play = status.enabled ? "On" : "Off";
    if (!status.enabled) {
        text.signin = "Off";
        text.signin_hint = "Turn on Play over PSN first";
    } else if (status.state == SigninState::Running) {
        text.signin = "Signing in\xE2\x80\xA6";
        text.signin_hint = "On the phone page";
    } else if (status.signed_in) {
        text.signin = "Signed in";
        text.signin_hint = "X to sign out";
    } else {
        text.signin = "Not signed in";
        text.signin_hint = "X shows the phone page";
    }
    return text;
}

AccountExchange exchange_account(const std::string &redirect_url, const cloudplay::PsnHttpFn &http,
                                 int64_t now) {
    cloudplay::PsnAccountTokens tokens;
    std::string error;  // the cloud setup's wording; describe_signin_failure() is used here
    AccountExchange result;
    result.error = cloudplay::exchange_psn_code(
        redirect_url, http, [](const char *) {}, tokens, error);
    if (result.error == PsnExchangeError::None) {
        PsnTokens kept{std::move(tokens.refresh_token), std::move(tokens.access_token),
                       psn_access_expiry(now, tokens.expires_in), std::move(tokens.account_id)};
        if (valid_psn_tokens(kept) && decode_psn_account_id(kept.account_id)) {
            result.tokens = std::move(kept);
        } else {
            wipe_tokens(kept);
            result.error = PsnExchangeError::BadResponse;
        }
    }
    cloudplay::wipe_secret(tokens.access_token);
    cloudplay::wipe_secret(tokens.refresh_token);
    cloudplay::wipe_secret(tokens.account_id);
    return result;
}

#if CLOUDPLAY_PS5
AccountExchange ps5_account_exchange(const std::string &redirect_url) {
    const cloudplay::HttpTraceQuiet quiet;
    return exchange_account(redirect_url, cloudplay::psn_https_transport,
                            static_cast<int64_t>(std::time(nullptr)));
}
#endif

struct LanAccount::Impl {
    std::shared_ptr<PsnTokenStore> store;
    AccountExchangeFn exchange;
    std::thread worker;  // UI thread only
    mutable std::mutex mutex;
    SigninState state = SigninState::Idle;
    std::string message;
    unsigned attempt = 0;
    uint64_t switched_off = 0;  // counts switch-offs: a sign-in from before one is dropped

    void finish(uint64_t started_at, AccountExchange result) {
        const bool ok = result.error == PsnExchangeError::None && result.tokens &&
                        decode_psn_account_id(result.tokens->account_id).has_value();
        bool switched = false;
        {
            std::lock_guard<std::mutex> lock(mutex);
            switched = switched_off != started_at;
        }
        bool saved = false;
        if (ok && !switched)  // also refused by the store when PSN play is off
            saved = store->set_tokens(result.tokens->refresh_token, result.tokens->access_token,
                                      result.tokens->access_expiry, result.tokens->account_id);
        if (result.tokens) wipe_tokens(*result.tokens);
        const bool off = !store->opted_in();
        std::lock_guard<std::mutex> lock(mutex);
        state = saved ? SigninState::Done : SigninState::Failed;
        if (saved) {
            message = "Signed in. The PS5 keeps this sign-in until you sign out or turn Play over "
                      "PSN off.";
        } else if (ok && (switched || off)) {
            message = "Play over PSN was turned off on the PS5, so the sign-in was not kept.";
        } else if (ok) {
            message = "Signed in, but the PS5 could not save the sign-in. Try again.";
        } else {
            message = describe_signin_failure(result.error == PsnExchangeError::None
                                                  ? PsnExchangeError::BadResponse
                                                  : result.error);
        }
        if (saved) cloudplay::app_log("lan", "account_signin_ok");
        else cloudplay::app_log("lan", "account_signin_failed",
                                ok ? -1 : static_cast<int>(result.error));
    }
};

LanAccount::LanAccount(std::shared_ptr<PsnTokenStore> store, AccountExchangeFn exchange)
    : impl_(std::make_unique<Impl>()) {
    impl_->store = std::move(store);
    impl_->exchange = std::move(exchange);
}

LanAccount::~LanAccount() {
    if (impl_->worker.joinable()) impl_->worker.join();
}

SigninStart LanAccount::start(SigninRequest request) {
    if (!impl_->store->opted_in()) {
        cloudplay::wipe_secret(request.redirect_url);
        return SigninStart::Off;
    }
    uint64_t started_at = 0;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->state == SigninState::Running) {
            cloudplay::wipe_secret(request.redirect_url);
            return SigninStart::Busy;
        }
        impl_->state = SigninState::Running;
        impl_->message = "The PS5 is signing in to PSN\xE2\x80\xA6";
        ++impl_->attempt;
        started_at = impl_->switched_off;
    }
    if (impl_->worker.joinable()) impl_->worker.join();  // already finished
    cloudplay::app_log("lan", "account_signin_start");
    try {
        impl_->worker = std::thread([this, started_at, request = std::move(request)]() mutable {
            AccountExchange result;
            try {
                result = impl_->exchange(request.redirect_url);
            } catch (...) {  // e.g. out of memory: a failed sign-in, not a stuck one
                result = AccountExchange{};
                result.error = PsnExchangeError::BadResponse;
            }
            cloudplay::wipe_secret(request.redirect_url);
            impl_->finish(started_at, std::move(result));
        });
    } catch (const std::system_error &) {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->state = SigninState::Failed;
        impl_->message = "The sign-in could not start on this PS5. Restart LanPlay.";
        return SigninStart::Failed;
    }
    return SigninStart::Started;
}

bool LanAccount::sign_out() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->state == SigninState::Running) return false;
    const bool was_signed_in = impl_->store->ready();
    if (!impl_->store->sign_out()) return false;
    impl_->state = SigninState::Idle;
    impl_->message.clear();
    if (was_signed_in) cloudplay::app_log("lan", "account_signed_out");
    return true;
}

bool LanAccount::set_enabled(bool enabled) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (!enabled) ++impl_->switched_off;
        if (impl_->state != SigninState::Running) {
            impl_->state = SigninState::Idle;
            impl_->message.clear();
        }
    }
    const bool ok = impl_->store->set_opt_in(enabled);
    cloudplay::app_log_text("lan", "psn_play",
                            std::string(" on=") + (enabled ? "1" : "0") + " saved=" + (ok ? "1" : "0"));
    return ok;
}

AccountStatus LanAccount::status() const {
    AccountStatus status;
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        status.state = impl_->state;
        status.message = impl_->message;
        status.attempt = impl_->attempt;
    }
    status.enabled = impl_->store->opted_in();
    status.signed_in = status.enabled && account_of(*impl_->store).has_value();
    return status;
}

std::optional<PsnAccountId> LanAccount::account() const { return account_of(*impl_->store); }

} // namespace lanplay
