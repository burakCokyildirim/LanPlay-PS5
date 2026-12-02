// SPDX-License-Identifier: GPL-3.0-or-later
// "Play over PSN": the opt-in and the phone page's PSN sign-in, in one file.
// Nothing is stored before the user opts in (Settings), and opting out deletes
// the file. The tokens give access to the user's PSN account: never log them
// and never return them over HTTP. The account ID also serves PIN registration.
//
//   {"version":1,"opted_in":true,"refresh_token":"...","access_token":"...",
//    "access_expiry":"YYYY-MM-DD HH:MM:SS GMT+0","account_id":"<base64, 8 bytes>"}
#pragma once

#include <mutex>
#include <optional>
#include <string>
#include <string_view>

namespace lanplay {

inline constexpr const char *kLanPsnPath = "/download0/lan_psn.json";
inline constexpr size_t kLanPsnMaxBytes = 16 * 1024;
inline constexpr int kLanPsnVersion = 1;

struct PsnTokens {
    std::string refresh_token;
    std::string access_token;
    std::string access_expiry;  // cloudplay::Credentials format, "YYYY-MM-DD HH:MM:SS GMT+0"
    std::string account_id;     // base64 of 8 bytes; empty until it was looked up
};

struct PsnTokenFile {
    bool opted_in = false;
    std::optional<PsnTokens> tokens;
};

// Pure. nullopt for anything that is not a valid version 1 document.
std::optional<PsnTokenFile> parse_psn_token_file(std::string_view json_text);
std::string serialize_psn_token_file(const PsnTokenFile &file);
bool valid_psn_tokens(const PsnTokens &tokens);

// Thread-safe: the setup page writes it and the connect worker reads it.
class PsnTokenStore {
public:
    explicit PsnTokenStore(std::string path = kLanPsnPath);

    // "" when a file was read, else "missing" or "invalid".
    std::string load();

    bool opted_in() const;
    // false forgets the tokens and deletes the file. Returns false when the
    // file could not be written or deleted; the state in memory still changes.
    bool set_opt_in(bool opted_in);
    // Forgets the tokens and the account ID but stays opted in. Returns false
    // when the file could not be written; the state in memory still changes.
    bool sign_out();

    // The result of a sign-in. Refused (false, nothing changes) without
    // opt-in or with malformed values. `account_id` may be empty: it is looked
    // up on the first connect.
    bool set_tokens(std::string refresh_token, std::string access_token, std::string access_expiry,
                    std::string account_id = {});

    // Saves a refresh that started from `previous_refresh`. Refused when the
    // user opted out or signed in again meanwhile.
    bool replace_after_refresh(const std::string &previous_refresh, const PsnTokens &tokens);

    std::optional<PsnTokens> tokens() const;
    bool ready() const;  // opted in and signed in

private:
    bool save_locked();

    std::string path_;
    mutable std::mutex mutex_;
    PsnTokenFile file_;
};

} // namespace lanplay
