// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_setup_routes.hpp"
#include "add_console_page.hpp"
#include "app_log.hpp"

#include <nlohmann/json.hpp>

#include <utility>

namespace lanplay {
namespace {

using cloudplay::HttpResponse;

HttpResponse json_response(int code, std::string body) {
    HttpResponse response;
    response.code = code;
    response.body = std::move(body);
    if (response.body.empty() || response.body.back() != '\n') response.body += '\n';
    return response;
}

HttpResponse status_response(int code, const char *status, const std::string &message) {
    return json_response(code, nlohmann::json{{"status", status}, {"message", message}}.dump());
}

} // namespace

LanSetupRoutes::LanSetupRoutes(LanSetupContext context, std::string page_path)
    : context_(std::move(context)), page_path_(std::move(page_path)) {}

bool LanSetupRoutes::serves(std::string_view method, std::string_view path) const {
    if (method == "GET")
        return path == page_path_ || path == "/consoles" || path == "/regist/status";
    if (method == "POST") return path == "/regist" || path == "/hosts/import";
    return false;
}

HttpResponse LanSetupRoutes::handle(const cloudplay::HttpRequest &request) {
    if (request.method == "GET" && request.path == page_path_) {
        HttpResponse page;
        page.content_type = "text/html; charset=utf-8";
        page.body = add_console_page();
        return page;
    }
    if (request.method == "GET" && request.path == "/consoles")
        return json_response(200, consoles_json(context_.registered(), context_.discovered()));
    if (request.method == "GET" && request.path == "/regist/status")
        return json_response(200, regist_status_json(context_.regist_status()));
    if (request.method == "POST" && request.path == "/regist") return regist(request.body);
    if (request.method == "POST" && request.path == "/hosts/import") return import(request.body);
    return status_response(404, "not_found", "Not found.");
}

bool LanSetupRoutes::is_self(const std::string &host) const {
    return is_self_address(host, context_.local_ip ? context_.local_ip() : std::string());
}

HttpResponse LanSetupRoutes::refuse_self() {
    cloudplay::app_log("lan", "self_host_refused", 1);
    return json_response(400, validation_error_json(self_host_error()));
}

HttpResponse LanSetupRoutes::regist(std::string_view body) {
    const Validated<RegistRequest> parsed = parse_regist_request(body);
    if (!parsed.ok())
        return json_response(parsed.error.http_status, validation_error_json(parsed.error));
    if (is_self(parsed.value->host)) return refuse_self();
    switch (context_.start_regist(*parsed.value)) {
    case RegistStart::Started:
        return json_response(202, regist_status_json(context_.regist_status()));
    case RegistStart::Busy:
        return status_response(409, "busy", "A registration is already running. Wait for it to finish.");
    case RegistStart::AlreadyRegistered:
        return status_response(409, "already_registered", context_.regist_status().message);
    case RegistStart::Full:
        return status_response(409, "too_many_hosts", context_.regist_status().message);
    case RegistStart::Failed:
        break;
    }
    return status_response(500, "start_failed", context_.regist_status().message);
}

HttpResponse LanSetupRoutes::import(std::string_view body) {
    const Validated<std::vector<LanHost>> parsed = parse_hosts_import(body);
    if (!parsed.ok())
        return json_response(parsed.error.http_status, validation_error_json(parsed.error));
    for (const LanHost &host : *parsed.value)
        if (is_self(host.host)) return refuse_self();
    const ImportOutcome outcome = context_.import_hosts(*parsed.value);
    if (!outcome.merge.ok) return json_response(400, import_result_json(outcome.merge));
    if (!outcome.saved)
        return status_response(500, "save_failed", "The PS5 could not save the consoles. Try again.");
    cloudplay::app_log("lan", "hosts_imported", static_cast<int>(outcome.merge.added));
    return json_response(200, import_result_json(outcome.merge));
}

} // namespace lanplay
