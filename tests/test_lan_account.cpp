// SPDX-License-Identifier: GPL-3.0-or-later
// The phone page's PSN sign-in and the "Play over PSN" switch: one file
// (lan_psn.json), written only after opt-in and deleted on opt-out. Fake
// tokens and synthetic IDs only.
#include "lan_account.hpp"
#include "storage_io.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <unistd.h>

using namespace lanplay;
using cloudplay::PsnExchangeError;

namespace {

const std::string kRedirect =
    "https://remoteplay.dl.playstation.net/remoteplay/redirect?code=fake-code";
const PsnAccountId kId{1, 2, 3, 4, 5, 6, 7, 8};
const char *kIdText = "AQIDBAUGBwg=";
constexpr const char *kActive = "2999-01-01 00:00:00 GMT+0";
constexpr int64_t kNow = 1700000000;  // 2023-11-14 22:13:20 UTC

bool contains(const std::string &text, const std::string &needle) {
    return text.find(needle) != std::string::npos;
}

std::string fresh_path() {
    static int number = 0;
    static std::string directory;
    if (directory.empty()) {
        char name[] = "/tmp/lanplay-account-XXXXXX";
        assert(mkdtemp(name));
        directory = name;
    }
    return directory + "/lan_psn_" + std::to_string(number++) + ".json";
}

std::string read_all(const std::string &path) {
    std::string text;
    (void)cloudplay::storage_read_file(path, kLanPsnMaxBytes, text);
    return text;
}

AccountStatus wait_done(const LanAccount &account) {
    for (int i = 0; i < 2000; ++i) {
        const AccountStatus status = account.status();
        if (status.state != SigninState::Running) return status;
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    assert(false && "sign-in did not finish");
    return {};
}

PsnTokens tokens(const char *refresh, const char *access) {
    return PsnTokens{refresh, access, kActive, kIdText};
}

AccountExchangeFn exchange_gives(PsnTokens result) {
    return [result](const std::string &) { return AccountExchange{PsnExchangeError::None, result}; };
}

struct Setup {
    std::string path = fresh_path();
    std::shared_ptr<PsnTokenStore> store = std::make_shared<PsnTokenStore>(path);
};

void validates_signin_bodies() {
    const auto ok = parse_signin_request(R"({"redirect_url":"  )" + kRedirect + R"( "})");
    assert(ok.ok() && ok.value->redirect_url == kRedirect);
    const auto wrong = parse_signin_request(R"({"redirect_url":"https://example.net/?code=fake-code"})");
    assert(!wrong.ok() && std::string(wrong.error.code) == "invalid_redirect" &&
           wrong.error.http_status == 400 && !contains(wrong.error.message, "fake-code"));
    for (const std::string &bad :
         {std::string("nope"), std::string("{}"), std::string(R"({"redirect_url":5})"),
          std::string(R"({"redirect_url":null})"), std::string(40, '[') + std::string(40, ']')})
        assert(!parse_signin_request(bad).ok());
    assert(parse_signin_request(std::string(70000, ' ')).error.http_status == 413);
}

void login_url_is_chiaki_ngs() {
    const std::string url = psn_login_url();
    assert(url.rfind("https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?", 0) == 0);
    for (const char *part :
         {"service_entity=urn%3Aservice-entity%3Apsn", "response_type=code",
          "client_id=ba495a24-818c-472b-b12d-ff231c1b5745",
          "redirect_uri=https%3A%2F%2Fremoteplay.dl.playstation.net%2Fremoteplay%2Fredirect",
          "scope=psn%3Aclientapp%20referenceDataService%3AcountryConfig.read%20"
          "pushNotification%3AwebSocket.desktop.connect%20"
          "sessionManager%3AremotePlaySession.system.update",
          "request_locale=en_US", "ui=pr", "service_logo=ps", "layout_type=popup",
          "smcid=remoteplay", "prompt=always", "PlatformPrivacyWs1=minimal"})
        assert(contains(url, part));
    assert(!contains(url, " ") && !contains(url, "secret") && !contains(url, "mvaiZk"));
}

void exchange_keeps_the_tokens_and_the_account() {
    const auto http = [](const cloudplay::PsnHttpCall &call) {
        return cloudplay::PsnHttpOutcome{
            PsnExchangeError::None, 200,
            call.post ? R"({"access_token":"fake-a","refresh_token":"fake-r","expires_in":3600})"
                      : R"({"user_id":"578437695752307201"})"};
    };
    const AccountExchange done = exchange_account(kRedirect, http, kNow);
    assert(done.error == PsnExchangeError::None && done.tokens);
    assert(done.tokens->refresh_token == "fake-r" && done.tokens->access_token == "fake-a");
    assert(done.tokens->account_id == kIdText);
    assert(done.tokens->access_expiry == psn_access_expiry(kNow, 3600));
    const AccountExchange failed = exchange_account(kRedirect, [](const cloudplay::PsnHttpCall &) {
        return cloudplay::PsnHttpOutcome{PsnExchangeError::DnsBlocked, 0, {}};
    }, kNow);
    assert(failed.error == PsnExchangeError::DnsBlocked && !failed.tokens);
}

void off_by_default_and_nothing_is_stored() {
    Setup s;
    std::atomic<int> calls{0};
    LanAccount account(s.store, [&](const std::string &) {
        ++calls;
        return AccountExchange{PsnExchangeError::None, tokens("r", "a")};
    });
    const AccountStatus status = account.status();
    assert(!status.enabled && !status.signed_in && status.state == SigninState::Idle);
    assert(account.start({kRedirect}) == SigninStart::Off);
    assert(calls == 0 && !cloudplay::storage_exists(s.path) && !account.account());
    assert(account.sign_out() && !cloudplay::storage_exists(s.path));
}

void signs_in_and_keeps_one_file() {
    Setup s;
    LanAccount account(s.store, exchange_gives(tokens("fake-r", "fake-a")));
    assert(account.set_enabled(true));
    assert(cloudplay::storage_exists(s.path) && !contains(read_all(s.path), "fake"));
    AccountStatus status = account.status();
    assert(status.enabled && !status.signed_in);
    assert(account.start({kRedirect}) == SigninStart::Started);
    status = wait_done(account);
    assert(status.state == SigninState::Done && status.enabled && status.signed_in);
    assert(status.attempt == 1 && account.account() == kId);
    const std::string saved = read_all(s.path);
    assert(contains(saved, "fake-r") && contains(saved, "fake-a") && contains(saved, kIdText));
    // The status says yes or no, never which account or with what.
    const std::string json = account_status_json(status);
    assert(contains(json, R"("signed_in":true)") && contains(json, R"("enabled":true)"));
    assert(contains(json, R"("state":"done")"));
    assert(!contains(json, kIdText) && !contains(json, "fake") && !contains(json, "code"));

    // Another start of the app finds the same sign-in.
    auto again = std::make_shared<PsnTokenStore>(s.path);
    assert(again->load().empty());
    LanAccount next(again, exchange_gives(tokens("x", "y")));
    assert(next.status().signed_in && next.account() == kId);
}

void signing_out_keeps_play_over_psn_on() {
    Setup s;
    LanAccount account(s.store, exchange_gives(tokens("fake-r", "fake-a")));
    assert(account.set_enabled(true));
    assert(account.start({kRedirect}) == SigninStart::Started);
    assert(wait_done(account).signed_in);
    assert(account.sign_out());
    const AccountStatus status = account.status();
    assert(status.enabled && !status.signed_in && status.state == SigninState::Idle);
    assert(!account.account());
    assert(cloudplay::storage_exists(s.path) && !contains(read_all(s.path), "fake"));
    assert(!cloudplay::storage_exists(s.path + ".tmp"));
}

void switching_off_deletes_the_file() {
    Setup s;
    LanAccount account(s.store, exchange_gives(tokens("fake-r", "fake-a")));
    assert(account.set_enabled(true));
    assert(account.start({kRedirect}) == SigninStart::Started);
    assert(wait_done(account).signed_in);
    // A leftover of an interrupted write must go too.
    assert(cloudplay::storage_write_atomic(s.path + ".tmp", "fake-r"));
    assert(account.set_enabled(false));
    assert(!cloudplay::storage_exists(s.path) && !cloudplay::storage_exists(s.path + ".tmp"));
    const AccountStatus status = account.status();
    assert(!status.enabled && !status.signed_in && !account.account());
    assert(account.start({kRedirect}) == SigninStart::Off);
    assert(account.set_enabled(false));  // nothing left to delete
}

void switching_off_during_a_sign_in_drops_it() {
    Setup s;
    std::atomic<bool> inside{false};
    std::atomic<bool> release{false};
    LanAccount account(s.store, [&](const std::string &) {
        inside = true;
        while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return AccountExchange{PsnExchangeError::None, tokens("fake-r", "fake-a")};
    });
    assert(account.set_enabled(true));
    assert(account.start({kRedirect}) == SigninStart::Started);
    while (!inside) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    assert(account.set_enabled(false) && !cloudplay::storage_exists(s.path));
    release = true;
    const AccountStatus status = wait_done(account);
    assert(status.state == SigninState::Failed && !status.signed_in && !status.enabled);
    assert(contains(status.message, "turned off"));
    assert(!cloudplay::storage_exists(s.path) && !account.account());
}

void failure_keeps_the_previous_sign_in() {
    for (const PsnExchangeError error :
         {PsnExchangeError::DnsBlocked, PsnExchangeError::Unreachable, PsnExchangeError::Rejected,
          PsnExchangeError::BadResponse, PsnExchangeError::BadRedirect}) {
        Setup s;
        assert(s.store->set_opt_in(true));
        assert(s.store->set_tokens("old-r", "old-a", kActive, kIdText));
        LanAccount account(s.store, [error](const std::string &) { return AccountExchange{error, {}}; });
        assert(account.start({kRedirect}) == SigninStart::Started);
        const AccountStatus status = wait_done(account);
        assert(status.state == SigninState::Failed &&
               status.message == describe_signin_failure(error));
        assert(status.signed_in && account.account() == kId);
        assert(contains(read_all(s.path), "old-r"));
    }
    assert(contains(describe_signin_failure(PsnExchangeError::DnsBlocked), "DNS-over-HTTPS"));
    assert(describe_signin_failure(PsnExchangeError::DnsBlocked) !=
           describe_signin_failure(PsnExchangeError::Unreachable));
    // A reply without a usable account ID is a failure.
    Setup s;
    LanAccount empty(s.store, [](const std::string &) { return AccountExchange{}; });
    assert(empty.set_enabled(true));
    assert(empty.start({kRedirect}) == SigninStart::Started);
    assert(wait_done(empty).state == SigninState::Failed && !empty.status().signed_in);
    PsnTokens no_account = tokens("r", "a");
    no_account.account_id.clear();
    LanAccount without(s.store, exchange_gives(no_account));
    assert(without.start({kRedirect}) == SigninStart::Started);
    assert(wait_done(without).state == SigninState::Failed && !without.status().signed_in);
}

void refuses_a_second_signin() {
    Setup s;
    std::atomic<bool> release{false};
    LanAccount account(s.store, [&](const std::string &redirect) {
        assert(redirect == kRedirect);
        while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        return AccountExchange{PsnExchangeError::None, tokens("r", "a")};
    });
    assert(account.set_enabled(true));
    assert(account.start({kRedirect}) == SigninStart::Started);
    assert(account.status().state == SigninState::Running);
    assert(account.start({kRedirect}) == SigninStart::Busy);
    assert(!account.sign_out());
    release = true;
    assert(wait_done(account).attempt == 1);
}

// An exchange that throws ends as a failed sign-in, not as a crash or a
// sign-in that runs forever.
void survives_a_throwing_exchange() {
    Setup s;
    LanAccount account(s.store, [](const std::string &) -> AccountExchange {
        throw std::runtime_error("fake failure");
    });
    assert(account.set_enabled(true));
    assert(account.start({kRedirect}) == SigninStart::Started);
    const AccountStatus status = wait_done(account);
    assert(status.state == SigninState::Failed && !status.signed_in);
    assert(!contains(status.message, "fake"));
    assert(account.start({kRedirect}) == SigninStart::Started);
    assert(wait_done(account).attempt == 2);
}

void settings_rows_say_what_x_does() {
    AccountStatus off;
    PsnSettingText text = psn_setting_text(off);
    assert(text.play == "Off" && text.signin == "Off");
    AccountStatus on;
    on.enabled = true;
    text = psn_setting_text(on);
    assert(text.play == "On" && text.signin == "Not signed in" && contains(text.signin_hint, "phone"));
    on.state = SigninState::Running;
    assert(psn_setting_text(on).signin == "Signing in\xE2\x80\xA6");
    on.state = SigninState::Done;
    on.signed_in = true;
    text = psn_setting_text(on);
    assert(text.signin == "Signed in" && contains(text.signin_hint, "sign out"));
}

} // namespace

int main() {
    validates_signin_bodies();
    login_url_is_chiaki_ngs();
    exchange_keeps_the_tokens_and_the_account();
    off_by_default_and_nothing_is_stored();
    signs_in_and_keeps_one_file();
    signing_out_keeps_play_over_psn_on();
    switching_off_deletes_the_file();
    switching_off_during_a_sign_in_drops_it();
    failure_keeps_the_previous_sign_in();
    refuses_a_second_signin();
    survives_a_throwing_exchange();
    settings_rows_say_what_x_does();
    std::puts("test_lan_account: ok");
    return 0;
}
