// SPDX-License-Identifier: GPL-3.0-or-later
// chiaki-backed DiscoveryTransport for the PS5 app.
//
// ABI: libchiaki is built with -DCHIAKI_PS5=1, app code is not, so every
// struct that embeds a ChiakiStopPipe (ChiakiDiscoveryThread, ChiakiRegist,
// ...) has a different layout here than in the library. This file therefore
// only allocates ChiakiDiscovery, ChiakiDiscoveryPacket and ChiakiLog, which
// contain no stop pipe, and runs its own receive loop instead of
// chiaki_discovery_thread_start.
#include "lan_discovery.hpp"
#include "app_log.hpp"

#include <chiaki/discovery.h>
#include <chiaki/log.h>

#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>

#include <cerrno>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

namespace lanplay {
namespace {

static_assert(static_cast<int>(ReplyState::Unknown) == CHIAKI_DISCOVERY_HOST_STATE_UNKNOWN);
static_assert(static_cast<int>(ReplyState::Ready) == CHIAKI_DISCOVERY_HOST_STATE_READY);
static_assert(static_cast<int>(ReplyState::Standby) == CHIAKI_DISCOVERY_HOST_STATE_STANDBY);
static_assert(kDiscoveryPortPs5 == CHIAKI_DISCOVERY_PORT_PS5);
static_assert(kDiscoveryPortPs4 == CHIAKI_DISCOVERY_PORT_PS4);

constexpr size_t kDatagramSize = 512;       // same buffer as chiaki's discovery thread
constexpr int kMaxDatagramsPerReceive = 32;
constexpr unsigned kMaxChiakiLogLines = 8;

sockaddr_in ipv4_sockaddr(uint32_t address, uint16_t port) {
    sockaddr_in result{};
#ifndef __linux__
    result.sin_len = sizeof(result);
#endif
    result.sin_family = AF_INET;
    result.sin_port = htons(port);
    result.sin_addr.s_addr = htonl(address);
    return result;
}

ChiakiDiscoveryPacket srch_packet(bool ps5) {
    ChiakiDiscoveryPacket packet{};
    packet.cmd = CHIAKI_DISCOVERY_CMD_SRCH;
    packet.protocol_version = const_cast<char *>(ps5 ? CHIAKI_DISCOVERY_PROTOCOL_VERSION_PS5
                                                     : CHIAKI_DISCOVERY_PROTOCOL_VERSION_PS4);
    return packet;
}

class ChiakiDiscoveryTransport final : public DiscoveryTransport {
public:
    ChiakiDiscoveryTransport() {
        // Errors only: chiaki's discovery error texts carry no addresses or
        // keys; verbose lines would name the broadcast address.
        chiaki_log_init(&log_, CHIAKI_LOG_ERROR, forward_log, this);
    }
    ~ChiakiDiscoveryTransport() override { close(); }

    int open() override {
        close();
        flush_log();
        ChiakiErrorCode error = chiaki_discovery_init(&broadcast_, &log_, AF_INET);
        if (error != CHIAKI_ERR_SUCCESS) return error;
        broadcast_open_ = true;
        error = chiaki_discovery_init(&unicast_, &log_, AF_INET);
        if (error != CHIAKI_ERR_SUCCESS) {
            close();
            return error;
        }
        unicast_open_ = true;
        return 0;
    }

    void close() override {
        if (unicast_open_) chiaki_discovery_fini(&unicast_);
        if (broadcast_open_) chiaki_discovery_fini(&broadcast_);
        unicast_open_ = false;
        broadcast_open_ = false;
    }

    BroadcastSendResult send_broadcast() override {
        // Both console types, like chiaki's discovery service. The result is
        // the PS5 send's; a PS4 console is an extra.
        (void)send_broadcast_to(false);
        return send_broadcast_to(true);
    }

    BroadcastSendResult send_broadcast_to(bool ps5) {
        BroadcastSendResult result;
        if (!broadcast_open_) return result;
        ChiakiDiscoveryPacket packet = srch_packet(ps5);
        sockaddr_in target = ipv4_sockaddr(
            INADDR_BROADCAST, ps5 ? CHIAKI_DISCOVERY_PORT_PS5 : CHIAKI_DISCOVERY_PORT_PS4);
        // chiaki on FreeBSD (the PS5 target defines __FreeBSD__) sends one
        // directed broadcast per interface found with getifaddrs.
        errno = 0;
        if (chiaki_discovery_send(&broadcast_, &packet, reinterpret_cast<sockaddr *>(&target),
                                  sizeof(target)) == CHIAKI_ERR_SUCCESS) {
            result.sent = true;
            result.path = 1;
            return result;
        }
        result.error = errno;
        // Upstream's behaviour on every other OS: one limited broadcast.
        char buffer[kDatagramSize];
        const int length = chiaki_discovery_packet_fmt(buffer, sizeof(buffer), &packet);
        if (length <= 0 || static_cast<size_t>(length) >= sizeof(buffer)) return result;
        if (sendto(broadcast_.socket, buffer, static_cast<size_t>(length) + 1, 0,
                   reinterpret_cast<sockaddr *>(&target), sizeof(target)) >= 0) {
            result.sent = true;
            result.path = 2;
        } else if (errno != 0) {
            result.error = errno;
        }
        return result;
    }

    bool send_probe(uint32_t address, bool ps5) override {
        if (!unicast_open_) return false;
        ChiakiDiscoveryPacket packet = srch_packet(ps5);
        sockaddr_in target =
            ipv4_sockaddr(address, ps5 ? CHIAKI_DISCOVERY_PORT_PS5 : CHIAKI_DISCOVERY_PORT_PS4);
        return chiaki_discovery_send(&unicast_, &packet, reinterpret_cast<sockaddr *>(&target),
                                     sizeof(target)) == CHIAKI_ERR_SUCCESS;
    }

    int send_wake(const std::string &host, uint64_t credential, bool ps5) override {
        // Same call as chiaki-ng's DiscoveryManager::SendWakeup.
        return chiaki_discovery_wakeup(&log_, unicast_open_ ? &unicast_ : nullptr, host.c_str(),
                                       credential, ps5);
    }

    bool receive(uint64_t timeout_ms, std::vector<DiscoveryDatagram> &out) override {
        flush_log();  // chiaki errors from the last sends, outside the send lock
        if (!broadcast_open_ || !unicast_open_) return false;
        uint64_t wait_ms = timeout_ms;
        for (int count = 0; count < kMaxDatagramsPerReceive; ++count) {
            fd_set readable;
            FD_ZERO(&readable);
            FD_SET(broadcast_.socket, &readable);
            FD_SET(unicast_.socket, &readable);
            timeval timeout{};
            timeout.tv_sec = static_cast<decltype(timeout.tv_sec)>(wait_ms / 1000);
            timeout.tv_usec = static_cast<decltype(timeout.tv_usec)>((wait_ms % 1000) * 1000);
            const int maximum = broadcast_.socket > unicast_.socket ? broadcast_.socket
                                                                    : unicast_.socket;
            const int ready = select(maximum + 1, &readable, nullptr, nullptr, &timeout);
            if (ready == 0) return true;
            if (ready < 0) return errno == EINTR;
            if (FD_ISSET(broadcast_.socket, &readable) && !read_one(broadcast_.socket, true, out))
                return false;
            if (FD_ISSET(unicast_.socket, &readable) && !read_one(unicast_.socket, false, out))
                return false;
            wait_ms = 0;  // drain what is queued, then return
        }
        return true;
    }

private:
    // False only on a real socket error.
    static bool read_one(int socket_id, bool via_broadcast, std::vector<DiscoveryDatagram> &out) {
        char buffer[kDatagramSize];
        sockaddr_in from{};
        socklen_t from_size = sizeof(from);
        const auto count = recvfrom(socket_id, buffer, sizeof(buffer) - 1, 0,
                                    reinterpret_cast<sockaddr *>(&from), &from_size);
        if (count < 0) return errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK;
        if (count == 0 || from.sin_family != AF_INET) return true;
        DiscoveryDatagram datagram;
        datagram.payload.assign(buffer, static_cast<size_t>(count));
        datagram.sender = ntohl(from.sin_addr.s_addr);
        datagram.sender_port = ntohs(from.sin_port);
        datagram.via_broadcast = via_broadcast;
        out.push_back(std::move(datagram));
        return true;
    }

    // Buffers chiaki's error lines: they arrive in the middle of a send (with
    // errno still meaningful to the caller), and the debug.log write is done
    // later by flush_log() from receive().
    static void forward_log(ChiakiLogLevel, const char *message, void *user) {
        const int saved_errno = errno;
        auto *self = static_cast<ChiakiDiscoveryTransport *>(user);
        {
            std::lock_guard<std::mutex> lock(self->log_mutex_);
            if (self->log_lines_ < kMaxChiakiLogLines) {
                ++self->log_lines_;
                std::string safe = message ? message : "";
                if (safe.size() > 160) safe.resize(160);
                self->pending_log_.push_back(std::move(safe));
            }
        }
        errno = saved_errno;
    }

    void flush_log() {
        std::vector<std::string> lines;
        {
            std::lock_guard<std::mutex> lock(log_mutex_);
            lines.swap(pending_log_);
        }
        for (const std::string &line : lines)
            cloudplay::app_log_text("lan", "chiaki_discovery_error", " " + line);
    }

    ChiakiLog log_{};
    ChiakiDiscovery broadcast_{};
    ChiakiDiscovery unicast_{};
    bool broadcast_open_ = false;
    bool unicast_open_ = false;
    std::mutex log_mutex_;
    unsigned log_lines_ = 0;
    std::vector<std::string> pending_log_;
};

} // namespace

std::unique_ptr<DiscoveryTransport> make_chiaki_discovery_transport() {
    return std::make_unique<ChiakiDiscoveryTransport>();
}

std::optional<uint32_t> resolve_ipv4_name(const std::string &name) {
    // The socket shim's getaddrinfo asks the PS5 resolver (IPv4 only, about
    // 5 s per try). Nothing here is logged: the name and its address are the
    // user's home connection.
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo *found = nullptr;
    if (getaddrinfo(name.c_str(), nullptr, &hints, &found) != 0 || !found) return std::nullopt;
    std::optional<uint32_t> address;
    for (const addrinfo *entry = found; entry && !address; entry = entry->ai_next) {
        if (entry->ai_family != AF_INET || !entry->ai_addr ||
            entry->ai_addrlen < static_cast<socklen_t>(sizeof(sockaddr_in)))
            continue;
        address = ntohl(reinterpret_cast<const sockaddr_in *>(entry->ai_addr)->sin_addr.s_addr);
    }
    freeaddrinfo(found);
    return address;
}

} // namespace lanplay
