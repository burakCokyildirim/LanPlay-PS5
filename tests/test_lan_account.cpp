// SPDX-License-Identifier: GPL-3.0-or-later
// PSN account ID storage and sign-in worker. Fake values only.
#include "lan_account.hpp"
#include "storage_io.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

using namespace lanplay;
using cloudplay::PsnExchangeError;

namespace {

const std::string kPath = "build/tests/lan_account_test.json";
const std::string kRedirect =
    "https://remoteplay.dl.playstation.net/remoteplay/redirect?code=fake-code";
const PsnAccountId kId{1, 2, 3, 4, 5, 6, 7, 8};
const char *kIdText = "AQIDBAUGBwg=";

bool contains(const std::string &text, const std::string &needle) {
    return text.find(needle) != std::string::npos;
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

AccountExchangeFn exchange_gives(PsnAccountId id) {
    return [id](const std::string &) { return AccountExchange{PsnExchangeError::None, id}; };
}

void stores_only_the_account_id() {
    const std::string text = serialize_lan_account(kId);
    assert(text == R"({"psn_account_id":"AQIDBAUGBwg=","version":1})");
    assert(parse_lan_account(text) == kId);
    for (const char *bad : {"", "[]", "{", R"({"version":2,"psn_account_id":"AQIDBAUGBwg="})",
                            R"({"version":1})", R"({"version":1,"psn_account_id":8})",
                            R"({"version":1,"psn_account_id":"short"})"})
        assert(!parse_lan_account(bad));
}

void validates_signin_bodies() {
    const auto ok = parse_signin_request(R"({"redirect_url":"  )" + kRedirect + R"( ","remember":true})");
    assert(ok.ok() && ok.value->redirect_url == kRedirect && ok.value->remember);
    const auto plain = parse_signin_request(R"({"redirect_url":")" + kRedirect + R"("})");
    assert(plain.ok() && !plain.value->remember);
    const auto wrong = parse_signin_request(R"({"redirect_url":"https://example.com/?code=fake-code"})");
    assert(!wrong.ok() && std::string(wrong.error.code) == "invalid_redirect" &&
           wrong.error.http_status == 400 && !contains(wrong.error.message, "fake-code"));
    for (const std::string &bad :
         {std::string("nope"), std::string("{}"), std::string(R"({"redirect_url":5})"),
          R"({"redirect_url":")" + kRedirect + R"(","remember":"yes"})",
          std::string(40, '[') + std::string(40, ']')})
        assert(!parse_signin_request(bad).ok());
    assert(parse_signin_request(std::string(70000, ' ')).error.http_status == 413);
}

void exchange_keeps_only_the_id() {
    const auto http = [](const cloudplay::PsnHttpCall &call) {
        return cloudplay::PsnHttpOutcome{
            PsnExchangeError::None, 200,
            call.post ? R"({"access_token":"a","refresh_token":"r","expires_in":60})"
                      : R"({"user_id":"578437695752307201"})"};
    };
    const AccountExchange done = exchange_account(kRedirect, http);
    assert(done.error == PsnExchangeError::None && done.id == kId);
    const AccountExchange failed = exchange_account(kRedirect, [](const cloudplay::PsnHttpCall &) {
        return cloudplay::PsnHttpOutcome{PsnExchangeError::DnsBlocked, 0, {}};
    });
    assert(failed.error == PsnExchangeError::DnsBlocked && !failed.id);
}

void signs_in_without_remembering() {
    cloudplay::storage_remove(kPath);
    LanAccount account(exchange_gives(kId), kPath);
    assert(!account.load() && !account.account() && !account.status().available);
    assert(account.start({kRedirect, false}) == SigninStart::Started);
    const AccountStatus status = wait_done(account);
    assert(status.state == SigninState::Done && status.available && !status.remembered);
    assert(status.attempt == 1 && account.account() == kId);
    assert(!cloudplay::storage_exists(kPath));
    const std::string json = account_status_json(status);
    assert(contains(json, R"("state":"done")") && contains(json, R"("available":true)"));
    assert(!contains(json, kIdText) && !contains(json, "fake-code"));
}

void remembers_and_forgets() {
    cloudplay::storage_remove(kPath);
    LanAccount account(exchange_gives(kId), kPath);
    assert(account.start({kRedirect, true}) == SigninStart::Started);
    AccountStatus status = wait_done(account);
    assert(status.available && status.remembered);
    std::string text;
    assert(cloudplay::storage_read_file(kPath, kLanAccountMaxBytes, text));
    assert(text == serialize_lan_account(kId));

    LanAccount next(exchange_gives(PsnAccountId{9}), kPath);
    assert(next.load() && next.account() == kId && next.status().remembered);
    // A new sign-in without "remember" removes the older saved account.
    assert(next.start({kRedirect, false}) == SigninStart::Started);
    status = wait_done(next);
    assert(status.available && !status.remembered && next.account() == PsnAccountId{9});
    assert(!cloudplay::storage_exists(kPath));

    assert(next.start({kRedirect, true}) == SigninStart::Started);
    assert(wait_done(next).remembered);
    assert(next.forget());
    status = next.status();
    assert(!status.available && !status.remembered && status.state == SigninState::Idle);
    assert(!next.account() && !cloudplay::storage_exists(kPath));
    assert(next.forget());  // nothing left to forget
}

void keeps_the_account_when_saving_fails() {
    LanAccount account(exchange_gives(kId), "build/tests/missing-dir/lan_account.json");
    assert(account.start({kRedirect, true}) == SigninStart::Started);
    const AccountStatus status = wait_done(account);
    assert(status.state == SigninState::Done && status.available && !status.remembered);
    assert(contains(status.message, "could not be saved"));
}

void failure_keeps_the_previous_account() {
    cloudplay::storage_remove(kPath);
    assert(cloudplay::storage_write_atomic(kPath, serialize_lan_account(kId)));
    for (const PsnExchangeError error :
         {PsnExchangeError::DnsBlocked, PsnExchangeError::Unreachable, PsnExchangeError::Rejected,
          PsnExchangeError::BadResponse, PsnExchangeError::BadRedirect}) {
        LanAccount account([error](const std::string &) { return AccountExchange{error, {}}; }, kPath);
        assert(account.load());
        assert(account.start({kRedirect, false}) == SigninStart::Started);
        const AccountStatus status = wait_done(account);
        assert(status.state == SigninState::Failed && status.message == describe_signin_failure(error));
        assert(status.available && status.remembered && account.account() == kId);
    }
    assert(contains(describe_signin_failure(PsnExchangeError::DnsBlocked), "DNS"));
    assert(describe_signin_failure(PsnExchangeError::DnsBlocked) !=
           describe_signin_failure(PsnExchangeError::Unreachable));
    // An exchange that reports success without an ID is a failure.
    LanAccount empty([](const std::string &) { return AccountExchange{}; }, kPath);
    assert(empty.start({kRedirect, false}) == SigninStart::Started);
    assert(wait_done(empty).state == SigninState::Failed);
    cloudplay::storage_remove(kPath);
}

void refuses_a_second_signin() {
    std::atomic<bool> release{false};
    LanAccount account(
        [&](const std::string &redirect) {
            assert(redirect == kRedirect);
            while (!release) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            return AccountExchange{PsnExchangeError::None, kId};
        },
        kPath);
    assert(account.start({kRedirect, false}) == SigninStart::Started);
    assert(account.status().state == SigninState::Running);
    assert(account.start({kRedirect, false}) == SigninStart::Busy);
    assert(!account.forget());
    release = true;
    assert(wait_done(account).attempt == 1);
}

} // namespace

int main() {
    stores_only_the_account_id();
    validates_signin_bodies();
    exchange_keeps_only_the_id();
    signs_in_without_remembering();
    remembers_and_forgets();
    keeps_the_account_when_saving_fails();
    failure_keeps_the_previous_account();
    refuses_a_second_signin();
    std::puts("test_lan_account: ok");
    return 0;
}
