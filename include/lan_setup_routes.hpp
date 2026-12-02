// SPDX-License-Identifier: GPL-3.0-or-later
// The "Add console" endpoints of the setup HTTP server (docs/ARCHITECTURE.md,
// "Setup page endpoints"). Served from CredentialHttpServer::poll() on the UI
// thread. The app state comes in through LanSetupContext, so the routes stay
// host-testable. No response carries a key, the PIN or the account ID.
#pragma once

#include "credential_http_routes.hpp"
#include "lan_account.hpp"
#include "lan_host_import.hpp"
#include "lan_hosts.hpp"
#include "lan_regist.hpp"

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace lanplay {

struct ImportOutcome {
    MergeResult merge;
    bool saved = false;  // lan_hosts.json written (only tried when merge.ok)
};

struct LanSetupContext {
    // This PS5's own LAN address (empty when unknown): never a console to add.
    std::function<std::string()> local_ip;
    std::function<std::vector<LanHost>()> registered;
    std::function<std::vector<ConsoleSummary>()> discovered;
    std::function<RegistStart(const RegistRequest &)> start_regist;
    std::function<RegistStatus()> regist_status;
    // Merges `hosts` by MAC into the saved list and writes it atomically.
    std::function<ImportOutcome(const std::vector<LanHost> &)> import_hosts;
    // "Play over PSN" (LanAccount). The /account/* routes exist only when all
    // of these are set; they answer with booleans and messages, never with the
    // account or a token. The signed-in account ID never leaves the app.
    std::function<std::optional<PsnAccountId>()> saved_account;
    std::function<AccountStatus()> account_status;
    std::function<SigninStart(SigninRequest)> start_signin;
    std::function<bool()> sign_out;
    std::function<std::string()> login_url;  // Sony's sign-in page
};

class LanSetupRoutes final : public cloudplay::HttpRoutes {
public:
    // `page_path` serves add_console_page(): "/" in the LAN build.
    explicit LanSetupRoutes(LanSetupContext context, std::string page_path = "/");

    bool serves(std::string_view method, std::string_view path) const override;
    cloudplay::HttpResponse handle(const cloudplay::HttpRequest &request) override;

private:
    cloudplay::HttpResponse regist(std::string_view body);
    bool is_self(const std::string &host) const;
    cloudplay::HttpResponse refuse_self();
    cloudplay::HttpResponse import(std::string_view body);
    cloudplay::HttpResponse login();
    cloudplay::HttpResponse signin(std::string_view body);
    cloudplay::HttpResponse sign_out();
    bool psn_signin() const;

    LanSetupContext context_;
    std::string page_path_;
};

} // namespace lanplay
