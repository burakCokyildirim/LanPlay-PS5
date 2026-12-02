// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_account.hpp"

#include "app_log.hpp"
#include "http_trace_quiet.hpp"
#include "storage_io.hpp"

#include <nlohmann/json.hpp>

#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace lanplay {
namespace {

using cloudplay::PsnExchangeError;
using nlohmann::json;

constexpr int kAccountVersion = 1;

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

} // namespace

std::string serialize_lan_account(const PsnAccountId &id) {
    return json{{"version", kAccountVersion},
                {"psn_account_id", cloudplay::base64_encode(id.data(), id.size())}}
        .dump();
}

std::optional<PsnAccountId> parse_lan_account(std::string_view json_text) {
    const json document = json::parse(json_text.begin(), json_text.end(), nullptr, false);
    if (!document.is_object()) return std::nullopt;
    const auto version = document.find("version");
    const auto id = document.find("psn_account_id");
    if (version == document.end() || !version->is_number_integer() ||
        version->get<int64_t>() != kAccountVersion || id == document.end() || !id->is_string())
        return std::nullopt;
    return decode_psn_account_id(id->get_ref<const std::string &>());
}

Validated<SigninRequest> parse_signin_request(std::string_view body) {
    if (auto error = check_setup_body(body)) return fail(std::move(*error));
    json document = json::parse(body.begin(), body.end(), nullptr, false);
    if (!document.is_object())
        return fail({"invalid_json", "The request is not valid JSON.", 400});
    const auto redirect = document.find("redirect_url");
    const auto remember = document.find("remember");
    if (remember != document.end() && !remember->is_boolean())
        return fail({"invalid_request", "remember must be true or false.", 400});
    SigninRequest request;
    request.remember = remember != document.end() && remember->get<bool>();
    if (redirect != document.end() && redirect->is_string()) {
        std::string &text = redirect->get_ref<std::string &>();
        request.redirect_url = trim_ascii(text);
        cloudplay::wipe_secret(text);
    }
    if (!cloudplay::valid_psn_redirect(request.redirect_url)) {
        cloudplay::wipe_secret(request.redirect_url);
        return fail({"invalid_redirect",
                     "Paste the whole address of the page that says \"redirect\" after signing in. "
                     "It starts with https://remoteplay.dl.playstation.net/ and contains code=.",
                     400});
    }
    Validated<SigninRequest> result;
    result.value = std::move(request);
    return result;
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
                {"available", status.available},
                {"remembered", status.remembered}}
        .dump() + "\n";
}

std::string describe_signin_failure(PsnExchangeError error) {
    switch (error) {
    case PsnExchangeError::DnsBlocked:
        return "This PS5 cannot look up Sony's sign-in server: its DNS blocks it, as is usual on a "
               "jailbroken PS5. You do not need to change that. Type the account ID instead.";
    case PsnExchangeError::Unreachable:
        return "This PS5 could not connect to Sony's sign-in server. Its network or DNS may block "
               "Sony. Try again, or type the account ID instead.";
    case PsnExchangeError::Rejected:
        return "Sony did not accept this sign-in. The address works only once and for a few "
               "minutes: sign in again and paste the new one.";
    case PsnExchangeError::BadRedirect:
        return "That address has no sign-in code. Sign in again and paste the whole address.";
    case PsnExchangeError::None:
    case PsnExchangeError::BadResponse:
        break;
    }
    return "Sony's sign-in server sent an unexpected answer. Try again later, or type the account "
           "ID instead.";
}

AccountExchange exchange_account(const std::string &redirect_url,
                                 const cloudplay::PsnHttpFn &http) {
    cloudplay::PsnAccountTokens tokens;
    std::string error;  // the cloud setup's wording; describe_signin_failure() is used here
    AccountExchange result;
    result.error = cloudplay::exchange_psn_code(
        redirect_url, http, [](const char *) {}, tokens, error);
    if (result.error == PsnExchangeError::None) {
        result.id = decode_psn_account_id(tokens.account_id);
        if (!result.id) result.error = PsnExchangeError::BadResponse;
    }
    cloudplay::wipe_secret(tokens.access_token);
    cloudplay::wipe_secret(tokens.refresh_token);
    cloudplay::wipe_secret(tokens.account_id);
    return result;
}

#if CLOUDPLAY_PS5 && LANPLAY_ENABLE_INTERNET
AccountExchange ps5_account_exchange(const std::string &redirect_url) {
    const cloudplay::HttpTraceQuiet quiet;
    return exchange_account(redirect_url, cloudplay::psn_https_transport);
}
#endif

struct LanAccount::Impl {
    AccountExchangeFn exchange;
    std::string path;
    std::thread worker;  // UI thread only
    mutable std::mutex mutex;
    AccountStatus status;
    std::optional<PsnAccountId> id;

    void finish(bool remember, const AccountExchange &result) {
        const bool ok = result.error == PsnExchangeError::None && result.id;
        bool saved = false;
        if (ok && remember)
            saved = cloudplay::storage_write_atomic(path, serialize_lan_account(*result.id));
        else if (ok && cloudplay::storage_exists(path))
            // The saved account is an older one: it must not come back.
            (void)cloudplay::storage_remove(path);
        {
            std::lock_guard<std::mutex> lock(mutex);
            status.state = ok ? SigninState::Done : SigninState::Failed;
            if (!ok) {
                status.message = describe_signin_failure(result.error);
            } else {
                id = result.id;
                status.available = true;
                status.remembered = saved;
                status.message =
                    saved ? "Signed in. The account ID is saved on the PS5."
                    : remember
                        ? "Signed in, but the account ID could not be saved. LanPlay keeps it until "
                          "it is closed."
                        : "Signed in. LanPlay keeps the account ID until it is closed.";
            }
        }
        if (!ok) cloudplay::app_log("lan", "account_signin_failed", static_cast<int>(result.error));
        else cloudplay::app_log("lan", "account_signin_ok", saved ? 1 : 0);
    }
};

LanAccount::LanAccount(AccountExchangeFn exchange, std::string path)
    : impl_(std::make_unique<Impl>()) {
    impl_->exchange = std::move(exchange);
    impl_->path = std::move(path);
}

LanAccount::~LanAccount() {
    if (impl_->worker.joinable()) impl_->worker.join();
}

bool LanAccount::load() {
    std::string text;
    std::optional<PsnAccountId> id;
    if (cloudplay::storage_read_file(impl_->path, kLanAccountMaxBytes, text))
        id = parse_lan_account(text);
    cloudplay::wipe_secret(text);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!id) return false;
    impl_->id = id;
    impl_->status.available = true;
    impl_->status.remembered = true;
    return true;
}

SigninStart LanAccount::start(SigninRequest request) {
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->status.state == SigninState::Running) return SigninStart::Busy;
        impl_->status.state = SigninState::Running;
        impl_->status.message = "The PS5 is asking Sony for the account ID...";
        ++impl_->status.attempt;
    }
    if (impl_->worker.joinable()) impl_->worker.join();  // already finished
    cloudplay::app_log("lan", "account_signin_start");
    try {
        impl_->worker = std::thread([this, request = std::move(request)]() mutable {
            const AccountExchange result = impl_->exchange(request.redirect_url);
            cloudplay::wipe_secret(request.redirect_url);
            impl_->finish(request.remember, result);
        });
    } catch (const std::system_error &) {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->status.state = SigninState::Failed;
        impl_->status.message = "The sign-in could not start on this PS5. Restart LanPlay.";
        return SigninStart::Failed;
    }
    return SigninStart::Started;
}

bool LanAccount::forget() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->status.state == SigninState::Running) return false;
    if (cloudplay::storage_exists(impl_->path) && !cloudplay::storage_remove(impl_->path))
        return false;
    impl_->id.reset();
    impl_->status.state = SigninState::Idle;
    impl_->status.message.clear();
    impl_->status.available = false;
    impl_->status.remembered = false;
    return true;
}

AccountStatus LanAccount::status() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->status;
}

std::optional<PsnAccountId> LanAccount::account() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    return impl_->id;
}

} // namespace lanplay
