// SPDX-License-Identifier: GPL-3.0-or-later
// All tokens and IDs here are made up.
#include "lan_psn_auth.hpp"
#include "lan_psn_tokens.hpp"
#include "storage_io.hpp"

#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>
#include <unistd.h>

using namespace lanplay;

namespace {

constexpr const char *kActive = "2999-01-01 00:00:00 GMT+0";
constexpr const char *kExpired = "2001-01-01 00:00:00 GMT+0";
constexpr const char *kAccount = "AQIDBAUGBwg=";  // bytes 1..8

std::string directory() {
    static std::string path;
    if (path.empty()) {
        char name[] = "/tmp/lanplay-psn-XXXXXX";
        assert(mkdtemp(name));
        path = name;
    }
    return path;
}

std::string file_path(const char *name) { return directory() + "/" + name; }

std::string read_all(const std::string &path) {
    std::string text;
    (void)cloudplay::storage_read_file(path, kLanPsnMaxBytes, text);
    return text;
}

void refuses_tokens_without_opt_in() {
    const std::string path = file_path("no_opt_in.json");
    PsnTokenStore store(path);
    assert(store.load() == "missing");
    assert(!store.opted_in());
    assert(!store.set_tokens("refresh-a", "access-a", kActive));
    assert(!store.ready());
    assert(!cloudplay::storage_exists(path));
}

void keeps_tokens_across_loads_after_opt_in() {
    const std::string path = file_path("roundtrip.json");
    PsnTokenStore store(path);
    assert(store.set_opt_in(true));
    assert(store.opted_in() && !store.ready());
    assert(store.set_tokens("refresh-a", "access-a", kActive, kAccount));
    assert(store.ready());

    PsnTokenStore again(path);
    assert(again.load().empty());
    assert(again.ready());
    assert(again.tokens()->refresh_token == "refresh-a");
    assert(again.tokens()->access_token == "access-a");
    assert(again.tokens()->access_expiry == kActive);
    assert(again.tokens()->account_id == kAccount);
    struct stat info {};
    assert(stat(path.c_str(), &info) == 0 && (info.st_mode & 0077) == 0);
}

void opting_out_deletes_everything() {
    const std::string path = file_path("opt_out.json");
    PsnTokenStore store(path);
    assert(store.set_opt_in(true));
    assert(store.set_tokens("refresh-a", "access-a", kActive));
    assert(cloudplay::storage_write_atomic(path + ".tmp", "refresh-a"));
    assert(store.set_opt_in(false));
    assert(!store.opted_in() && !store.ready() && !store.tokens());
    assert(!cloudplay::storage_exists(path));
    assert(!cloudplay::storage_exists(path + ".tmp"));
    assert(store.set_opt_in(false));  // again: nothing to delete
}

void signing_out_keeps_the_opt_in() {
    const std::string path = file_path("sign_out.json");
    PsnTokenStore store(path);
    assert(store.sign_out());  // nothing to forget, nothing written
    assert(!cloudplay::storage_exists(path));
    assert(store.set_opt_in(true));
    assert(store.set_tokens("refresh-a", "access-a", kActive, kAccount));
    assert(cloudplay::storage_write_atomic(path + ".tmp", "refresh-a"));
    assert(store.sign_out());
    assert(store.opted_in() && !store.ready() && !store.tokens());
    const std::string saved = read_all(path);
    assert(saved.find("refresh-a") == std::string::npos && saved.find(kAccount) == std::string::npos);
    assert(!cloudplay::storage_exists(path + ".tmp"));
    PsnTokenStore again(path);
    assert(again.load().empty() && again.opted_in() && !again.ready());
}

void rejects_malformed_tokens() {
    PsnTokenStore store(file_path("malformed.json"));
    assert(store.set_opt_in(true));
    assert(!store.set_tokens("", "access", kActive));
    assert(!store.set_tokens("refresh", "", kActive));
    assert(!store.set_tokens("re fresh", "access", kActive));
    assert(!store.set_tokens("refresh", "access\n", kActive));
    assert(!store.set_tokens("refresh", "access", "soon"));
    assert(!store.set_tokens("refresh", "access", ""));
    assert(!store.set_tokens(std::string(3000, 'a'), "access", kActive));
    assert(!store.set_tokens("refresh", "access", kActive, "short"));
    assert(!store.ready());
}

void unusable_files_mean_not_opted_in() {
    const char *documents[] = {
        "", "[]", "{", R"({"version":2,"opted_in":true})", R"({"version":1})",
        R"({"version":1,"opted_in":1})",
        R"({"version":1,"opted_in":true,"refresh_token":"a"})",
        R"({"version":1,"opted_in":true,"refresh_token":"a b","access_token":"c","access_expiry":"2999-01-01 00:00:00 GMT+0"})"};
    for (const char *document : documents) assert(!parse_psn_token_file(document));
    const std::string path = file_path("bad.json");
    assert(cloudplay::storage_write_atomic(path, "{"));
    PsnTokenStore store(path);
    assert(store.load() == "invalid");
    assert(!store.opted_in());
}

void opted_out_file_never_yields_tokens() {
    const auto file = parse_psn_token_file(
        R"({"version":1,"opted_in":false,"refresh_token":"a","access_token":"b","access_expiry":"2999-01-01 00:00:00 GMT+0"})");
    assert(file && !file->opted_in && !file->tokens);
    assert(serialize_psn_token_file({false, PsnTokens{"secret-r", "secret-a", kActive, ""}})
               .find("secret") == std::string::npos);
}

void refresh_request_is_escaped() {
    const PsnHttpCall call = psn_refresh_call("a+b/c=&d");
    assert(call.post);
    assert(call.body.find("refresh_token=a%2Bb%2Fc%3D%26d&") != std::string::npos);
    assert(call.body.find("grant_type=refresh_token&") == 0);
    assert(call.body.find("scope=psn%3Aclientapp%20") != std::string::npos);
    assert(call.url.find("a+b") == std::string::npos);
    assert(psn_account_call("x/../y").url.find("/x%2F..%2Fy") != std::string::npos);
}

void parses_token_replies() {
    const auto tokens = parse_psn_token_reply(
        R"({"access_token":"new-a","refresh_token":"new-r","expires_in":3600})", "old-r", 1000000000);
    assert(tokens && tokens->access_token == "new-a" && tokens->refresh_token == "new-r");
    assert(tokens->access_expiry == psn_expiry_string(1000000000 + 3600 - 300));
    const auto kept =
        parse_psn_token_reply(R"({"access_token":"new-a","expires_in":3600})", "old-r", 1000000000);
    assert(kept && kept->refresh_token == "old-r");
    const char *bad[] = {"", "[]", R"({"access_token":"a"})", R"({"expires_in":10})",
                         R"({"access_token":1,"expires_in":10})",
                         R"({"access_token":"a","expires_in":0})",
                         R"({"access_token":"a","expires_in":-5})",
                         R"({"access_token":"a","expires_in":99999999999})",
                         R"({"access_token":"a b","expires_in":10})"};
    for (const char *body : bad) assert(!parse_psn_token_reply(body, "old-r", 1000000000));
    assert(psn_expiry_string(0) == "1970-01-01 00:00:00 GMT+0");
    // The access token counts as expired five minutes early.
    assert(psn_access_expiry(1000000000, 3600) == psn_expiry_string(1000000000 + 3600 - 300));
    assert(psn_access_expiry(1000000000, 60) == psn_expiry_string(1000000000));
}

void parses_account_replies() {
    // 0x0807060504030201, little endian bytes 1..8
    assert(parse_psn_account_reply(R"({"user_id":"578437695752307201"})") == kAccount);
    assert(parse_psn_account_reply(R"({"user_id":578437695752307201})") == kAccount);
    const char *bad[] = {"", "{}", R"({"user_id":""})", R"({"user_id":"12x"})", R"({"user_id":"0"})",
                         R"({"user_id":-5})", R"({"user_id":"99999999999999999999"})",
                         R"({"user_id":"184467440737095516160"})", R"({"user_id":true})"};
    for (const char *body : bad) assert(!parse_psn_account_reply(body));
    const auto bytes = psn_base64_decode(kAccount);
    assert(bytes && bytes->size() == 8 && (*bytes)[0] == 1 && (*bytes)[7] == 8);
    assert(!psn_base64_decode("abc") && !psn_base64_decode("ab=c") && !psn_base64_decode("a===") &&
           !psn_base64_decode(""));
}

struct FakeHttp {
    PsnHttpResult refresh{true, 200,
                          R"({"access_token":"new-a","refresh_token":"new-r","expires_in":3600})"};
    PsnHttpResult account{true, 200, R"({"user_id":"578437695752307201"})"};
    int refreshes = 0;
    int accounts = 0;
    PsnHttpFn fn() {
        return [this](const PsnHttpCall &call) {
            if (call.post) {
                ++refreshes;
                return refresh;
            }
            ++accounts;
            return account;
        };
    }
};

constexpr int64_t kNow = 32472144000;  // 2998-12-31, so a fresh token is active

void uses_an_active_token_without_network() {
    PsnTokenStore store(file_path("active.json"));
    assert(store.set_opt_in(true) && store.set_tokens("r", "a", kActive, kAccount));
    FakeHttp http;
    PsnTokens tokens;
    assert(ensure_psn_access(store, http.fn(), kNow, tokens) == PsnAuthStatus::Ok);
    assert(http.refreshes == 0 && http.accounts == 0 && tokens.access_token == "a");
}

void refreshes_and_saves_an_expired_token() {
    const std::string path = file_path("expired.json");
    PsnTokenStore store(path);
    assert(store.set_opt_in(true) && store.set_tokens("old-r", "old-a", kExpired));
    FakeHttp http;
    PsnTokens tokens;
    assert(ensure_psn_access(store, http.fn(), kNow, tokens) == PsnAuthStatus::Ok);
    assert(http.refreshes == 1 && http.accounts == 1);
    assert(tokens.access_token == "new-a" && tokens.account_id == kAccount);
    const std::string saved = read_all(path);
    assert(saved.find("new-r") != std::string::npos && saved.find("old-") == std::string::npos &&
           saved.find(kAccount) != std::string::npos);
}

void maps_refresh_failures() {
    PsnTokenStore store(file_path("failures.json"));
    FakeHttp http;
    PsnTokens tokens;
    assert(ensure_psn_access(store, http.fn(), kNow, tokens) == PsnAuthStatus::NotSignedIn);
    assert(store.set_opt_in(true) && store.set_tokens("old-r", "old-a", kExpired));
    http.refresh = {true, 400, R"({"error":"invalid_grant"})"};
    assert(ensure_psn_access(store, http.fn(), kNow, tokens) == PsnAuthStatus::Rejected);
    http.refresh = {true, 503, ""};
    assert(ensure_psn_access(store, http.fn(), kNow, tokens) == PsnAuthStatus::Network);
    http.refresh = {false, 0, ""};
    assert(ensure_psn_access(store, http.fn(), kNow, tokens) == PsnAuthStatus::Network);
    http.refresh = {true, 200, "<html>"};
    assert(ensure_psn_access(store, http.fn(), kNow, tokens) == PsnAuthStatus::BadReply);
    assert(store.tokens()->refresh_token == "old-r");  // kept for another try
}

void opting_out_during_a_refresh_wins() {
    const std::string path = file_path("race.json");
    PsnTokenStore store(path);
    assert(store.set_opt_in(true) && store.set_tokens("old-r", "old-a", kExpired, kAccount));
    PsnTokens tokens;
    const auto http = [&](const PsnHttpCall &) {
        assert(store.set_opt_in(false));
        return PsnHttpResult{
            true, 200, R"({"access_token":"new-a","refresh_token":"new-r","expires_in":3600})"};
    };
    (void)ensure_psn_access(store, http, kNow, tokens);
    assert(!store.ready() && !cloudplay::storage_exists(path));
}

void a_new_sign_in_is_not_overwritten_by_an_old_refresh() {
    PsnTokenStore store(file_path("relogin.json"));
    assert(store.set_opt_in(true) && store.set_tokens("first-r", "first-a", kExpired));
    assert(store.set_tokens("second-r", "second-a", kActive));
    assert(!store.replace_after_refresh("first-r", PsnTokens{"stale-r", "stale-a", kActive, ""}));
    assert(store.tokens()->refresh_token == "second-r");
}

} // namespace

int main() {
    refuses_tokens_without_opt_in();
    keeps_tokens_across_loads_after_opt_in();
    opting_out_deletes_everything();
    signing_out_keeps_the_opt_in();
    rejects_malformed_tokens();
    unusable_files_mean_not_opted_in();
    opted_out_file_never_yields_tokens();
    refresh_request_is_escaped();
    parses_token_replies();
    parses_account_replies();
    uses_an_active_token_without_network();
    refreshes_and_saves_an_expired_token();
    maps_refresh_failures();
    opting_out_during_a_refresh_wins();
    a_new_sign_in_is_not_overwritten_by_an_old_refresh();
    std::puts("lan psn token tests passed");
    return 0;
}
