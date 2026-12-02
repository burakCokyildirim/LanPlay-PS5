// SPDX-License-Identifier: GPL-3.0-or-later
// "Add console" endpoints (LanSetupRoutes) with a fake app context.
// Synthetic, non-secret keys only.
#include "lan_setup_routes.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

using namespace lanplay;
using cloudplay::HttpRequest;
using cloudplay::HttpResponse;

namespace {

const char *kRegistHex = "31613262336334640000000000000000";
const char *kRpHex = "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf";
const char *kAccount = "AQIDBAUGBwg=";

bool contains(const std::string &text, const std::string &needle) {
    return text.find(needle) != std::string::npos;
}

struct Fake {
    std::vector<LanHost> hosts;
    RegistStart next_start = RegistStart::Started;
    RegistStatus status;
    std::vector<RegistRequest> started;
    bool save_ok = true;
    int saves = 0;
    std::optional<PsnAccountId> saved_account;
    AccountStatus account;  // "Play over PSN" off and signed out
    SigninStart next_signin = SigninStart::Started;
    std::vector<SigninRequest> signins;
    bool sign_out_ok = true;
    std::string login = "https://auth.api.sonyentertainmentnetwork.com/2.0/oauth/authorize?x=1";

    LanSetupContext context() {
        LanSetupContext c;
        c.registered = [this] { return hosts; };
        c.local_ip = [] { return std::string("192.168.1.215"); };
        c.discovered = [] {
            return std::vector<ConsoleSummary>{
                {"PS5-STOCK", "ae:f1:0c:36:5b:ca", "192.168.1.223", true, "ready"}};
        };
        c.start_regist = [this](const RegistRequest &request) {
            started.push_back(request);
            if (next_start == RegistStart::Started) {
                status.state = RegistState::Running;
                status.message = "Registering with " + request.host + "...";
                ++status.attempt;
            } else {
                status.state = RegistState::Failed;
                status.message = "Refused for a reason";
            }
            return next_start;
        };
        c.regist_status = [this] { return status; };
        c.import_hosts = [this](const std::vector<LanHost> &incoming) {
            ImportOutcome outcome;
            outcome.merge = merge_hosts_by_mac(hosts, incoming);
            if (outcome.merge.ok) {
                ++saves;
                outcome.saved = save_ok;
                if (save_ok) hosts = outcome.merge.hosts;
            }
            return outcome;
        };
        c.saved_account = [this] { return saved_account; };
        c.account_status = [this] { return account; };
        c.start_signin = [this](SigninRequest request) {
            signins.push_back(std::move(request));
            if (next_signin == SigninStart::Started) {
                account.state = SigninState::Running;
                ++account.attempt;
            }
            return next_signin;
        };
        c.sign_out = [this] {
            if (!sign_out_ok) return false;
            account.signed_in = false;
            account.state = SigninState::Idle;
            saved_account.reset();
            return true;
        };
        c.login_url = [this] { return login; };
        return c;
    }
};

HttpResponse call(LanSetupRoutes &routes, const char *method, const char *path,
                  const std::string &body = {}) {
    assert(routes.serves(method, path));
    return routes.handle(HttpRequest{method, path, body});
}

std::string host_json(const std::string &mac, const std::string &ip) {
    return R"({"nickname":"Den","mac":")" + mac + R"(","target":1000100,"ps5":true,"host":")" + ip +
           R"(","regist_key_hex":")" + kRegistHex + R"(","rp_key_hex":")" + kRpHex +
           R"(","rp_key_type":0})";
}

void assert_no_secrets(const std::string &body) {
    assert(!contains(body, kRegistHex) && !contains(body, kRpHex));
    assert(!contains(body, "fake-code") && !contains(body, "CAcGBQQDAgE="));
    assert(!contains(body, "1a2b3c4d") && !contains(body, kAccount) && !contains(body, "12345678"));
}

void serves_only_its_routes() {
    Fake fake;
    LanSetupRoutes routes(fake.context());
    assert(routes.serves("GET", "/") && routes.serves("GET", "/consoles"));
    assert(routes.serves("GET", "/regist/status") && routes.serves("POST", "/regist"));
    assert(routes.serves("POST", "/hosts/import"));
    assert(!routes.serves("POST", "/") && !routes.serves("GET", "/regist"));
    assert(!routes.serves("GET", "/setup") && !routes.serves("DELETE", "/consoles"));
    LanSetupRoutes moved(fake.context(), "/lan");
    assert(moved.serves("GET", "/lan") && !moved.serves("GET", "/"));

    const HttpResponse page = call(routes, "GET", "/");
    assert(page.code == 200 && page.content_type.rfind("text/html", 0) == 0);
    assert(contains(page.body, "Add a console"));
}

void lists_consoles_without_keys() {
    Fake fake;
    LanSetupRoutes routes(fake.context());
    assert(call(routes, "POST", "/hosts/import",
                R"({"version":1,"hosts":[)" + host_json("aa:bb:cc:dd:ee:01", "192.168.1.50") + "]}")
               .code == 200);
    const HttpResponse list = call(routes, "GET", "/consoles");
    assert(list.code == 200);
    assert(contains(list.body, R"("registered":[{)") && contains(list.body, "aa:bb:cc:dd:ee:01"));
    assert(contains(list.body, R"("state":"ready")") && contains(list.body, "PS5-STOCK"));
    assert_no_secrets(list.body);

    // A remote address arrives with an import, is kept, and is never echoed.
    std::string remote = host_json("aa:bb:cc:dd:ee:01", "192.168.1.50");
    remote.insert(remote.size() - 1, R"(,"remote_host":"Home.Example.NET")");
    const HttpResponse imported =
        call(routes, "POST", "/hosts/import", R"({"version":1,"hosts":[)" + remote + "]}");
    assert(imported.code == 200 && !contains(imported.body, "xample"));
    assert(fake.hosts.size() == 1 && fake.hosts[0].remote_host == "home.example.net");
    assert(!contains(call(routes, "GET", "/consoles").body, "xample"));
    std::string bad = host_json("aa:bb:cc:dd:ee:02", "192.168.1.51");
    bad.insert(bad.size() - 1, R"(,"remote_host":"no such host")");
    const HttpResponse refused =
        call(routes, "POST", "/hosts/import", R"({"version":1,"hosts":[)" + bad + "]}");
    assert(refused.code == 400 && contains(refused.body, "invalid_remote_host"));
    assert(!contains(refused.body, "no such host") && fake.hosts.size() == 1);
}

void registers_with_a_pin() {
    Fake fake;
    LanSetupRoutes routes(fake.context());
    const std::string good =
        R"({"host":"192.168.1.50","pin":"12345678","psn_account_id":")" + std::string(kAccount) + "\"}";
    HttpResponse started = call(routes, "POST", "/regist", good);
    assert(started.code == 202 && contains(started.body, R"("state":"running")"));
    assert(contains(started.body, R"("attempt":1)"));
    assert(fake.started.size() == 1 && fake.started[0].pin == 12345678);
    assert(fake.started[0].host == "192.168.1.50");
    assert_no_secrets(started.body);
    const HttpResponse status = call(routes, "GET", "/regist/status");
    assert(status.code == 200 && contains(status.body, R"("state":"running")"));

    // Bad bodies never reach the worker.
    for (const std::string &bad : {std::string(R"({"host":"192.168.1.50","pin":"1234","psn_account_id":"AQIDBAUGBwg="})"),
                                   std::string(R"({"host":"192.168.1.50","pin":"12345678","psn_account_id":"!!"})"),
                                   std::string(R"({"host":"127.0.0.1","pin":"12345678","psn_account_id":"AQIDBAUGBwg="})"),
                                   std::string("not json")}) {
        const HttpResponse refused = call(routes, "POST", "/regist", bad);
        assert(refused.code == 400 || refused.code == 413);
        assert(contains(refused.body, R"("status":)"));
        assert_no_secrets(refused.body);
    }
    assert(fake.started.size() == 1);

    fake.next_start = RegistStart::Busy;
    assert(call(routes, "POST", "/regist", good).code == 409);
    fake.next_start = RegistStart::AlreadyRegistered;
    HttpResponse already = call(routes, "POST", "/regist", good);
    assert(already.code == 409 && contains(already.body, "already_registered"));
    assert(contains(already.body, "Refused for a reason"));
    fake.next_start = RegistStart::Full;
    assert(contains(call(routes, "POST", "/regist", good).body, "too_many_hosts"));
    fake.next_start = RegistStart::Failed;
    HttpResponse failed = call(routes, "POST", "/regist", good);
    assert(failed.code == 500 && contains(failed.body, "start_failed"));
}

void imports_all_or_nothing() {
    Fake fake;
    LanSetupRoutes routes(fake.context());
    const std::string two = R"({"version":1,"hosts":[)" + host_json("aa:bb:cc:dd:ee:01", "192.168.1.50") +
                            "," + host_json("aa:bb:cc:dd:ee:02", "192.168.1.51") + "]}";
    HttpResponse imported = call(routes, "POST", "/hosts/import", two);
    assert(imported.code == 200 && contains(imported.body, R"("added":2)"));
    assert(fake.hosts.size() == 2);
    assert_no_secrets(imported.body);
    // Same consoles again: updated in place, not duplicated.
    imported = call(routes, "POST", "/hosts/import", two);
    assert(contains(imported.body, R"("updated":2)") && fake.hosts.size() == 2);

    // A short key rejects the whole body.
    std::string bad = two;
    bad.replace(bad.find(kRpHex), 2, "");
    const HttpResponse refused = call(routes, "POST", "/hosts/import", bad);
    assert(refused.code == 400 && fake.saves == 2);
    assert_no_secrets(refused.body);

    fake.save_ok = false;
    const HttpResponse unsaved = call(routes, "POST", "/hosts/import",
        R"({"version":1,"hosts":[)" + host_json("aa:bb:cc:dd:ee:03", "192.168.1.52") + "]}");
    assert(unsaved.code == 500 && contains(unsaved.body, "save_failed") && fake.hosts.size() == 2);

    // More than 32 consoles in total.
    fake.save_ok = true;
    for (int batch = 0; batch < 2; ++batch) {
        std::string body = R"({"version":1,"hosts":[)";
        for (int i = 0; i < 16; ++i) {
            char mac[18];
            std::snprintf(mac, sizeof(mac), "aa:bb:cc:dd:%02x:%02x", 0x10 + batch, i);
            body += (i ? "," : "") + host_json(mac, "192.168.2." + std::to_string(10 + i));
        }
        body += "]}";
        const HttpResponse response = call(routes, "POST", "/hosts/import", body);
        assert(response.code == (batch == 0 ? 200 : 400));
        if (batch == 1) assert(contains(response.body, "too_many_hosts"));
    }
    assert(fake.hosts.size() == 18);
}

void refuses_this_ps5_as_a_host() {
    assert(is_self_address("192.168.1.215", "192.168.1.215"));
    assert(is_self_address("127.0.0.1", "") && is_self_address("127.1.2.3", "192.168.1.215"));
    assert(!is_self_address("192.168.1.223", "192.168.1.215"));
    assert(!is_self_address("192.168.1.223", ""));
    Fake fake;
    LanSetupRoutes routes(fake.context());
    const HttpResponse regist = call(routes, "POST", "/regist",
        R"({"host":"192.168.1.215","pin":"12345678","psn_account_id":")" + std::string(kAccount) + "\"}");
    assert(regist.code == 400 && contains(regist.body, R"("status":"self_host")"));
    assert(contains(regist.body, "That is this PS5. Add the other console."));
    assert(fake.started.empty());
    const HttpResponse imported = call(routes, "POST", "/hosts/import",
        R"({"version":1,"hosts":[)" + host_json("aa:bb:cc:dd:ee:01", "192.168.1.50") + "," +
            host_json("aa:bb:cc:dd:ee:02", "192.168.1.215") + "]}");
    assert(imported.code == 400 && contains(imported.body, "self_host"));
    assert(fake.saves == 0 && fake.hosts.empty());
    assert_no_secrets(imported.body);
}

void registers_with_the_saved_account() {
    Fake fake;
    LanSetupRoutes routes(fake.context());
    const std::string body = R"({"host":"192.168.1.50","pin":"12345678","use_saved_account":true})";
    const HttpResponse none = call(routes, "POST", "/regist", body);
    assert(none.code == 409 && contains(none.body, "no_saved_account") && fake.started.empty());
    fake.saved_account = PsnAccountId{8, 7, 6, 5, 4, 3, 2, 1};
    const HttpResponse started = call(routes, "POST", "/regist", body);
    assert(started.code == 202 && fake.started.size() == 1);
    assert(fake.started[0].psn_account_id == *fake.saved_account);
    assert_no_secrets(started.body);
    // Exactly one source for the account ID.
    for (const std::string &bad :
         {R"({"host":"192.168.1.50","pin":"12345678","use_saved_account":true,"psn_account_id":")" +
              std::string(kAccount) + "\"}",
          std::string(R"({"host":"192.168.1.50","pin":"12345678","use_saved_account":1})"),
          std::string(R"({"host":"192.168.1.50","pin":"12345678","use_saved_account":false})"),
          std::string(R"({"host":"192.168.1.50","pin":"12345678"})")}) {
        const HttpResponse refused = call(routes, "POST", "/regist", bad);
        assert(refused.code == 400 && contains(refused.body, "invalid_account_id"));
        assert_no_secrets(refused.body);
    }
    assert(call(routes, "POST", "/regist",
                R"({"host":"192.168.1.215","pin":"12345678","use_saved_account":true})").code == 400);
    assert(fake.started.size() == 1);
}

// A context without the account hooks: none of the /account/* routes exist.
LanSetupContext without_psn(Fake &fake) {
    LanSetupContext c = fake.context();
    c.saved_account = nullptr;
    c.account_status = nullptr;
    c.start_signin = nullptr;
    c.sign_out = nullptr;
    c.login_url = nullptr;
    return c;
}

void needs_every_account_hook() {
    Fake fake;
    fake.saved_account = PsnAccountId{8, 7, 6, 5, 4, 3, 2, 1};  // must not be reachable
    LanSetupRoutes routes(without_psn(fake));
    for (const char *path : {"/account/status", "/account/login"}) assert(!routes.serves("GET", path));
    for (const char *path : {"/account/signin", "/account/signout"}) assert(!routes.serves("POST", path));
    assert(routes.handle(HttpRequest{"GET", "/account/login", ""}).code == 404);
    assert(routes.handle(HttpRequest{"POST", "/account/signout", "{}"}).code == 404);
    assert(fake.signins.empty());
    const HttpResponse saved = call(routes, "POST", "/regist",
                                    R"({"host":"192.168.1.50","pin":"12345678","use_saved_account":true})");
    assert(saved.code == 409 && contains(saved.body, "no_saved_account") && fake.started.empty());
}

// One page in every build: its PSN part stays hidden until /account/status
// says "Play over PSN" is on.
void serves_one_page() {
    Fake fake;
    LanSetupRoutes routes(fake.context());
    LanSetupRoutes plain(without_psn(fake));
    const std::string page = call(routes, "GET", "/").body;
    assert(page == call(plain, "GET", "/").body);
    assert(contains(page, "id=\"psn\" hidden") && contains(page, "id=\"signin\""));
    assert(contains(page, "Sign in with PSN"));
}

void psn_off_offers_no_sign_in() {
    Fake fake;
    LanSetupRoutes routes(fake.context());
    const HttpResponse status = call(routes, "GET", "/account/status");
    assert(status.code == 200 && contains(status.body, R"("enabled":false)"));
    assert(contains(status.body, R"("signed_in":false)"));
    const HttpResponse login = call(routes, "GET", "/account/login");
    assert(login.code == 409 && contains(login.body, "psn_off") && !contains(login.body, "oauth"));
    fake.next_signin = SigninStart::Off;
    const HttpResponse signin = call(routes, "POST", "/account/signin",
        R"({"redirect_url":"https://remoteplay.dl.playstation.net/remoteplay/redirect?code=fake-code"})");
    assert(signin.code == 409 && contains(signin.body, "psn_off") && contains(signin.body, "Settings"));
    assert_no_secrets(signin.body);
}

void signs_in_and_out_with_booleans_only() {
    Fake fake;
    fake.account.enabled = true;
    LanSetupRoutes routes(fake.context());
    assert(!routes.serves("GET", "/account/signin") && !routes.serves("POST", "/account/status"));
    assert(!routes.serves("POST", "/account/forget"));
    const HttpResponse login = call(routes, "GET", "/account/login");
    assert(login.code == 200 && contains(login.body, "/2.0/oauth/authorize"));
    fake.login.clear();
    assert(call(routes, "GET", "/account/login").code == 500);

    const std::string good =
        R"({"redirect_url":"https://remoteplay.dl.playstation.net/remoteplay/redirect?code=fake-code"})";
    const HttpResponse started = call(routes, "POST", "/account/signin", good);
    assert(started.code == 202 && contains(started.body, R"("state":"running")"));
    assert(contains(started.body, R"("attempt":1)"));
    assert(fake.signins.size() == 1);
    assert_no_secrets(started.body);
    const HttpResponse bad = call(routes, "POST", "/account/signin",
                                  R"({"redirect_url":"https://example.net/?code=fake-code"})");
    assert(bad.code == 400 && contains(bad.body, "invalid_redirect") && fake.signins.size() == 1);
    assert_no_secrets(bad.body);
    fake.next_signin = SigninStart::Busy;
    assert(call(routes, "POST", "/account/signin", good).code == 409);
    fake.next_signin = SigninStart::Failed;
    assert(call(routes, "POST", "/account/signin", good).code == 500);

    fake.account.signed_in = true;
    fake.account.state = SigninState::Done;
    fake.saved_account = PsnAccountId{8, 7, 6, 5, 4, 3, 2, 1};
    const HttpResponse status = call(routes, "GET", "/account/status");
    assert(status.code == 200 && contains(status.body, R"("signed_in":true)"));
    assert(contains(status.body, R"("enabled":true)"));
    assert_no_secrets(status.body);
    for (const char *field : {"account", "token", "refresh", "access", "user_id", "expiry"})
        assert(!contains(status.body, field));
    fake.sign_out_ok = false;
    assert(call(routes, "POST", "/account/signout", "{}").code == 409);
    fake.sign_out_ok = true;
    const HttpResponse out = call(routes, "POST", "/account/signout", "{}");
    assert(out.code == 200 && contains(out.body, R"("signed_in":false)"));
    assert(contains(out.body, R"("enabled":true)") && !fake.saved_account);
}

} // namespace

int main() {
    registers_with_the_saved_account();
    needs_every_account_hook();
    serves_one_page();
    psn_off_offers_no_sign_in();
    signs_in_and_out_with_booleans_only();
    serves_only_its_routes();
    lists_consoles_without_keys();
    registers_with_a_pin();
    imports_all_or_nothing();
    refuses_this_ps5_as_a_host();
    std::puts("test_lan_setup_routes: ok");
    return 0;
}
