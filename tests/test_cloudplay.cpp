#include "cloud_catalog.hpp"
#include "cloud_access_setup.hpp"
#include "cloud_settings.hpp"
#include "credential_http.hpp"
#include "radio_input.hpp"
#include "recent_launches.hpp"

#include <arpa/inet.h>
#include <cassert>
#include <fcntl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cstdlib>
#include <string>

using namespace cloudplay;

static std::string http_exchange(CredentialHttpServer &server, const std::string &message) {
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    assert(fd >= 0);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(server.port());
    inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
    assert(connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) == 0);
    assert(send(fd, message.data(), message.size(), 0) ==
           static_cast<ssize_t>(message.size()));
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    std::string response;
    for (int index = 0; index < 1000; ++index) {
        server.poll();
        char buffer[512];
        const ssize_t count = recv(fd, buffer, sizeof(buffer), 0);
        if (count > 0) response.append(buffer, static_cast<size_t>(count));
        if (count == 0) break;
        usleep(1000);
    }
    close(fd);
    return response;
}

// Extra routes as the LanPlay build mounts them.
class EchoRoutes final : public HttpRoutes {
public:
    bool serves(std::string_view method, std::string_view path) const override {
        return (method == "GET" && (path == "/" || path == "/consoles")) ||
               (method == "POST" && path == "/regist");
    }
    HttpResponse handle(const HttpRequest &request) override {
        HttpResponse response;
        if (request.path == "/") {
            response.content_type = "text/html; charset=utf-8";
            response.body = "<p>Add a console</p>";
        } else if (request.path == "/regist") {
            response.code = 202;
            response.body = "{\"got\":" + std::to_string(request.body.size()) + "}";
        } else {
            response.body = "{\"registered\":[]}";
        }
        return response;
    }
};

static std::string request(CredentialHttpServer &server, const std::string &body) {
    return http_exchange(server, "POST /settings HTTP/1.1\r\nHost: localhost\r\n"
        "Content-Type: application/json\r\nContent-Length: " +
        std::to_string(body.size()) + "\r\n\r\n" + body);
}

int main() {
    char path[] = "/tmp/chiaki-cloud-test-XXXXXX";
    assert(mkdtemp(path));
    const std::string root(path);
    CloudSettingsStore settings_store(root + "/settings.json");
    CloudSettings settings;
    settings.ps5_cloud.game_language = "ru-RU";
    settings.ps5_cloud.bitrate_kbps = 25000;
    settings.ps_now.game_language = "en-US";
    settings.ps_now.resolution = 1440;
    settings.show_stream_stats = true;
    assert(!settings.touchpad_touch);  // only the touchpad click is sent unless turned on
    settings.touchpad_touch = true;
    assert(settings_store.save(settings));
    assert(!cloud_access_ready(settings));

    // Settings saved before the touchpad option existed load with touch forwarding off,
    // and a value that is not a boolean is rejected.
    const std::string pre_touchpad_json =
        R"({"service":"ps5_cloud","showStreamStats":false,)"
        R"("ps5Cloud":{"gameLanguage":"en-US","resolution":1080,"bitrateKbps":25000,)"
        R"("datacenter":"Auto","datacenters":[]},)"
        R"("psNow":{"gameLanguage":"en-US","resolution":1080,"bitrateKbps":20000,)"
        R"("datacenter":"Auto","datacenters":[]},)"
        R"("psnTokens":{"npsso":"","psn_auth_token":"","psn_refresh_token":"",)"
        R"("psn_auth_token_expiry":"","psn_account_id":""},"dnsResolves":{}})";
    CloudSettings pre_touchpad;
    pre_touchpad.touchpad_touch = true;
    assert(parse_cloud_settings_json(pre_touchpad_json, pre_touchpad));
    assert(!pre_touchpad.touchpad_touch);
    std::string bad_touchpad_json = pre_touchpad_json;
    bad_touchpad_json.insert(1, R"("touchpadTouch":"on",)");
    CloudSettings bad_touchpad;
    assert(!parse_cloud_settings_json(bad_touchpad_json, bad_touchpad));

    // With touch forwarding off a resting finger is never sent, but a physical click
    // still carries its contact so games can tell left- from right-half presses.
    radio_input_pad_state_t pad{};
    pad.touch_count = 1;
    assert(radio_input_forwarded_touch_count(&pad, true) == 1);
    assert(radio_input_forwarded_touch_count(&pad, false) == 0);
    pad.buttons = RADIO_INPUT_PAD_BUTTON_TOUCHPAD;
    assert(radio_input_forwarded_touch_count(&pad, false) == 1);
    pad.touch_count = 0;
    assert(radio_input_forwarded_touch_count(&pad, false) == 0);

    // Options + Triangle stands in for the PS button and is not forwarded itself.
    uint32_t buttons = RADIO_INPUT_PAD_BUTTON_OPTIONS | RADIO_INPUT_PAD_BUTTON_TRIANGLE | 0x4000U;
    assert(radio_input_take_ps_chord(&buttons));
    assert(buttons == 0x4000U);
    buttons = RADIO_INPUT_PAD_BUTTON_OPTIONS;
    assert(!radio_input_take_ps_chord(&buttons));
    assert(buttons == RADIO_INPUT_PAD_BUTTON_OPTIONS);

    CredentialHttpServer server(settings_store, settings);
    assert(server.start(0));
    const std::string page = http_exchange(server,
        "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n");
    assert(page.find("200 OK") != std::string::npos);
    assert(page.find("Cloud Play Setup") != std::string::npos);
    assert(page.find("dns.google/resolve") != std::string::npos);
    assert(page.find("whenever you want to refresh your tokens") != std::string::npos);

    Credentials expiry_check;
    assert(psn_token_expiry_state(expiry_check) == PsnTokenExpiryState::Missing);
    expiry_check.psn_auth_token_expiry = "2099-01-01 00:00:00 GMT+0";
    assert(psn_token_expiry_state(expiry_check) == PsnTokenExpiryState::Active);
    expiry_check.psn_auth_token_expiry = "2000-01-01 00:00:00 GMT+0";
    assert(psn_token_expiry_state(expiry_check) == PsnTokenExpiryState::Expired);
    expiry_check.psn_auth_token_expiry = "not-a-date";
    assert(psn_token_expiry_state(expiry_check) == PsnTokenExpiryState::Invalid);

    const std::string setup_json =
        R"({"redirectUrl":"https://remoteplay.dl.playstation.net/remoteplay/redirect?code=test-code","npsso":"test-npsso","dnsResolves":{)"
        R"("auth.api.sonyentertainmentnetwork.com":["203.0.113.9"],)"
        R"("psnow.playstation.com":["203.0.113.10"],)"
        R"("www.playstation.com":["203.0.113.11"],)"
        R"("commerce.api.np.km.playstation.net":["203.0.113.12"],)"
        R"("web.np.playstation.com":["203.0.113.13"],)"
        R"("accounts.api.playstation.com":["203.0.113.14"],)"
        R"("apollo2.dl.playstation.net":["203.0.113.15"],)"
        R"("vulcan.dl.playstation.net":["203.0.113.16"],)"
        R"("image.api.playstation.com":["203.0.113.17"],)"
        R"("gs2-sec.ww.prod.dl.playstation.net":["203.0.113.18"]}})";
    CloudSetupInput setup_input;
    assert(parse_cloud_setup_request(setup_json, setup_input));
    assert(setup_input.npsso == "test-npsso");
    assert(setup_input.dns_resolves.size() == 10);
    const std::string incomplete =
        R"({"psnTokens":{"npsso":"n","psn_auth_token":"a","psn_refresh_token":"r","psn_auth_token_expiry":"2099-01-01 00:00:00 GMT+0","psn_account_id":"i"},"dnsResolves":{}})";
    assert(request(server, incomplete).find("400 Bad Request") != std::string::npos);

    const std::string complete =
        R"({"psnTokens":{"npsso":"n","psn_auth_token":"a","psn_refresh_token":"r","psn_auth_token_expiry":"2099-01-01 00:00:00 GMT+0","psn_account_id":"i"},"dnsResolves":{)"
        R"("psnow.playstation.com":["203.0.113.10"],)"
        R"("www.playstation.com":["203.0.113.11"],)"
        R"("commerce.api.np.km.playstation.net":["203.0.113.12"],)"
        R"("web.np.playstation.com":["203.0.113.13"],)"
        R"("accounts.api.playstation.com":["203.0.113.14"],)"
        R"("apollo2.dl.playstation.net":["203.0.113.15"],)"
        R"("vulcan.dl.playstation.net":["203.0.113.16"],)"
        R"("image.api.playstation.com":["203.0.113.17"],)"
        R"("gs2-sec.ww.prod.dl.playstation.net":["203.0.113.18"]}})";
    const std::string reply = request(server, complete);
    assert(reply.find("200 OK") != std::string::npos);
    assert(reply.find("203.0.113.10") == std::string::npos);
    assert(cloud_access_ready(settings));
    assert(settings.ps5_cloud.game_language == "ru-RU");
    assert(settings.ps_now.game_language == "en-US");
    assert(server.status().find("Cloud access ready") != std::string::npos);
    const std::string page_after_setup = http_exchange(server,
        "GET / HTTP/1.1\r\nHost: localhost\r\n\r\n");
    assert(page_after_setup.find("200 OK") != std::string::npos);
    CloudSettings loaded;
    assert(settings_store.load(loaded));
    assert(cloud_access_ready(loaded));
    assert(loaded.show_stream_stats);
    assert(loaded.touchpad_touch);
    settings.psn_tokens.psn_auth_token_expiry = "2000-01-01 00:00:00 GMT+0";
    server.poll();
    assert(server.access_state() == CloudAccessState::Expired);
    assert(server.status().find("token expiry passed") != std::string::npos);
    assert(cloud_access_ready(settings));
    server.stop();

    const std::string catalog_json =
        R"({"nativeMode":false,"fallbackRegion":"PL","resolvedStoreLang":"pl","settledLocale":"pl-PL","games":[{"name":"Test Game","platform":"ps5","serviceType":"pscloud","streamIdentifier":"GAME-1","isOwned":true,"isPlayable":true}]})";
    std::vector<CloudGame> games;
    std::string error;
    CloudCatalogContext context;
    assert(parse_cloud_catalog(catalog_json, games, error, &context));
    assert(games.size() == 1 && games[0].identifier == "GAME-1");

    const std::string recent_path = root + "/recent.json";
    RecentLaunchStore recent_store(recent_path);
    std::vector<RecentLaunch> recent;
    record_recent_launch(recent, games[0], games[0]);
    assert(recent.size() == 1);
    assert(recent_launch_matches_game(recent[0], games[0]));
    assert(recent_store.save(recent));
    recent.clear();
    assert(recent_store.load(recent));
    assert(recent.size() == 1 && recent[0].variant_id == "GAME-1");

    // LAN build: the routes replace the Cloud Play setup endpoints.
    assert(is_lan_peer_ipv4(0xc0a80132) && is_lan_peer_ipv4(0x0a000001));
    assert(is_lan_peer_ipv4(0xac100001) && is_lan_peer_ipv4(0x7f000001));
    assert(is_lan_peer_ipv4(0xa9fe0101));
    assert(!is_lan_peer_ipv4(0x08080808) && !is_lan_peer_ipv4(0xac200001));
    assert(!is_lan_peer_ipv4(0x64400001));
    EchoRoutes routes;
    assert(server.start(0));
    server.set_routes(&routes, false);
    const std::string lan_page = http_exchange(server, "GET / HTTP/1.1\r\nHost: x\r\n\r\n");
    assert(lan_page.find("200 OK") != std::string::npos);
    assert(lan_page.find("Add a console") != std::string::npos);
    assert(lan_page.find("X-Frame-Options: DENY") != std::string::npos);
    assert(lan_page.find("Cloud Play Setup") == std::string::npos);
    assert(http_exchange(server, "GET /consoles?x=1 HTTP/1.1\r\n\r\n").find("registered") !=
           std::string::npos);
    assert(http_exchange(server, "GET /setup HTTP/1.1\r\n\r\n").find("404") != std::string::npos);
    assert(http_exchange(server, "GET /setup/status HTTP/1.1\r\n\r\n").find("404") !=
           std::string::npos);
    const std::string body = "{\"pin\":\"1\"}";
    const std::string posted = http_exchange(server, "POST /regist HTTP/1.1\r\n"
        "Content-Type: application/json\r\nContent-Length: " + std::to_string(body.size()) +
        "\r\n\r\n" + body);
    assert(posted.find("202 Accepted") != std::string::npos);
    assert(posted.find("{\"got\":" + std::to_string(body.size()) + "}") != std::string::npos);
    assert(http_exchange(server, "POST /regist HTTP/1.1\r\nContent-Type: text/plain\r\n"
                                 "Content-Length: 2\r\n\r\n{}").find("415") != std::string::npos);
    assert(http_exchange(server, "POST /regist HTTP/1.1\r\nContent-Type: application/json\r\n"
                                 "Content-Length: 70000\r\n\r\n{}").find("400") != std::string::npos);
    // Cloud build: routes first, Cloud Play endpoints still answer.
    server.set_routes(nullptr, true);
    assert(http_exchange(server, "GET / HTTP/1.1\r\n\r\n").find("Cloud Play Setup") !=
           std::string::npos);
    server.stop();

    unlink((root + "/settings.json").c_str());
    unlink(recent_path.c_str());
    rmdir(root.c_str());
    return 0;
}
