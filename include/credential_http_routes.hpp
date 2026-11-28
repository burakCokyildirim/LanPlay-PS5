// SPDX-License-Identifier: GPL-3.0-or-later
// Extra routes for CredentialHttpServer (LanPlay "Add console" page).
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace cloudplay {

// A complete request: POST bodies were checked (JSON, <= 64 KiB) by the server.
struct HttpRequest {
    std::string_view method;
    std::string_view path;
    std::string_view body;
};

struct HttpResponse {
    int code = 200;
    std::string content_type = "application/json";
    std::string body;
};

class HttpRoutes {
public:
    virtual ~HttpRoutes() = default;
    virtual bool serves(std::string_view method, std::string_view path) const = 0;
    virtual HttpResponse handle(const HttpRequest &request) = 0;
};

const char *http_reason(int code);

// True for peers on the local network: RFC 1918, link-local and loopback
// (host byte order). The setup server closes every other connection.
bool is_lan_peer_ipv4(uint32_t address);

} // namespace cloudplay
