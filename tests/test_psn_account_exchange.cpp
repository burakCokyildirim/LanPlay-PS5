// SPDX-License-Identifier: GPL-3.0-or-later
// PSN code -> account ID exchange with a fake transport. Fake values only.
#include "http_trace_quiet.hpp"
#include "psn_account_exchange.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace cloudplay;

namespace {

const std::string kRedirect = "https://remoteplay.dl.playstation.net/remoteplay/redirect?code=";
const char *kTokenBody =
    R"({"access_token":"fake access/1","refresh_token":"fake-refresh","expires_in":3600})";

bool contains(const std::string &text, const std::string &needle) {
    return text.find(needle) != std::string::npos;
}

struct FakeHttp {
    std::vector<PsnHttpOutcome> replies;
    std::vector<PsnHttpCall> calls;
    PsnHttpFn fn() {
        return [this](const PsnHttpCall &call) {
            calls.push_back(call);
            assert(calls.size() <= replies.size());
            return replies[calls.size() - 1];
        };
    }
};

struct Run {
    PsnExchangeError result;
    PsnAccountTokens tokens;
    std::string error;
    std::vector<PsnHttpCall> calls;
};

Run run(const std::string &redirect, std::vector<PsnHttpOutcome> replies) {
    FakeHttp http{std::move(replies), {}};
    Run out{};
    out.result = exchange_psn_code(redirect, http.fn(), [](const char *) {}, out.tokens, out.error);
    out.calls = http.calls;
    return out;
}

PsnHttpOutcome reply(int status, const std::string &body) {
    return {PsnExchangeError::None, status, body};
}

void validates_the_redirect_url() {
    assert(valid_psn_redirect(kRedirect + "abc123"));
    assert(valid_psn_redirect(
        "https://remoteplay.dl.playstation.net/remoteplay/redirect?cid=1&code=abc&x=2"));
    assert(!valid_psn_redirect(kRedirect));
    assert(!valid_psn_redirect("https://remoteplay.dl.playstation.net/remoteplay/redirect"));
    assert(!valid_psn_redirect("http://remoteplay.dl.playstation.net/remoteplay/redirect?code=a"));
    assert(!valid_psn_redirect(
        "https://remoteplay.dl.playstation.net.evil.test/remoteplay/redirect?code=a"));
    assert(!valid_psn_redirect(
        "https://remoteplay.dl.playstation.net/remoteplay/redirect?postcode=12"));
    assert(!valid_psn_redirect(kRedirect + "a b"));
    assert(!valid_psn_redirect(kRedirect + std::string(9000, 'a')));
    // Only that exact origin and path, before the query.
    for (const char *other : {
             "HTTPS://remoteplay.dl.playstation.net/remoteplay/redirect?code=a",
             "https://REMOTEPLAY.dl.playstation.net/remoteplay/redirect?code=a",
             "https://remoteplay.dl.playstation.net:443/remoteplay/redirect?code=a",
             "https://user@remoteplay.dl.playstation.net/remoteplay/redirect?code=a",
             "https://remoteplay.dl.playstation.net@example.net/remoteplay/redirect?code=a",
             "https://evilremoteplay.dl.playstation.net/remoteplay/redirect?code=a",
             "https://remoteplay.dl.playstation.net.example.net/remoteplay/redirect?code=a",
             "https://example.net/remoteplay/redirect?code=a",
             "https://remoteplay.dl.playstation.net/remoteplay/redirect/?code=a",
             "https://remoteplay.dl.playstation.net/remoteplay/redirectx?code=a",
             "https://remoteplay.dl.playstation.net/remoteplay/Redirect?code=a",
             "https://remoteplay.dl.playstation.net/remoteplay/../remoteplay/redirect?code=a",
             "https://remoteplay.dl.playstation.net/remoteplay/redirect#?code=a",
             "https://remoteplay.dl.playstation.net/remoteplay/redirect?x=1#code=a",
             "https://remoteplay.dl.playstation.net/remoteplay/redirect?code=&cid=1",
             "https://remoteplay.dl.playstation.net/remoteplay/redirect?error=access_denied",
             " https://remoteplay.dl.playstation.net/remoteplay/redirect?code=a",
             "https://remoteplay.dl.playstation.net/remoteplay/redirect?code=a\t",
             "https://remoteplay.dl.playstation.net/remoteplay/redirect?code=\xC3\xA4"})
        assert(!valid_psn_redirect(other));
    assert(valid_psn_redirect(kRedirect + "v3.AbC_-~%2F&cid=a1b2"));
}

void decodes_the_code() {
    assert(psn_redirect_code(kRedirect + "v3.abc&cid=9") == "v3.abc");
    assert(psn_redirect_code(kRedirect + "a%2Fb%2b#x") == "a/b+");
    assert(psn_redirect_code(
        "https://remoteplay.dl.playstation.net/remoteplay/redirect?xcode=1&code=two") == "two");
    assert(psn_redirect_code(kRedirect + "a%zz") == "a%zz");  // like curl_easy_unescape
    assert(psn_redirect_code(kRedirect + "a%00b").empty());
}

void encodes_base64() {
    const uint8_t bytes[] = {1, 2, 3, 4, 5, 6, 7, 8};
    assert(base64_encode(bytes, 8) == "AQIDBAUGBwg=");
    assert(base64_encode(bytes, 7) == "AQIDBAUGBw==");
    assert(base64_encode(bytes, 6) == "AQIDBAUG");
    assert(base64_encode(bytes, 0).empty());
}

void exchanges_a_code_for_the_account() {
    // 578437695752307201 = 0x0807060504030201
    const Run ok = run(kRedirect + "co%2Fde",
                       {reply(200, kTokenBody), reply(200, R"({"user_id":"578437695752307201"})")});
    assert(ok.result == PsnExchangeError::None && ok.error.empty());
    assert(ok.tokens.account_id == "AQIDBAUGBwg=");
    assert(ok.tokens.access_token == "fake access/1" && ok.tokens.refresh_token == "fake-refresh");
    assert(ok.tokens.expires_in == 3600);
    assert(ok.calls.size() == 2);
    const std::string url = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/token";
    assert(ok.calls[0].post && ok.calls[0].url == url);
    assert(contains(ok.calls[0].payload, "grant_type=authorization_code&code=co%2Fde&scope=psn%3A"));
    assert(contains(ok.calls[0].payload,
                    "&redirect_uri=https%3A%2F%2Fremoteplay.dl.playstation.net%2Fremoteplay%2Fredirect"));
    assert(ok.calls[0].headers.size() == 3 &&
           ok.calls[0].headers[0].rfind("Authorization: Basic YmE0OTVhMjQt", 0) == 0);
    assert(!ok.calls[1].post && ok.calls[1].url == url + "/fake%20access%2F1");
    assert(ok.calls[1].payload.empty());

    const Run number =
        run(kRedirect + "c", {reply(200, kTokenBody), reply(200, R"({"user_id":578437695752307201})")});
    assert(number.result == PsnExchangeError::None && number.tokens.account_id == "AQIDBAUGBwg=");
}

void assert_failed(const Run &run, PsnExchangeError expected, size_t calls) {
    assert(run.result == expected && run.calls.size() == calls);
    assert(!run.error.empty() && !contains(run.error, "fake"));
    assert(run.tokens.access_token.empty() && run.tokens.refresh_token.empty() &&
           run.tokens.account_id.empty());
}

void reports_each_failure_without_data() {
    using E = PsnExchangeError;
    assert_failed(run("https://example.com/?code=fake", {}), E::BadRedirect, 0);
    assert_failed(run(kRedirect + "fake", {{E::DnsBlocked, 0, {}}}), E::DnsBlocked, 1);
    assert_failed(run(kRedirect + "fake", {{E::Unreachable, 0, {}}}), E::Unreachable, 1);
    assert_failed(run(kRedirect + "fake", {reply(400, R"({"error_description":"fake"})")}),
                  E::Rejected, 1);
    assert_failed(run(kRedirect + "fake", {reply(503, "fake")}), E::BadResponse, 1);
    assert_failed(run(kRedirect + "fake", {reply(302, "")}), E::BadResponse, 1);
    assert_failed(run(kRedirect + "fake", {reply(200, "not json")}), E::BadResponse, 1);
    assert_failed(run(kRedirect + "fake", {reply(200, R"({"access_token":"fake"})")}), E::BadResponse, 1);
    assert_failed(run(kRedirect + "fake", {reply(200, kTokenBody), reply(401, "{}")}), E::Rejected, 2);
    assert_failed(run(kRedirect + "fake", {reply(200, kTokenBody), {E::Unreachable, 0, {}}}),
                  E::Unreachable, 2);
    for (const char *body : {"{}", R"({"user_id":null})", R"({"user_id":""})", R"({"user_id":"0"})",
                             R"({"user_id":"12x"})", R"({"user_id":-5})",
                             R"({"user_id":"18446744073709551616"})", R"({"user_id":[1]})"})
        assert_failed(run(kRedirect + "fake", {reply(200, kTokenBody), reply(200, body)}),
                      E::BadResponse, 2);
}

void wipes_and_silences() {
    std::string secret = "fake-secret";
    wipe_secret(secret);
    assert(secret.empty());
    assert(!HttpTraceQuiet::active());
    {
        const HttpTraceQuiet outer;
        const HttpTraceQuiet inner;
        assert(HttpTraceQuiet::active());
    }
    assert(!HttpTraceQuiet::active());
}

} // namespace

int main() {
    validates_the_redirect_url();
    decodes_the_code();
    encodes_base64();
    exchanges_a_code_for_the_account();
    reports_each_failure_without_data();
    wipes_and_silences();
    std::puts("test_psn_account_exchange: ok");
    return 0;
}
