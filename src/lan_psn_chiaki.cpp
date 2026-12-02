// SPDX-License-Identifier: GPL-3.0-or-later
// PsnBackend over libchiaki. ABI: only opaque handles, plain structs without a
// ChiakiStopPipe and ChiakiLog cross the library boundary (see CLAUDE.md).
#include "lan_psn_chiaki.hpp"

#if CLOUDPLAY_PS5
#include "app_log.hpp"
#include "http_trace_quiet.hpp"
#include "lan_psn_log_filter.hpp"

// holepunch.h uses INET6_ADDRSTRLEN without including its header.
#include <netinet/in.h>

#include <chiaki/log.h>
#include <chiaki/regist.h>
#include <chiaki/remote/holepunch.h>

#include <curl/curl.h>

#include <atomic>
#include <cstring>
#include <string>

extern "C" {
#include "../third_party/chiaki-cloud/lib/src/psn_transport.h"
struct curl_slist *cloudplay_psn_resolves(const char *url);
int ps5_socket_close(int socket_id);
}

namespace lanplay {
namespace {

using cloudplay::app_log;
using cloudplay::app_log_text;

static_assert(kPsnDeviceIdSize == sizeof(ChiakiHolepunchDeviceInfo::device_uid));
static_assert(kPsnDeviceNameSize == sizeof(ChiakiHolepunchDeviceInfo::device_name));
static_assert(kPsnLinkAccountSize == CHIAKI_PSN_ACCOUNT_ID_SIZE);

// chiaki's default of 250 probing sockets, used only behind a NAT with random
// ports, is more than this app may be allowed to open.
constexpr int kPortGuessingSockets = 64;
constexpr long kHttpDeadlineMs = 20000;
constexpr const char *kPsnUrls[] = {
    "https://auth.api.sonyentertainmentnetwork.com/",
    "https://web.np.playstation.com/",
    "https://mobile-pushcl.np.communication.playstation.net/",
};

void log_line(ChiakiLogLevel level, const char *message, void *) {
    const std::string safe = filter_psn_log(message ? message : "");
    if (safe.empty()) return;
    app_log_text("chiaki",
                 level == CHIAKI_LOG_ERROR     ? "error"
                 : level == CHIAKI_LOG_WARNING ? "warning"
                                               : "info",
                 " message=" + safe);
}

void init_log(ChiakiLog &log) {
    chiaki_log_init(&log, CHIAKI_LOG_INFO | CHIAKI_LOG_WARNING | CHIAKI_LOG_ERROR, log_line,
                    nullptr);
}

PsnStep step_of(const char *event, ChiakiErrorCode error) {
    app_log("lan", event, static_cast<int>(error));
    switch (error) {
    case CHIAKI_ERR_SUCCESS: return PsnStep::Ok;
    case CHIAKI_ERR_CANCELED: return PsnStep::Canceled;
    case CHIAKI_ERR_TIMEOUT:
    case CHIAKI_ERR_HOST_DOWN: return PsnStep::NoAnswer;
    case CHIAKI_ERR_HOST_UNREACH: return PsnStep::Unreachable;
    case CHIAKI_ERR_HTTP_NONOK: return PsnStep::Refused;
    case CHIAKI_ERR_NETWORK: return PsnStep::Network;
    default: return PsnStep::Failed;
    }
}

class ChiakiPsnLink final : public PsnLink {
public:
    explicit ChiakiPsnLink(const std::string &access_token) {
        init_log(log_);
        session_ = chiaki_holepunch_session_init(access_token.c_str(), &log_);
        if (session_)
            chiaki_holepunch_session_set_port_guessing_socks(session_, kPortGuessingSockets);
    }
    ~ChiakiPsnLink() override { close(); }

    bool valid() const { return session_ != nullptr; }

    PsnStep discover_gateway() override {
        // UPnP is a help, not a requirement: without it STUN finds the address.
        return step_of("internet_gateway", chiaki_holepunch_upnp_discover(session_));
    }
    PsnStep create() override {
        return step_of("internet_create", chiaki_holepunch_session_create(session_));
    }
    PsnStep create_offer() override {
        return step_of("internet_offer", holepunch_session_create_offer(session_));
    }
    PsnStep start(const std::array<uint8_t, kPsnDeviceIdSize> &device) override {
        return step_of("internet_start",
                       chiaki_holepunch_session_start(session_, device.data(),
                                                      CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5));
    }
    PsnStep punch_control() override {
        return step_of("internet_punch",
                       chiaki_holepunch_session_punch_hole(session_,
                                                           CHIAKI_HOLEPUNCH_PORT_TYPE_CTRL));
    }
    void cancel() override {
        if (session_) chiaki_holepunch_main_thread_cancel(session_, false);
    }
    void close() override {
        if (!session_ || released_.load()) return;
        // Set by a finished punch; only a chiaki session would close it.
        if (chiaki_socket_t *sock =
                chiaki_get_holepunch_sock(session_, CHIAKI_HOLEPUNCH_PORT_TYPE_CTRL);
            sock && !CHIAKI_SOCKET_IS_INVALID(*sock)) {
            (void)ps5_socket_close(*sock);
            *sock = CHIAKI_INVALID_SOCKET;
        }
        chiaki_holepunch_session_fini(session_);
        session_ = nullptr;
    }
    void *release() override {
        released_.store(true);
        return session_;
    }

private:
    ChiakiLog log_{};
    ChiakiHolepunchSession session_ = nullptr;
    std::atomic<bool> released_{false};
};

class ChiakiPsnBackend final : public PsnBackend {
public:
    ChiakiPsnBackend() { init_log(log_); }

    PsnHttpResult http(const PsnHttpCall &call) override {
        // Our HTTP client's diagnostics would log addresses; tokens travel here.
        const cloudplay::HttpTraceQuiet quiet;
        std::vector<const char *> headers;
        headers.reserve(call.headers.size());
        for (const std::string &header : call.headers) headers.push_back(header.c_str());
        PsnHttpRequest request{};
        request.method = call.post ? PSN_HTTP_POST : PSN_HTTP_GET;
        request.url = call.url.c_str();
        request.headers = headers.data();
        request.headers_count = headers.size();
        request.payload = call.body.empty() ? nullptr : call.body.data();
        request.payload_size = call.body.size();
        request.deadline_ms = kHttpDeadlineMs;
        PsnHttpReply reply{};
        PsnHttpResult result;
        if (psn_http_execute(nullptr, &request, &reply) != CHIAKI_ERR_SUCCESS) return result;
        result.connected = true;
        result.status = static_cast<int>(reply.status);
        if (reply.body) result.body.assign(reply.body, reply.body_size);
        psn_http_reply_clear(&reply);
        return result;
    }

    bool psn_reachable_by_dns() override {
        const cloudplay::HttpTraceQuiet quiet;
        for (const char *url : kPsnUrls) {
            curl_slist *addresses = cloudplay_psn_resolves(url);
            if (!addresses) return false;
            curl_slist_free_all(addresses);
        }
        return true;
    }

    PsnStep list_devices(const std::string &access_token,
                         std::vector<PsnDevice> &devices) override {
        ChiakiHolepunchDeviceInfo *list = nullptr;
        size_t count = 0;
        const PsnStep step = step_of(
            "internet_list", chiaki_holepunch_list_devices(access_token.c_str(),
                                                           CHIAKI_HOLEPUNCH_CONSOLE_TYPE_PS5, &list,
                                                           &count, &log_));
        if (step == PsnStep::Ok && list) {
            for (size_t index = 0; index < count; ++index) {
                PsnDevice device;
                // Not terminated when the name fills the field.
                device.name.assign(list[index].device_name,
                                   strnlen(list[index].device_name, kPsnDeviceNameSize));
                std::memcpy(device.uid.data(), list[index].device_uid, kPsnDeviceIdSize);
                device.remote_play_enabled = list[index].remoteplay_enabled;
                devices.push_back(std::move(device));
            }
        }
        if (list) chiaki_holepunch_free_device_list(&list);
        return step;
    }

    std::shared_ptr<PsnLink> open(const std::string &access_token) override {
        auto link = std::make_shared<ChiakiPsnLink>(access_token);
        if (!link->valid()) {
            app_log("lan", "internet_open_failed");
            return nullptr;
        }
        return link;
    }

private:
    ChiakiLog log_{};
};

} // namespace

std::shared_ptr<PsnBackend> make_chiaki_psn_backend() {
    return std::make_shared<ChiakiPsnBackend>();
}

} // namespace lanplay
#endif
