// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_discovery.hpp"
#include "app_log.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>
#include <utility>

namespace lanplay {
namespace {

constexpr uint64_t kReopenDelayMs = 5000;
constexpr unsigned kMaxSocketFailureLogs = 3;
constexpr unsigned kMaxBroadcastSendLogs = 4;

uint64_t steady_now_ms() {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                     std::chrono::steady_clock::now().time_since_epoch())
                                     .count());
}

void wipe_keys(LanHost &host) {
    volatile uint8_t *regist = host.regist_key.data();
    volatile uint8_t *morning = host.morning.data();
    for (size_t i = 0; i < kLanKeySize; ++i) {
        regist[i] = 0;
        morning[i] = 0;
    }
}

std::string host_detail(size_t index) {
    return " host=" + std::to_string(index);
}

DiscoveryOptions with_defaults(DiscoveryOptions options) {
    if (!options.clock) options.clock = steady_now_ms;
    if (!options.log) {
        options.log = [](const char *event, const std::string &detail) {
            cloudplay::app_log_text("lan", event, detail);
        };
    }
#if CLOUDPLAY_PS5
    if (!options.transport_factory) options.transport_factory = make_chiaki_discovery_transport;
    if (!options.resolve) options.resolve = resolve_ipv4_name;
#endif
    if (options.max_wait_ms == 0) options.max_wait_ms = 1;
    return options;
}

} // namespace

struct DiscoveryService::Impl {
    explicit Impl(DiscoveryOptions value) : options(with_defaults(std::move(value))) {}

    DiscoveryOptions options;

    // Shared with the UI thread.
    mutable std::mutex mutex;
    std::vector<LanHost> hosts;  // keys included
    bool hosts_changed = false;
    std::vector<size_t> wake_queue;
    DiscoverySnapshot published;
    bool running = false;
    std::atomic<bool> paused{false};
    std::atomic<uint32_t> self_address{0};
    std::atomic<bool> stop_requested{false};
    // Held around every probe burst, so pause() can wait out one in flight.
    std::mutex send_mutex;

    // Worker only (or the step() caller in tests).
    std::unique_ptr<DiscoveryTransport> transport;
    DiscoveryModel model;
    DiscoveredConsoles discovered;
    BroadcastVerdict verdict;
    bool transport_open = false;
    bool started_logged = false;
    bool pause_logged = false;
    bool unregistered_logged = false;
    bool probe_failure_logged = false;
    unsigned socket_failure_logs = 0;
    unsigned broadcast_send_logs = 0;
    int last_broadcast_outcome = 0;
    uint64_t next_probe_ms = 0;
    uint64_t next_open_ms = 0;

    std::thread worker;

    void log(const char *event, const std::string &detail = {}) const { options.log(event, detail); }

    void close_transport() {
        if (!transport_open) return;
        transport->close();
        transport_open = false;
    }

    void run() {
        while (!stop_requested.load()) {
            if (!step(options.max_wait_ms))
                std::this_thread::sleep_for(std::chrono::milliseconds(options.max_wait_ms));
        }
        close_transport();
        log("discovery_stopped");
    }

    bool step(uint64_t wait_ms);
    void fail_wakes(const std::vector<size_t> &wakes, uint64_t now, std::vector<ModelEvent> &events);
    void send_wake(size_t index, uint64_t now, std::vector<ModelEvent> &events);
    void resolve_remote(uint64_t now);
    void send_probes(uint64_t now);
    void log_broadcast_send(const BroadcastSendResult &result);
    void handle_datagram(const DiscoveryDatagram &datagram, uint64_t now,
                         std::vector<ModelEvent> &events);
    void handle_events(const std::vector<ModelEvent> &events);
    void publish();
};

bool DiscoveryService::Impl::step(uint64_t wait_ms) {
    std::vector<ModelEvent> events;
    uint64_t now = options.clock();
    std::vector<size_t> wakes;
    {
        std::lock_guard<std::mutex> lock(mutex);
        if (!running) return false;
        if (hosts_changed) {
            model.set_hosts(hosts, now);
            hosts_changed = false;
        }
        wakes.swap(wake_queue);
    }
    if (!started_logged) {
        started_logged = true;
        log("discovery_started", " result=" + std::to_string(model.size()));
    }

    if (paused.load()) {
        close_transport();
        discovered.clear();
        if (!pause_logged) {
            pause_logged = true;
            log("discovery_paused");
        }
        fail_wakes(wakes, now, events);
        handle_events(events);
        publish();
        return false;
    }
    if (pause_logged) {
        pause_logged = false;
        log("discovery_resumed");
        model.restart_window(now);
        verdict.on_resume();
        next_probe_ms = now;
    }

    if (!transport_open) {
        const int error = now >= next_open_ms ? transport->open() : -1;
        if (error != 0) {
            if (now >= next_open_ms) {
                next_open_ms = now + kReopenDelayMs;
                if (socket_failure_logs < kMaxSocketFailureLogs) {
                    ++socket_failure_logs;
                    log("discovery_socket_failed", " result=" + std::to_string(error));
                }
            }
            fail_wakes(wakes, now, events);
            model.tick(now, events);
            handle_events(events);
            publish();
            return false;
        }
        transport_open = true;
        next_probe_ms = now;
    }

    for (const size_t index : wakes) send_wake(index, now, events);
    if (now >= next_probe_ms) {
        resolve_remote(now);
        send_probes(now);
        next_probe_ms = now + kDiscoveryProbeIntervalMs;
    }

    std::vector<DiscoveryDatagram> datagrams;
    const bool received = transport->receive(
        std::min(wait_ms, next_probe_ms > now ? next_probe_ms - now : 0), datagrams);
    now = options.clock();
    if (!received) {
        // A dead socket (e.g. link down) would make every receive return at
        // once: reopen after a delay instead of spinning.
        close_transport();
        next_open_ms = now + kReopenDelayMs;
        if (socket_failure_logs < kMaxSocketFailureLogs) {
            ++socket_failure_logs;
            log("discovery_socket_error");
        }
    }
    for (const DiscoveryDatagram &datagram : datagrams) handle_datagram(datagram, now, events);
    model.tick(now, events);
    discovered.prune(now);
    if (const auto broadcast_ok = verdict.take(now))
        log("discovery_broadcast_ok", std::string(" result=") + (*broadcast_ok ? "1" : "0"));
    handle_events(events);
    publish();
    return received;
}

void DiscoveryService::Impl::fail_wakes(const std::vector<size_t> &wakes, uint64_t now,
                                        std::vector<ModelEvent> &events) {
    for (const size_t index : wakes) {
        model.fail_wake(index, now, events);
        log("wake_dropped", host_detail(index));
    }
}

void DiscoveryService::Impl::send_wake(size_t index, uint64_t now, std::vector<ModelEvent> &events) {
    LanHost host;
    {
        std::lock_guard<std::mutex> lock(mutex);
        // The list may have been replaced since this step read the queue.
        const HostStatus *status = model.status(index);
        if (index >= hosts.size() || !status || status->mac != hosts[index].mac) return;
        host = hosts[index];
    }
    const auto credential = wake_credential(host.regist_key);
    wipe_keys(host);
    if (!credential) {
        log("wake_invalid_key", host_detail(index));
        model.fail_wake(index, now, events);
        return;
    }
    // IPv4 only: a hostname would make chiaki's getaddrinfo block on DNS (a
    // remote name was resolved before it could show there).
    const auto target = model.wake_target(index);
    if (!target) {
        log("wake_invalid_address", host_detail(index));
        model.fail_wake(index, now, events);
        return;
    }
    int result = 0;
    bool dropped = false;
    {
        // Same guard as the probes: nothing is sent after pause() returns.
        std::lock_guard<std::mutex> lock(send_mutex);
        dropped = paused.load();
        if (!dropped) {
            model.begin_wake(index, now, events);
            result = transport->send_wake(format_ipv4(target->address), *credential, host.ps5);
        }
    }
    if (dropped) {
        model.fail_wake(index, now, events);
        log("wake_dropped", host_detail(index));
        return;
    }
    log("wake_sent", host_detail(index) + " result=" + std::to_string(result) +
                         (target->remote ? " remote=1" : ""));
    if (result != 0) model.fail_wake(index, now, events);
}

void DiscoveryService::Impl::resolve_remote(uint64_t now) {
    // One name per probe round: a DNS server that does not answer holds up
    // this worker (never the UI thread, which only waits for `mutex` and
    // `send_mutex`), so the others wait for the next rounds.
    const std::vector<RemoteLookup> lookups = model.remote_lookups(now);
    if (lookups.empty()) return;
    const RemoteLookup &lookup = lookups.front();
    std::optional<uint32_t> address;
    if (options.resolve) address = options.resolve(lookup.name);
    const auto news = model.set_remote_address(lookup.index, lookup.name, address, options.clock());
    if (news)
        log("remote_lookup", host_detail(lookup.index) + " result=" + (*news ? "1" : "0"));
}

void DiscoveryService::Impl::send_probes(uint64_t now) {
    BroadcastSendResult broadcast;
    bool probe_failed = false;
    {
        // Logs are written after unlocking: pause() waits on this mutex.
        std::lock_guard<std::mutex> lock(send_mutex);
        if (paused.load()) return;
        broadcast = transport->send_broadcast();
        for (const ProbeTarget &target : model.probe_targets())
            probe_failed |= !transport->send_probe(target.address, target.ps5);
        for (const ProbeTarget &target : model.remote_probe_targets(now))
            probe_failed |= !transport->send_probe(target.address, target.ps5);
    }
    verdict.on_broadcast_sent(broadcast.sent);
    log_broadcast_send(broadcast);
    if (probe_failed && !probe_failure_logged) {
        probe_failure_logged = true;
        log("discovery_probe_failed");
    }
}

void DiscoveryService::Impl::log_broadcast_send(const BroadcastSendResult &result) {
    // result=1 per-interface broadcast, 2 limited-broadcast fallback, -errno failed.
    const int outcome = result.sent ? result.path : -(result.error ? result.error : 1);
    if (outcome == last_broadcast_outcome || broadcast_send_logs >= kMaxBroadcastSendLogs) return;
    last_broadcast_outcome = outcome;
    ++broadcast_send_logs;
    log("discovery_broadcast_send", " result=" + std::to_string(outcome));
}

void DiscoveryService::Impl::handle_datagram(const DiscoveryDatagram &datagram, uint64_t now,
                                             std::vector<ModelEvent> &events) {
    // Consoles answer from their discovery port; anything else is not a reply.
    if (datagram.sender_port != kDiscoveryPortPs5 && datagram.sender_port != kDiscoveryPortPs4)
        return;
    const uint32_t self = self_address.load();
    if ((datagram.sender >> 24) == 127 || (self != 0 && datagram.sender == self)) return;
    const auto reply = parse_discovery_reply(datagram.payload, datagram.sender);
    if (!reply) return;
    // Answers to remote probes (or from any public address reached by
    // unicast) are not consoles on this network: they are never offered for
    // registration, imports or the broadcast verdict.
    const bool remote = model.is_remote_address(datagram.sender);
    const bool on_lan = !remote && (datagram.via_broadcast || is_private_ipv4(datagram.sender));
    if (on_lan) (void)discovered.on_reply(*reply, now);
    if (model.on_reply(*reply, now, events)) {
        if (!remote) verdict.on_known_reply(datagram.via_broadcast, now);
    } else if (on_lan && !unregistered_logged) {
        unregistered_logged = true;
        log("discovery_unregistered_console",
            std::string(" via_broadcast=") + (datagram.via_broadcast ? "1" : "0"));
    }
}

void DiscoveryService::Impl::handle_events(const std::vector<ModelEvent> &events) {
    for (const ModelEvent &event : events) {
        const char *route = event.remote ? " remote=1" : "";
        switch (event.kind) {
        case ModelEvent::Kind::Presence:
            log("host_state", host_detail(event.index) + " state=" +
                                  host_presence_name(event.presence) + route);
            break;
        case ModelEvent::Kind::HostReady:
            log("host_ready",
                host_detail(event.index) + " ms=" + std::to_string(event.elapsed_ms) + route);
            break;
        case ModelEvent::Kind::WakeTimedOut:
            log("wake_timeout", host_detail(event.index));
            break;
        case ModelEvent::Kind::HostMoved: {
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (event.index < hosts.size() && hosts[event.index].mac == event.mac)
                    hosts[event.index].host = event.host;
            }
            const HostIpUpdate result = update_host_ip(event.mac, event.host, options.hosts_path);
            const bool saved = result == HostIpUpdate::Updated || result == HostIpUpdate::Unchanged;
            log("host_ip_updated", host_detail(event.index) + " saved=" + (saved ? "1" : "0") +
                                       " status=" + host_ip_update_name(result));
            break;
        }
        }
    }
}

void DiscoveryService::Impl::publish() {
    std::vector<HostStatus> statuses = model.statuses();
    std::lock_guard<std::mutex> lock(mutex);
    // Wakes queued after this step took the queue must not show a stale result.
    for (const size_t index : wake_queue) {
        if (index >= statuses.size()) continue;
        statuses[index].presence = HostPresence::Waking;
        statuses[index].wake = WakeResult::Pending;
    }
    if (statuses != published.hosts) {
        published.hosts = std::move(statuses);
        ++published.revision;
    }
    if (discovered.consoles() != published.discovered) published.discovered = discovered.consoles();
    published.listening = transport_open;
}

DiscoveryService::DiscoveryService(DiscoveryOptions options)
    : impl_(std::make_unique<Impl>(std::move(options))) {}

DiscoveryService::DiscoveryService() : DiscoveryService(DiscoveryOptions{}) {}

DiscoveryService::~DiscoveryService() {
    stop();
}

bool DiscoveryService::start(std::vector<LanHost> hosts, bool spawn_worker) {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> lock(impl.mutex);
    if (impl.running) return false;
    if (!impl.transport && impl.options.transport_factory)
        impl.transport = impl.options.transport_factory();
    if (!impl.transport) return false;
    impl.hosts = std::move(hosts);
    impl.hosts_changed = false;
    impl.wake_queue.clear();
    impl.model = DiscoveryModel{};
    impl.model.set_hosts(impl.hosts, impl.options.clock());
    impl.started_logged = false;
    impl.pause_logged = false;
    impl.next_probe_ms = 0;
    impl.next_open_ms = 0;
    impl.stop_requested.store(false);
    impl.running = true;
    impl.published.running = true;
    impl.published.paused = impl.paused.load();
    impl.published.listening = false;
    impl.published.hosts = impl.model.statuses();
    ++impl.published.revision;
    if (spawn_worker) {
        try {
            impl.worker = std::thread([&impl] { impl.run(); });
        } catch (...) {
            impl.running = false;
            impl.published.running = false;
            return false;
        }
    }
    return true;
}

void DiscoveryService::stop() {
    Impl &impl = *impl_;
    {
        std::lock_guard<std::mutex> lock(impl.mutex);
        if (!impl.running) return;
        impl.running = false;
        impl.published.running = false;
        impl.published.listening = false;
    }
    impl.stop_requested.store(true);
    if (impl.worker.joinable()) {
        impl.worker.join();
    } else if (impl.transport_open) {
        impl.close_transport();
        impl.log("discovery_stopped");
    }
}

void DiscoveryService::pause() {
    Impl &impl = *impl_;
    impl.paused.store(true);
    {
        std::lock_guard<std::mutex> lock(impl.mutex);
        impl.published.paused = true;
    }
    // Wait out a probe burst that checked `paused` before it was set.
    std::lock_guard<std::mutex> send_lock(impl.send_mutex);
}

void DiscoveryService::resume() {
    Impl &impl = *impl_;
    impl.paused.store(false);
    std::lock_guard<std::mutex> lock(impl.mutex);
    impl.published.paused = false;
}

void DiscoveryService::set_hosts(std::vector<LanHost> hosts) {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> lock(impl.mutex);
    for (LanHost &old : impl.hosts) wipe_keys(old);
    impl.hosts = std::move(hosts);
    impl.hosts_changed = true;
    impl.wake_queue.clear();
}

void DiscoveryService::set_self_address(uint32_t address) {
    impl_->self_address.store(address);
}

bool DiscoveryService::wake(size_t index) {
    Impl &impl = *impl_;
    std::lock_guard<std::mutex> lock(impl.mutex);
    if (!impl.running || impl.paused.load() || index >= impl.hosts.size()) return false;
    impl.wake_queue.push_back(index);
    if (index < impl.published.hosts.size()) {
        impl.published.hosts[index].presence = HostPresence::Waking;
        impl.published.hosts[index].wake = WakeResult::Pending;
        ++impl.published.revision;
    }
    return true;
}

DiscoverySnapshot DiscoveryService::snapshot() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    DiscoverySnapshot copy = impl_->published;
    copy.now_ms = impl_->options.clock();
    return copy;
}

std::optional<LanHost> DiscoveryService::host(size_t index) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (index >= impl_->hosts.size()) return std::nullopt;
    return impl_->hosts[index];
}

bool DiscoveryService::step(uint64_t wait_ms) {
    return impl_->step(wait_ms);
}

} // namespace lanplay
