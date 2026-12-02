// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_psn_tokens.hpp"

#include "credentials.hpp"
#include "storage_io.hpp"

#include <nlohmann/json.hpp>

#include <utility>

namespace lanplay {
namespace {

using nlohmann::json;

constexpr size_t kAccountIdChars = 12;  // base64 of 8 bytes

bool valid_account_id(const std::string &value) {
    if (value.empty()) return true;
    if (value.size() != kAccountIdChars || value.back() != '=') return false;
    for (size_t index = 0; index + 1 < value.size(); ++index) {
        const char ch = value[index];
        const bool base64 = (ch >= 'A' && ch <= 'Z') || (ch >= 'a' && ch <= 'z') ||
                            (ch >= '0' && ch <= '9') || ch == '+' || ch == '/';
        if (!base64) return false;
    }
    return true;
}

bool read_string(const json &object, const char *key, std::string &value) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_string()) return false;
    value = found->get<std::string>();
    return true;
}

} // namespace

bool valid_psn_tokens(const PsnTokens &tokens) {
    cloudplay::Credentials credentials;
    credentials.psn_access_token = tokens.access_token;
    credentials.psn_refresh_token = tokens.refresh_token;
    credentials.psn_auth_token_expiry = tokens.access_expiry;
    if (tokens.access_token.empty() || tokens.refresh_token.empty()) return false;
    if (!cloudplay::valid_credentials(credentials) || !valid_account_id(tokens.account_id))
        return false;
    const auto state = cloudplay::psn_token_expiry_state(credentials);
    return state == cloudplay::PsnTokenExpiryState::Active ||
           state == cloudplay::PsnTokenExpiryState::Expired;
}

std::optional<PsnTokenFile> parse_psn_token_file(std::string_view json_text) {
    const json document = json::parse(json_text.begin(), json_text.end(), nullptr, false);
    if (!document.is_object()) return std::nullopt;
    const auto version = document.find("version");
    const auto opted_in = document.find("opted_in");
    if (version == document.end() || !version->is_number_integer() || *version != kLanPsnVersion ||
        opted_in == document.end() || !opted_in->is_boolean())
        return std::nullopt;
    PsnTokenFile file;
    file.opted_in = opted_in->get<bool>();
    if (!file.opted_in || !document.contains("refresh_token")) return file;
    PsnTokens tokens;
    if (!read_string(document, "refresh_token", tokens.refresh_token) ||
        !read_string(document, "access_token", tokens.access_token) ||
        !read_string(document, "access_expiry", tokens.access_expiry))
        return std::nullopt;
    (void)read_string(document, "account_id", tokens.account_id);
    if (!valid_psn_tokens(tokens)) return std::nullopt;
    file.tokens = std::move(tokens);
    return file;
}

std::string serialize_psn_token_file(const PsnTokenFile &file) {
    json document = {{"version", kLanPsnVersion}, {"opted_in", file.opted_in}};
    if (file.opted_in && file.tokens) {
        document["refresh_token"] = file.tokens->refresh_token;
        document["access_token"] = file.tokens->access_token;
        document["access_expiry"] = file.tokens->access_expiry;
        if (!file.tokens->account_id.empty()) document["account_id"] = file.tokens->account_id;
    }
    return document.dump() + "\n";
}

PsnTokenStore::PsnTokenStore(std::string path) : path_(std::move(path)) {}

std::string PsnTokenStore::load() {
    std::lock_guard<std::mutex> lock(mutex_);
    file_ = {};
    std::string text;
    if (!cloudplay::storage_read_file(path_, kLanPsnMaxBytes, text)) return "missing";
    std::optional<PsnTokenFile> parsed = parse_psn_token_file(text);
    if (!parsed) return "invalid";
    file_ = std::move(*parsed);
    return {};
}

bool PsnTokenStore::opted_in() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return file_.opted_in;
}

bool PsnTokenStore::set_opt_in(bool opted_in) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (opted_in) {
        if (file_.opted_in) return true;
        file_.opted_in = true;
        return save_locked();
    }
    file_ = {};
    // A failed rename can leave the temporary file with tokens in it.
    (void)cloudplay::storage_remove(path_ + ".tmp");
    if (!cloudplay::storage_exists(path_) || cloudplay::storage_remove(path_)) return true;
    // Not deleted: at least nothing to sign in with may stay in it.
    (void)cloudplay::storage_write_atomic(path_, serialize_psn_token_file(file_));
    return false;
}

bool PsnTokenStore::sign_out() {
    std::lock_guard<std::mutex> lock(mutex_);
    // A failed rename can leave the temporary file with tokens in it.
    (void)cloudplay::storage_remove(path_ + ".tmp");
    if (!file_.tokens) return true;
    file_.tokens.reset();
    if (save_locked()) return true;
    // The tokens must not come back after a restart, even if that turns PSN play off.
    (void)cloudplay::storage_remove(path_);
    return false;
}

bool PsnTokenStore::set_tokens(std::string refresh_token, std::string access_token,
                               std::string access_expiry, std::string account_id) {
    PsnTokens tokens{std::move(refresh_token), std::move(access_token), std::move(access_expiry),
                     std::move(account_id)};
    if (!valid_psn_tokens(tokens)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!file_.opted_in) return false;
    file_.tokens = std::move(tokens);
    return save_locked();
}

bool PsnTokenStore::replace_after_refresh(const std::string &previous_refresh,
                                          const PsnTokens &tokens) {
    if (!valid_psn_tokens(tokens)) return false;
    std::lock_guard<std::mutex> lock(mutex_);
    if (!file_.opted_in || !file_.tokens || file_.tokens->refresh_token != previous_refresh)
        return false;
    file_.tokens = tokens;
    return save_locked();
}

std::optional<PsnTokens> PsnTokenStore::tokens() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return file_.tokens;
}

bool PsnTokenStore::ready() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return file_.opted_in && file_.tokens.has_value();
}

bool PsnTokenStore::save_locked() {
    return cloudplay::storage_write_atomic(path_, serialize_psn_token_file(file_));
}

} // namespace lanplay
