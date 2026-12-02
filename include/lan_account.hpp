// SPDX-License-Identifier: GPL-3.0-or-later
// "Play over PSN" (experimental, D-009): the switch in Settings and the PSN
// sign-in on the phone page.
//
// Off (the default), LanPlay never contacts Sony and stores nothing. On, the
// phone page offers Sony's own sign-in; the PS5 exchanges the code from its
// redirect address for tokens and the account ID and keeps them in one file,
// /download0/lan_psn.json (PsnTokenStore). That sign-in serves internet play
// and fills in the account ID for PIN registration. Switching off signs out and
// deletes the file. Nothing about the account or the tokens leaves the app:
// over HTTP the page only learns whether PSN play is on and signed in.
#pragma once

#include "lan_host_import.hpp"
#include "lan_psn_auth.hpp"
#include "lan_psn_tokens.hpp"
#include "psn_account_exchange.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace lanplay {

// A validated POST /account/signin body. Never log `redirect_url`.
struct SigninRequest {
    std::string redirect_url;
};

// {"redirect_url":"https://remoteplay.dl.playstation.net/remoteplay/redirect?...code=..."}
// Only that exact origin and path (cloudplay::valid_psn_redirect).
Validated<SigninRequest> parse_signin_request(std::string_view body);

// Sony's sign-in page, as chiaki-ng opens it (gui/include/psnaccountid.h):
// the Remote Play client ID, its redirect address and scopes.
std::string psn_login_url();

enum class SigninState { Idle, Running, Done, Failed };
enum class SigninStart { Started, Busy, Off, Failed };

// Never carries a token or the account ID, only whether there is a sign-in.
struct AccountStatus {
    SigninState state = SigninState::Idle;
    std::string message;
    unsigned attempt = 0;    // counts sign-ins, so the page can tell its own apart
    bool enabled = false;    // "Play over PSN" is on
    bool signed_in = false;  // lan_psn.json holds a sign-in with an account ID
};

const char *signin_state_name(SigninState state);
// {"state":"done","message":"...","attempt":1,"enabled":true,"signed_in":true}
std::string account_status_json(const AccountStatus &status);
std::string describe_signin_failure(cloudplay::PsnExchangeError error);

// The Settings rows: "Play over PSN (experimental)" and "PSN sign-in".
struct PsnSettingText {
    std::string play;         // "On" / "Off"
    std::string signin;       // "Off", "Not signed in", "Signing in…", "Signed in"
    std::string signin_hint;  // what X does on the sign-in row
};
PsnSettingText psn_setting_text(const AccountStatus &status);

struct AccountExchange {
    cloudplay::PsnExchangeError error = cloudplay::PsnExchangeError::None;
    std::optional<PsnTokens> tokens;  // with the account ID
};

// Redirect URL -> tokens and account ID. Blocking; runs on LanAccount's worker.
using AccountExchangeFn = std::function<AccountExchange(const std::string &redirect_url)>;

// Runs exchange_psn_code() with `http`; `now` is Unix time for the expiry.
AccountExchange exchange_account(const std::string &redirect_url, const cloudplay::PsnHttpFn &http,
                                 int64_t now);

#if CLOUDPLAY_PS5
// exchange_account() over HTTPS with the HTTP diagnostics silenced.
AccountExchange ps5_account_exchange(const std::string &redirect_url);
#endif

// The switch and the sign-in worker over a PsnTokenStore. start(), sign_out()
// and set_enabled() come from the UI thread; status() and account() from any.
class LanAccount {
public:
    LanAccount(std::shared_ptr<PsnTokenStore> store, AccountExchangeFn exchange);
    ~LanAccount();  // waits for a running sign-in
    LanAccount(const LanAccount &) = delete;
    LanAccount &operator=(const LanAccount &) = delete;

    // Off while "Play over PSN" is off: nothing is sent to Sony.
    SigninStart start(SigninRequest request);
    // Forgets the tokens and the account ID; PSN play stays on. False while a
    // sign-in runs or when lan_psn.json could not be written.
    bool sign_out();
    // The Settings switch. Off signs out and deletes lan_psn.json, also while a
    // sign-in runs (its result is dropped). False when the file could not be
    // written or deleted.
    bool set_enabled(bool enabled);
    AccountStatus status() const;
    // The signed-in account, for PIN registration.
    std::optional<PsnAccountId> account() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lanplay
