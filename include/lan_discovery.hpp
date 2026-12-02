// SPDX-License-Identifier: GPL-3.0-or-later
// LAN discovery, wake and IP healing (phase 03). A worker thread probes every
// kDiscoveryProbeIntervalMs: one broadcast SRCH each to 255.255.255.255:9302
// (PS5) and :987 (PS4), and a unicast SRCH to every known host IPv4, from two separate sockets so a reply
// tells which probe it answers (STATUS.md A3). Unicast keeps the states right
// when broadcast does not work.
//
// Remote address (LanHost::remote_host): a console that has not answered on
// the LAN for kRemoteProbeAfterMs is also probed there, through the home
// router's forwarded 9302 (987 for PS4). Names are resolved on the worker
// thread (DiscoveryOptions::resolve, never under a lock) and looked up again
// every kRemoteResolveIntervalMs. Remote replies set HostStatus::remote and a
// wake goes the same way; they never heal or rewrite the LAN address and are
// never offered to the setup page.
//
// UI thread usage (all calls are non-blocking except stop()):
//   service.start(load_lan_hosts().hosts);      // Consoles view first shown
//   auto snap = service.snapshot();              // every frame or so
//   service.wake(i);                             // Triangle / Cross on Standby
//   service.pause(); ... service.resume();       // around streams
//   service.host(i);                             // healed copy to stream with
//
// Log events (component "lan"): discovery_started, discovery_stopped,
// discovery_paused, discovery_resumed, discovery_socket_failed,
// discovery_broadcast_send, discovery_broadcast_ok, discovery_probe_failed,
// discovery_unregistered_console, discovery_socket_error, host_state, wake_sent, wake_dropped, wake_invalid_key, wake_invalid_address,
// host_ready, wake_timeout, host_ip_updated, remote_lookup. No event carries
// an IP address, a MAC, a remote name or key material: the remote side shows
// only as " remote=1".
#pragma once

#include "lan_discovery_model.hpp"
#include "lan_hosts.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lanplay {

// One datagram read by a transport.
struct DiscoveryDatagram {
    std::string payload;
    uint32_t sender = 0;         // IPv4, host byte order
    uint16_t sender_port = 0;    // replies come from 9302 (PS5) or 987 (PS4)
    bool via_broadcast = false;  // arrived on the broadcast probe socket
};

struct BroadcastSendResult {
    bool sent = false;
    int path = 0;   // 1: per-interface broadcast (chiaki), 2: 255.255.255.255 fallback
    int error = 0;  // errno of the failed attempt, 0 if none
};

// Network side, so the service can be tested without sockets. The PS5
// implementation wraps chiaki's discovery API (lan_discovery_chiaki.cpp).
// All calls come from the service's worker thread.
class DiscoveryTransport {
public:
    virtual ~DiscoveryTransport() = default;
    // Opens the broadcast and the unicast socket. 0 or a ChiakiErrorCode.
    virtual int open() = 0;
    virtual void close() = 0;
    virtual BroadcastSendResult send_broadcast() = 0;
    virtual bool send_probe(uint32_t address, bool ps5) = 0;
    // WAKEUP packet to `host`. 0 or a ChiakiErrorCode.
    virtual int send_wake(const std::string &host, uint64_t credential, bool ps5) = 0;
    // Waits up to `timeout_ms` for datagrams on both sockets and appends them.
    // False on a socket error: the service then reopens after a delay.
    virtual bool receive(uint64_t timeout_ms, std::vector<DiscoveryDatagram> &out) = 0;
};

// chiaki-backed transport; only built into the PS5 app.
std::unique_ptr<DiscoveryTransport> make_chiaki_discovery_transport();
// IPv4 of a DNS name through getaddrinfo (the socket shim's resolver);
// blocks for up to its timeout. Only built into the PS5 app.
std::optional<uint32_t> resolve_ipv4_name(const std::string &name);

struct DiscoveryOptions {
    std::string hosts_path = kLanHostsPath;  // IP healing rewrites this file
    // Milliseconds of a monotonic clock. Default: std::chrono::steady_clock.
    std::function<uint64_t()> clock;
    // Default: make_chiaki_discovery_transport() on PS5, none on host builds.
    std::function<std::unique_ptr<DiscoveryTransport>()> transport_factory;
    // Remote name -> IPv4 (host byte order), blocking; called on the worker
    // thread only. Default: resolve_ipv4_name on PS5, none (no answer) on
    // host builds.
    std::function<std::optional<uint32_t>(const std::string &name)> resolve;
    // Default: cloudplay::app_log_text("lan", event, detail).
    std::function<void(const char *event, const std::string &detail)> log;
    // Longest receive wait per worker iteration; bounds pause/wake latency.
    uint64_t max_wait_ms = 100;
};

struct DiscoverySnapshot {
    uint64_t now_ms = 0;    // service clock when taken; age = now_ms - last_seen_ms
    uint64_t revision = 0;  // changes whenever `hosts` changes
    bool running = false;   // between start() and stop()
    bool paused = false;    // no discovery traffic
    bool listening = false; // discovery sockets are open
    std::vector<HostStatus> hosts;  // same order as the list given to start()/set_hosts()
    // Every console that answered recently, registered or not (setup page).
    std::vector<DiscoveredConsole> discovered;
};

class DiscoveryService {
public:
    explicit DiscoveryService(DiscoveryOptions options);
    DiscoveryService();
    ~DiscoveryService();
    DiscoveryService(const DiscoveryService &) = delete;
    DiscoveryService &operator=(const DiscoveryService &) = delete;

    // Starts discovering `hosts` (keys are kept for wake and host()). With
    // `spawn_worker` false nothing runs until step() is called (host tests).
    bool start(std::vector<LanHost> hosts, bool spawn_worker = true);
    // Stops and joins the worker (up to max_wait_ms plus one send or log write).
    void stop();
    // No probes are sent after pause() returns; the worker closes the
    // sockets and logs discovery_paused. resume() reopens them.
    void pause();
    void resume();
    // New host list after lan_hosts.json changed. Queued wakes are dropped.
    void set_hosts(std::vector<LanHost> hosts);
    // This PS5's own address (host byte order, 0 = unknown). Its own replies
    // and loopback senders are ignored, so it is never listed or matched.
    void set_self_address(uint32_t address);
    // Queues a WAKEUP for host `index`, to its LAN address or, while it shows
    // at its remote address, to that one. The snapshot shows Waking/Pending at
    // once; then Succeeded (Ready seen), TimedOut (kWakeTimeoutMs) or Failed.
    // False if not running, paused or `index` is out of range.
    bool wake(size_t index);

    DiscoverySnapshot snapshot() const;
    // Current copy of a host, including a healed address. Holds keys.
    std::optional<LanHost> host(size_t index) const;

    // One worker iteration: receives for at most `wait_ms`. The worker thread
    // calls this in a loop; host tests call it directly. Returns false when it
    // did not wait on the network (paused, or no sockets).
    bool step(uint64_t wait_ms);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lanplay
