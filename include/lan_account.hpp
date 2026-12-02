// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "lan_host_import.hpp"
#include "psn_account_exchange.hpp"

#ifndef LANPLAY_ENABLE_INTERNET
#define LANPLAY_ENABLE_INTERNET 0
#endif

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace lanplay {

// The PSN account ID used for PIN registration, kept apart from lan_hosts.json:
//
//   {"version":1,"psn_account_id":"<base64, 8 bytes>"}
//
// Only written when the user asked to remember it. Tokens are never kept.
inline constexpr const char *kLanAccountPath = "/download0/lan_account.json";
inline constexpr size_t kLanAccountMaxBytes = 4 * 1024;

std::string serialize_lan_account(const PsnAccountId &id);
std::optional<PsnAccountId> parse_lan_account(std::string_view json_text);

// A validated POST /account/signin body. Never log `redirect_url`.
struct SigninRequest {
    std::string redirect_url;
    bool remember = false;
};

// {"redirect_url":"https://remoteplay.dl.playstation.net/...","remember":false}
Validated<SigninRequest> parse_signin_request(std::string_view body);

enum class SigninState { Idle, Running, Done, Failed };
enum class SigninStart { Started, Busy, Failed };

// Never carries the account ID, only whether there is one.
struct AccountStatus {
    SigninState state = SigninState::Idle;
    std::string message;
    unsigned attempt = 0;     // counts sign-ins, so the page can tell its own apart
    bool available = false;   // an account ID is in memory
    bool remembered = false;  // ... and saved in lan_account.json
};

const char *signin_state_name(SigninState state);
std::string account_status_json(const AccountStatus &status);
std::string describe_signin_failure(cloudplay::PsnExchangeError error);

struct AccountExchange {
    cloudplay::PsnExchangeError error = cloudplay::PsnExchangeError::None;
    std::optional<PsnAccountId> id;
};

// Redirect URL -> account ID. Blocking; runs on LanAccount's worker thread.
using AccountExchangeFn = std::function<AccountExchange(const std::string &redirect_url)>;

// Runs exchange_psn_code() with `http` and keeps nothing but the account ID.
AccountExchange exchange_account(const std::string &redirect_url, const cloudplay::PsnHttpFn &http);

#if CLOUDPLAY_PS5 && LANPLAY_ENABLE_INTERNET
// exchange_account() over HTTPS with the HTTP diagnostics silenced. Only in
// LANPLAY_ENABLE_INTERNET=1 builds: the default build never asks Sony (D-002).
AccountExchange ps5_account_exchange(const std::string &redirect_url);
#endif

// Holds the account ID and runs the sign-in. start() and forget() are called
// from the UI thread; status() and account() from any thread.
class LanAccount {
public:
    explicit LanAccount(AccountExchangeFn exchange, std::string path = kLanAccountPath);
    ~LanAccount();  // waits for a running sign-in
    LanAccount(const LanAccount &) = delete;
    LanAccount &operator=(const LanAccount &) = delete;

    // Reads the remembered account ID, if any.
    bool load();
    SigninStart start(SigninRequest request);
    // Drops the account ID from memory and disk. False while signing in or
    // when the file could not be removed.
    bool forget();
    AccountStatus status() const;
    std::optional<PsnAccountId> account() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lanplay
