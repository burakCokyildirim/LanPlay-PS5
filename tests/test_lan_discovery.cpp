// SPDX-License-Identifier: GPL-3.0-or-later
// Discovery model, reply parser, wake credential, broadcast verdict and the
// DiscoveryService driven step by step with a fake transport and clock.
// Synthetic, non-secret keys only.
#include "lan_discovery.hpp"
#include "lan_discovery_model.hpp"
#include "lan_hosts.hpp"
#include "storage_io.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <deque>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace lanplay;

namespace {

constexpr uint32_t kHostIp = 0xc0a80132;     // 192.168.1.50
constexpr uint32_t kMovedIp = 0xc0a80177;    // 192.168.1.119
constexpr uint32_t kOtherIp = 0xc0a8013c;    // 192.168.1.60
const LanMac kMac{0xae, 0xf1, 0x0c, 0x36, 0x5b, 0xca};
const LanMac kOtherMac{0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
const char *kHostId = "AEF10C365BCA";
const char *kOtherHostId = "112233445566";
// ASCII "1a2b3c4d" NUL-padded, as chiaki stores rp_regist_key.
const std::array<uint8_t, kLanKeySize> kRegist{'1', 'a', '2', 'b', '3', 'c', '4', 'd'};
constexpr uint64_t kCredential = 0x1a2b3c4d;

std::string reply_text(int code, const char *host_id, const char *reason = "Ok") {
    std::string text = "HTTP/1.1 " + std::to_string(code) + " " + reason + "\r\n";
    if (host_id) text += std::string("host-id:") + host_id + "\r\n";
    text += "host-type:PS5\r\nhost-name:PS5-STOCK\r\nhost-request-port:997\r\n"
            "device-discovery-protocol-version:00030010\r\nsystem-version:09040001\r\n";
    return text;
}

DiscoveryReply reply(ReplyState state, const char *host_id, uint32_t sender) {
    DiscoveryReply value;
    value.state = state;
    value.host_id = host_id ? host_id : "";
    value.sender = sender;
    return value;
}

LanHost make_host(const LanMac &mac, const std::string &address, bool ps5 = true) {
    LanHost host;
    host.nickname = "PS5-STOCK";
    host.mac = mac;
    host.target = ps5 ? 1000100 : 900;
    host.ps5 = ps5;
    host.host = address;
    host.regist_key = kRegist;
    for (size_t i = 0; i < kLanKeySize; ++i) host.morning[i] = static_cast<uint8_t>(0xa0 + i);
    return host;
}

bool has_event(const std::vector<ModelEvent> &events, ModelEvent::Kind kind) {
    for (const auto &event : events)
        if (event.kind == kind) return true;
    return false;
}

// ---------------------------------------------------------------- parsing

void parses_replies() {
    const auto ready = parse_discovery_reply(reply_text(200, kHostId), kHostIp);
    assert(ready && ready->state == ReplyState::Ready);
    assert(ready->host_id == kHostId && ready->host_type == "PS5" && ready->host_name == "PS5-STOCK");
    assert(ready->protocol_version == "00030010" && ready->sender == kHostIp);
    assert(ready->system_version == "09040001" && reply_is_ps5(*ready));
    const auto ps4 = parse_discovery_reply(
        "HTTP/1.1 200 Ok\nhost-id:AEF10C365BCA\nhost-type:PS4\n"
        "device-discovery-protocol-version:00020020\nsystem-version:11508011\n",
        kHostIp);
    assert(ps4 && !reply_is_ps5(*ps4) && ps4->system_version == "11508011");
    DiscoveryReply untyped;  // without host-type the protocol version decides
    assert(reply_is_ps5(untyped));
    untyped.protocol_version = "00020020";
    assert(!reply_is_ps5(untyped));

    const auto standby = parse_discovery_reply(reply_text(620, kHostId, "Server Standby"), kHostIp);
    assert(standby && standby->state == ReplyState::Standby);

    // chiaki sends "\n" line ends and a trailing NUL; both are fine.
    std::string bare = "HTTP/1.1 620 Server Standby\nhost-id:AEF10C365BCA\n";
    bare.push_back('\0');
    bare += "garbage";
    const auto nul = parse_discovery_reply(bare, kHostIp);
    assert(nul && nul->state == ReplyState::Standby && nul->host_id == kHostId);

    const auto odd = parse_discovery_reply(reply_text(404, kHostId), kHostIp);
    assert(odd && odd->state == ReplyState::Unknown);

    assert(!parse_discovery_reply("", kHostIp));
    assert(!parse_discovery_reply("SRCH * HTTP/1.1\ndevice-discovery-protocol-version:00030010\n",
                                  kHostIp));
    assert(!parse_discovery_reply("HTTP/1.1 200 Ok", kHostIp));      // no line end
    assert(!parse_discovery_reply("HTTP/1.1 Ok\nhost-id:x\n", kHostIp));
    assert(!parse_discovery_reply("HTTP/1.1 0 Ok\n", kHostIp));
    assert(!parse_discovery_reply("HTTP/1.1 99999 Ok\n", kHostIp));
    const auto junk_headers = parse_discovery_reply("HTTP/1.1 200 Ok\nnocolon\n:x\nhost-id:\n", 1);
    assert(junk_headers && junk_headers->host_id.empty());

    assert(reply_state_from_http_code(200) == ReplyState::Ready);
    assert(reply_state_from_http_code(620) == ReplyState::Standby);
    assert(reply_state_from_http_code(500) == ReplyState::Unknown);
}

void wake_credentials() {
    assert(wake_credential(kRegist) == kCredential);
    std::array<uint8_t, kLanKeySize> upper{'A', 'B', 'C', 'D', 'E', 'F', '0', '1'};
    assert(wake_credential(upper) == 0xabcdef01u);
    std::array<uint8_t, kLanKeySize> short_key{'0', '0', 'f'};
    assert(wake_credential(short_key) == 0xfu);
    std::array<uint8_t, kLanKeySize> nine{'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    assert(!wake_credential(nine));  // upstream: key.size() > 8 is invalid
    std::array<uint8_t, kLanKeySize> full;
    full.fill('a');
    assert(!wake_credential(full));
    std::array<uint8_t, kLanKeySize> not_hex{'1', 'z', '2', 'b'};
    assert(!wake_credential(not_hex));
    assert(!wake_credential(std::array<uint8_t, kLanKeySize>{}));  // empty key
    // Only the part before the first NUL counts.
    std::array<uint8_t, kLanKeySize> tail{'1', 'a', 0, 'z', 'z'};
    assert(wake_credential(tail) == 0x1au);
}

// ------------------------------------------------------------------ model

void maps_states_and_offline() {
    DiscoveryModel model;
    model.set_hosts({make_host(kMac, "192.168.1.50")}, 1000);
    std::vector<ModelEvent> events;
    assert(model.statuses()[0].presence == HostPresence::Unknown);
    assert(!model.statuses()[0].seen);

    model.tick(1000 + kDiscoveryOfflineAfterMs - 1, events);
    assert(model.statuses()[0].presence == HostPresence::Unknown && events.empty());
    model.tick(1000 + kDiscoveryOfflineAfterMs, events);
    assert(model.statuses()[0].presence == HostPresence::Offline);
    assert(events.size() == 1 && events[0].kind == ModelEvent::Kind::Presence);

    events.clear();
    assert(model.on_reply(reply(ReplyState::Standby, kHostId, kHostIp), 20000, events) == 0u);
    auto status = model.statuses()[0];
    assert(status.presence == HostPresence::Standby && status.seen && status.last_seen_ms == 20000);
    assert(events.size() == 1 && events[0].presence == HostPresence::Standby);

    events.clear();
    model.on_reply(reply(ReplyState::Standby, kHostId, kHostIp), 22500, events);
    assert(events.empty());  // no change, no event
    model.on_reply(reply(ReplyState::Ready, kHostId, kHostIp), 25000, events);
    assert(model.statuses()[0].presence == HostPresence::Ready);

    events.clear();
    model.tick(25000 + kDiscoveryOfflineAfterMs - 1, events);
    assert(model.statuses()[0].presence == HostPresence::Ready);
    model.tick(25000 + kDiscoveryOfflineAfterMs, events);
    assert(model.statuses()[0].presence == HostPresence::Offline);
    assert(model.statuses()[0].last_seen_ms == 25000);

    model.on_reply(reply(ReplyState::Unknown, kHostId, kHostIp), 40000, events);
    assert(model.statuses()[0].presence == HostPresence::Unknown);
}

void matches_by_mac_then_address() {
    DiscoveryModel model;
    model.set_hosts({make_host(kMac, "192.168.1.50"), make_host(kOtherMac, "192.168.1.60")}, 0);
    std::vector<ModelEvent> events;
    // Lowercase / separated host-id forms map to the same MAC.
    assert(model.on_reply(reply(ReplyState::Ready, "ae:f1:0c:36:5b:ca", kHostIp), 10, events) == 0u);
    assert(model.on_reply(reply(ReplyState::Ready, kOtherHostId, kOtherIp), 10, events) == 1u);
    // An unknown MAC is ignored even when it answers from a known address.
    assert(!model.on_reply(reply(ReplyState::Standby, "AABBCCDDEEFF", kHostIp), 20, events));
    assert(model.statuses()[0].presence == HostPresence::Ready);
    // No usable host-id: fall back to the sender address, never heal.
    events.clear();
    assert(model.on_reply(reply(ReplyState::Standby, nullptr, kOtherIp), 30, events) == 1u);
    assert(model.statuses()[1].presence == HostPresence::Standby);
    assert(!has_event(events, ModelEvent::Kind::HostMoved));
    assert(!model.on_reply(reply(ReplyState::Standby, "zz", 0x0a000001), 30, events));
}

void detects_ip_change() {
    DiscoveryModel model;
    model.set_hosts({make_host(kMac, "192.168.1.50"), make_host(kOtherMac, "ps4.local", false)}, 0);
    std::vector<ModelEvent> events;
    model.on_reply(reply(ReplyState::Ready, kHostId, kHostIp), 10, events);
    assert(!has_event(events, ModelEvent::Kind::HostMoved));

    // One stray reply from elsewhere is not a move; a reply from the stored
    // address in between resets the count.
    events.clear();
    model.on_reply(reply(ReplyState::Ready, kHostId, kMovedIp), 12, events);
    model.on_reply(reply(ReplyState::Ready, kHostId, kHostIp), 14, events);
    model.on_reply(reply(ReplyState::Ready, kHostId, kMovedIp), 16, events);
    model.on_reply(reply(ReplyState::Ready, kHostId, kOtherIp), 18, events);
    assert(!has_event(events, ModelEvent::Kind::HostMoved));
    assert(model.statuses()[0].host == "192.168.1.50");
    model.on_reply(reply(ReplyState::Ready, kHostId, kMovedIp), 19, events);
    assert(!has_event(events, ModelEvent::Kind::HostMoved));
    model.on_reply(reply(ReplyState::Ready, kHostId, kMovedIp), 20, events);
    assert(has_event(events, ModelEvent::Kind::HostMoved));
    for (const auto &event : events) {
        if (event.kind != ModelEvent::Kind::HostMoved) continue;
        assert(event.index == 0 && event.host == "192.168.1.119" && event.mac == kMac);
    }
    assert(model.statuses()[0].host == "192.168.1.119");
    assert(model.probe_targets().size() == 1 && model.probe_targets()[0].address == kMovedIp);

    events.clear();
    model.on_reply(reply(ReplyState::Ready, kHostId, kMovedIp), 30, events);
    assert(!has_event(events, ModelEvent::Kind::HostMoved));  // once per move

    // A hostname entry is never rewritten; it gets no unicast probe either.
    events.clear();
    model.on_reply(reply(ReplyState::Standby, kOtherHostId, kOtherIp), 40, events);
    assert(!has_event(events, ModelEvent::Kind::HostMoved));
    assert(model.statuses()[1].host == "ps4.local");
    // Replies from a non-host address are not adopted.
    model.on_reply(reply(ReplyState::Ready, kHostId, 0x7f000001), 50, events);
    model.on_reply(reply(ReplyState::Ready, kHostId, 0x7f000001), 51, events);
    assert(model.statuses()[0].host == "192.168.1.119");
}

void probe_targets_unique_and_ports() {
    DiscoveryModel model;
    model.set_hosts({make_host(kMac, "192.168.1.50"), make_host(kOtherMac, "192.168.1.50"),
                     make_host({1, 1, 1, 1, 1, 1}, "192.168.1.60", false),
                     make_host({2, 2, 2, 2, 2, 2}, "ps5.local")},
                    0);
    const auto targets = model.probe_targets();
    assert(targets.size() == 2);
    assert((targets[0] == ProbeTarget{kHostIp, true}));
    assert((targets[1] == ProbeTarget{kOtherIp, false}));
}

void wake_flow() {
    DiscoveryModel model;
    model.set_hosts({make_host(kMac, "192.168.1.50")}, 0);
    std::vector<ModelEvent> events;
    model.on_reply(reply(ReplyState::Standby, kHostId, kHostIp), 100, events);
    assert(!model.begin_wake(5, 200, events));
    assert(model.begin_wake(0, 200, events));
    assert(model.statuses()[0].presence == HostPresence::Waking);
    assert(model.statuses()[0].wake == WakeResult::Pending);

    // Booting console keeps answering Standby, then goes quiet: still Waking.
    events.clear();
    model.on_reply(reply(ReplyState::Standby, kHostId, kHostIp), 2700, events);
    model.tick(20000, events);
    assert(model.statuses()[0].presence == HostPresence::Waking && events.empty());

    model.on_reply(reply(ReplyState::Ready, kHostId, kHostIp), 21000, events);
    assert(model.statuses()[0].presence == HostPresence::Ready);
    assert(model.statuses()[0].wake == WakeResult::Succeeded);
    bool ready = false;
    for (const auto &event : events)
        if (event.kind == ModelEvent::Kind::HostReady) {
            ready = true;
            assert(event.elapsed_ms == 20800);
        }
    assert(ready);
}

void wake_timeout_and_failure() {
    DiscoveryModel model;
    model.set_hosts({make_host(kMac, "192.168.1.50")}, 0);
    std::vector<ModelEvent> events;
    model.on_reply(reply(ReplyState::Standby, kHostId, kHostIp), 1000, events);
    model.begin_wake(0, 1000, events);
    model.on_reply(reply(ReplyState::Standby, kHostId, kHostIp), 30000, events);
    events.clear();
    model.tick(1000 + kWakeTimeoutMs - 1, events);
    assert(model.statuses()[0].presence == HostPresence::Waking);
    model.tick(1000 + kWakeTimeoutMs, events);
    assert(model.statuses()[0].wake == WakeResult::TimedOut);
    assert(model.statuses()[0].presence == HostPresence::Standby);  // seen 1 s ago
    assert(has_event(events, ModelEvent::Kind::WakeTimedOut));

    // Timeout with no recent reply settles on Offline.
    model.begin_wake(0, 100000, events);
    model.tick(100000 + kWakeTimeoutMs, events);
    assert(model.statuses()[0].presence == HostPresence::Offline);

    model.on_reply(reply(ReplyState::Standby, kHostId, kHostIp), 200000, events);
    model.begin_wake(0, 200000, events);
    model.fail_wake(0, 200000, events);
    assert(model.statuses()[0].wake == WakeResult::Failed);
    assert(model.statuses()[0].presence == HostPresence::Standby);
    model.fail_wake(9, 200000, events);  // ignored
}

void restart_window_and_set_hosts() {
    DiscoveryModel model;
    model.set_hosts({make_host(kMac, "192.168.1.50")}, 0);
    std::vector<ModelEvent> events;
    model.on_reply(reply(ReplyState::Standby, kHostId, kHostIp), 1000, events);
    // A long pause: the last state is kept for a fresh window after resume.
    model.restart_window(600000);
    events.clear();
    model.tick(600000 + kDiscoveryOfflineAfterMs - 1, events);
    assert(model.statuses()[0].presence == HostPresence::Standby && events.empty());
    model.tick(600000 + kDiscoveryOfflineAfterMs, events);
    assert(model.statuses()[0].presence == HostPresence::Offline);

    // Reload keeps a known host's state and index follows the new order.
    model.on_reply(reply(ReplyState::Ready, kHostId, kHostIp), 700000, events);
    model.set_hosts({make_host(kOtherMac, "192.168.1.60"), make_host(kMac, "192.168.1.50")}, 700001);
    const auto statuses = model.statuses();
    assert(statuses.size() == 2 && statuses[0].index == 0 && statuses[1].index == 1);
    assert(statuses[1].mac == kMac && statuses[1].presence == HostPresence::Ready);
    assert(statuses[0].presence == HostPresence::Unknown && !statuses[0].seen);
    events.clear();
    model.tick(700001 + kDiscoveryOfflineAfterMs - 1, events);
    assert(model.statuses()[0].presence == HostPresence::Unknown);
}

void discovered_consoles_list() {
    DiscoveredConsoles list;
    DiscoveryReply standby = reply(ReplyState::Standby, kHostId, kHostIp);
    standby.host_name = "PS5-STOCK";
    standby.host_type = "PS5";
    assert(list.on_reply(standby, 1000));
    assert(!list.on_reply(reply(ReplyState::Ready, nullptr, kOtherIp), 1000));  // no host-id
    DiscoveryReply moved = reply(ReplyState::Ready, kHostId, kMovedIp);
    moved.host_type = "PS4";
    moved.system_version = "11508011";
    assert(list.on_reply(moved, 3000));
    assert(list.consoles().size() == 1);  // one entry per MAC, newest answer
    assert(list.consoles()[0].host == "192.168.1.119" && !list.consoles()[0].ps5);
    assert(list.consoles()[0].system_version == "11508011");
    assert(list.consoles()[0].state == ReplyState::Ready);
    assert(list.on_reply(reply(ReplyState::Standby, kOtherHostId, kOtherIp), 4000));
    list.prune(3000 + kDiscoveryOfflineAfterMs);
    assert(list.consoles().size() == 1 && list.consoles()[0].mac == kOtherMac);
    list.prune(4000 + kDiscoveryOfflineAfterMs);
    assert(list.consoles().empty());
}

void broadcast_verdict() {
    {
        BroadcastVerdict verdict;
        assert(!verdict.take(0));
        verdict.on_known_reply(true, 10);
        assert(verdict.take(10) == true);
        assert(!verdict.take(20));  // reported once
        verdict.on_known_reply(false, 30);
        assert(!verdict.take(100000));
    }
    {
        BroadcastVerdict verdict;
        verdict.on_known_reply(false, 1000);
        assert(!verdict.take(1000 + kBroadcastVerdictGraceMs - 1));
        verdict.on_known_reply(true, 1000 + kBroadcastVerdictGraceMs - 1);
        assert(verdict.take(1000 + kBroadcastVerdictGraceMs) == true);
    }
    {
        BroadcastVerdict verdict;
        verdict.on_known_reply(false, 1000);
        assert(verdict.take(1000 + kBroadcastVerdictGraceMs) == false);
    }
    {
        BroadcastVerdict verdict;  // evidence from before a pause is dropped
        verdict.on_known_reply(false, 1000);
        verdict.on_resume();
        assert(!verdict.take(1000000));
    }
    {
        BroadcastVerdict verdict;
        verdict.on_broadcast_sent(false);
        verdict.on_broadcast_sent(false);
        verdict.on_broadcast_sent(true);
        verdict.on_broadcast_sent(false);
        verdict.on_broadcast_sent(false);
        assert(!verdict.take(0));
        verdict.on_broadcast_sent(false);
        assert(verdict.take(0) == false);
    }
}

// ---------------------------------------------------------------- service

struct FakeNetwork {
    uint64_t now = 1000;
    bool open_fails = false;
    bool broadcast_works = true;
    bool broadcast_send_fails = false;
    int wake_result = 0;
    bool receive_fails = false;
    uint16_t reply_port = kDiscoveryPortPs5;
    int opens = 0;
    int closes = 0;
    int broadcasts = 0;
    std::vector<ProbeTarget> probes;
    struct Wake {
        std::string host;
        uint64_t credential;
        bool ps5;
    };
    std::vector<Wake> wakes;
    // Console the fake LAN simulates: answers SRCH with its current state.
    bool console_on = true;
    int console_code = 620;
    uint32_t console_ip = kHostIp;
    std::deque<DiscoveryDatagram> inbox;
    std::vector<std::pair<std::string, std::string>> logs;

    std::string console_reply() const { return reply_text(console_code, kHostId); }
};

class FakeTransport final : public DiscoveryTransport {
public:
    explicit FakeTransport(FakeNetwork &network) : net_(network) {}
    int open() override {
        ++net_.opens;
        return net_.open_fails ? 9 : 0;
    }
    void close() override { ++net_.closes; }
    BroadcastSendResult send_broadcast() override {
        ++net_.broadcasts;
        if (net_.broadcast_send_fails) return {false, 0, 13};
        if (net_.console_on && net_.broadcast_works)
            net_.inbox.push_back({net_.console_reply(), net_.console_ip, net_.reply_port, true});
        return {true, 1, 0};
    }
    bool send_probe(uint32_t address, bool ps5) override {
        net_.probes.push_back({address, ps5});
        if (net_.console_on && address == net_.console_ip)
            net_.inbox.push_back({net_.console_reply(), net_.console_ip, net_.reply_port, false});
        return true;
    }
    int send_wake(const std::string &host, uint64_t credential, bool ps5) override {
        net_.wakes.push_back({host, credential, ps5});
        return net_.wake_result;
    }
    bool receive(uint64_t, std::vector<DiscoveryDatagram> &out) override {
        if (net_.receive_fails) return false;
        while (!net_.inbox.empty()) {
            out.push_back(net_.inbox.front());
            net_.inbox.pop_front();
        }
        return true;
    }

private:
    FakeNetwork &net_;
};

DiscoveryOptions fake_options(FakeNetwork &network, const std::string &hosts_path = "") {
    DiscoveryOptions options;
    options.hosts_path = hosts_path.empty() ? "/nonexistent/lan_hosts.json" : hosts_path;
    options.clock = [&network] { return network.now; };
    options.transport_factory = [&network] { return std::make_unique<FakeTransport>(network); };
    options.log = [&network](const char *event, const std::string &detail) {
        network.logs.emplace_back(event, detail);
    };
    return options;
}

int count_logs(const FakeNetwork &network, const std::string &event) {
    int count = 0;
    for (const auto &[name, detail] : network.logs) count += name == event;
    return count;
}

std::string log_detail(const FakeNetwork &network, const std::string &event) {
    for (const auto &[name, detail] : network.logs)
        if (name == event) return detail;
    return "<missing>";
}

// Advances the fake clock in probe-sized steps.
void run_for(DiscoveryService &service, FakeNetwork &network, uint64_t duration_ms) {
    const uint64_t end = network.now + duration_ms;
    while (network.now < end) {
        service.step(0);
        network.now += 500;
    }
    service.step(0);
}

void assert_logs_are_clean(const FakeNetwork &network) {
    for (const auto &[name, detail] : network.logs) {
        assert(detail.find("192.168") == std::string::npos);
        assert(detail.find("ae:f1") == std::string::npos && detail.find("AEF1") == std::string::npos);
        assert(detail.find("1a2b3c4d") == std::string::npos);
        assert(detail.find(std::to_string(kCredential)) == std::string::npos);
    }
}

void service_probes_and_states() {
    FakeNetwork network;
    DiscoveryService service(fake_options(network));
    assert(!service.wake(0));  // not running
    assert(service.start({make_host(kMac, "192.168.1.50")}, false));
    assert(!service.start({}, false));  // already running

    auto snap = service.snapshot();
    assert(snap.running && !snap.paused && snap.hosts.size() == 1);
    assert(snap.hosts[0].presence == HostPresence::Unknown);

    service.step(0);
    assert(network.opens == 1 && network.broadcasts == 1);
    assert(network.probes.size() == 1 && (network.probes[0] == ProbeTarget{kHostIp, true}));
    snap = service.snapshot();
    assert(snap.listening && snap.hosts[0].presence == HostPresence::Standby);
    assert(snap.hosts[0].seen && snap.hosts[0].last_seen_ms == 1000);
    assert(count_logs(network, "discovery_started") == 1);
    assert(log_detail(network, "discovery_broadcast_ok") == " result=1");
    assert(log_detail(network, "discovery_broadcast_send") == " result=1");
    assert(log_detail(network, "host_state") == " host=0 state=standby");

    // Probes every kDiscoveryProbeIntervalMs, not on every step.
    network.now += 1000;
    service.step(0);
    assert(network.broadcasts == 1);
    network.now += kDiscoveryProbeIntervalMs;
    service.step(0);
    assert(network.broadcasts == 2 && network.probes.size() == 2);

    // Console switched off: Offline after ~8 s without replies.
    network.console_on = false;
    run_for(service, network, kDiscoveryOfflineAfterMs + kDiscoveryProbeIntervalMs);
    assert(service.snapshot().hosts[0].presence == HostPresence::Offline);
    network.console_on = true;
    run_for(service, network, kDiscoveryProbeIntervalMs);
    assert(service.snapshot().hosts[0].presence == HostPresence::Standby);
    assert(count_logs(network, "discovery_broadcast_ok") == 1);  // once

    const uint64_t revision = service.snapshot().revision;
    assert(service.snapshot().revision == revision);
    service.stop();
    assert(!service.snapshot().running);
    assert(count_logs(network, "discovery_stopped") == 1);
    assert_logs_are_clean(network);
}

void service_broadcast_failure_keeps_unicast() {
    FakeNetwork network;
    network.broadcast_works = false;  // A3: broadcast replies never arrive
    DiscoveryService service(fake_options(network));
    service.start({make_host(kMac, "192.168.1.50")}, false);
    run_for(service, network, kBroadcastVerdictGraceMs + kDiscoveryProbeIntervalMs);
    assert(service.snapshot().hosts[0].presence == HostPresence::Standby);
    assert(log_detail(network, "discovery_broadcast_ok") == " result=0");
    assert(count_logs(network, "discovery_broadcast_ok") == 1);

    FakeNetwork failing;
    failing.broadcast_send_fails = true;
    DiscoveryService second(fake_options(failing));
    second.start({make_host(kMac, "192.168.1.50")}, false);
    run_for(second, failing, kDiscoveryProbeIntervalMs);
    assert(second.snapshot().hosts[0].presence == HostPresence::Standby);
    assert(log_detail(failing, "discovery_broadcast_send") == " result=-13");
    run_for(second, failing, 3 * kDiscoveryProbeIntervalMs);
    assert(log_detail(failing, "discovery_broadcast_ok") == " result=0");
}

void service_pause_resume() {
    FakeNetwork network;
    DiscoveryService service(fake_options(network));
    service.start({make_host(kMac, "192.168.1.50")}, false);
    service.step(0);
    const int broadcasts = network.broadcasts;
    const size_t probes = network.probes.size();

    service.pause();
    assert(service.snapshot().paused);
    assert(!service.wake(0));  // no wake while streaming
    assert(!service.step(0));
    assert(network.closes == 1 && count_logs(network, "discovery_paused") == 1);
    network.now += 60 * 60 * 1000;  // an hour-long stream
    for (int i = 0; i < 10; ++i) {
        assert(!service.step(0));
        network.now += 1000;
    }
    assert(network.broadcasts == broadcasts && network.probes.size() == probes);
    assert(count_logs(network, "discovery_paused") == 1);
    assert(!service.snapshot().listening);
    // State survives the pause (no Offline flash right after the stream).
    assert(service.snapshot().hosts[0].presence == HostPresence::Standby);

    network.console_on = false;
    service.resume();
    service.step(0);
    assert(count_logs(network, "discovery_resumed") == 1);
    assert(network.opens == 2 && network.broadcasts == broadcasts + 1);
    assert(service.snapshot().hosts[0].presence == HostPresence::Standby);
    run_for(service, network, kDiscoveryOfflineAfterMs);
    assert(service.snapshot().hosts[0].presence == HostPresence::Offline);
}

void service_wake_and_play() {
    FakeNetwork network;
    DiscoveryService service(fake_options(network));
    service.start({make_host(kMac, "192.168.1.50")}, false);
    service.step(0);
    assert(service.snapshot().hosts[0].presence == HostPresence::Standby);

    assert(!service.wake(3));
    assert(service.wake(0));
    // Visible at once, before the worker ran.
    auto snap = service.snapshot();
    assert(snap.hosts[0].presence == HostPresence::Waking && snap.hosts[0].wake == WakeResult::Pending);

    network.now += 100;
    service.step(0);
    assert(network.wakes.size() == 1);
    assert(network.wakes[0].host == "192.168.1.50");
    assert(network.wakes[0].credential == kCredential && network.wakes[0].ps5);
    assert(log_detail(network, "wake_sent") == " host=0 result=0");
    assert(service.snapshot().hosts[0].presence == HostPresence::Waking);

    // Console boots: still Standby for a while, then Ready.
    run_for(service, network, 6000);
    assert(service.snapshot().hosts[0].presence == HostPresence::Waking);
    network.console_code = 200;
    run_for(service, network, kDiscoveryProbeIntervalMs);
    snap = service.snapshot();
    assert(snap.hosts[0].presence == HostPresence::Ready && snap.hosts[0].wake == WakeResult::Succeeded);
    assert(count_logs(network, "host_ready") == 1);
    assert(log_detail(network, "host_ready").rfind(" host=0 ms=", 0) == 0);

    // The host to stream with, keys included.
    const auto host = service.host(0);
    assert(host && host->host == "192.168.1.50" && host->regist_key == kRegist);
    assert(!service.host(1));
    assert_logs_are_clean(network);
}

void service_wake_timeout_and_errors() {
    FakeNetwork network;
    DiscoveryService service(fake_options(network));
    LanHost bad_key = make_host(kOtherMac, "192.168.1.60");
    bad_key.regist_key.fill('f');  // 16 chars: rejected like upstream
    service.start({make_host(kMac, "192.168.1.50"), bad_key}, false);
    service.step(0);

    service.wake(0);
    run_for(service, network, kWakeTimeoutMs + 1000);
    auto snap = service.snapshot();
    assert(snap.hosts[0].wake == WakeResult::TimedOut);
    assert(snap.hosts[0].presence == HostPresence::Standby);
    assert(count_logs(network, "wake_timeout") == 1);

    service.wake(1);
    service.step(0);
    assert(service.snapshot().hosts[1].wake == WakeResult::Failed);
    assert(count_logs(network, "wake_invalid_key") == 1);
    assert(network.wakes.size() == 1);

    network.wake_result = 2;  // CHIAKI_ERR_NETWORK-like
    service.wake(0);
    service.step(0);
    assert(service.snapshot().hosts[0].wake == WakeResult::Failed);
    assert(log_detail(network, "wake_sent") == " host=0 result=0");  // first one
    assert(count_logs(network, "wake_sent") == 2);
    assert_logs_are_clean(network);
}

void service_heals_ip_and_persists() {
    const std::string path = "/tmp/lanplay_discovery_" + std::to_string(getpid()) + ".json";
    LanHost console = make_host(kMac, "192.168.1.50");
    LanHost other = make_host(kOtherMac, "192.168.1.60");
    other.regist_key.fill(0x42);
    assert(save_lan_hosts({console, other}, path));
    std::string before;
    assert(cloudplay::storage_read_file(path, kLanHostsMaxBytes, before));

    FakeNetwork network;
    network.console_ip = kMovedIp;  // DHCP gave the console a new address
    DiscoveryService service(fake_options(network, path));
    service.start(load_lan_hosts(path).hosts, false);
    run_for(service, network, kDiscoveryProbeIntervalMs);

    // Broadcast found it at the new address; unicast follows the new one.
    auto snap = service.snapshot();
    assert(snap.hosts[0].host == "192.168.1.119");
    assert(snap.hosts[0].presence == HostPresence::Standby);
    assert(service.host(0)->host == "192.168.1.119");
    const size_t probes_before = network.probes.size();
    network.now += kDiscoveryProbeIntervalMs;
    service.step(0);
    const std::vector<ProbeTarget> round(network.probes.begin() + probes_before, network.probes.end());
    assert(round.size() == 2);
    assert((round[0] == ProbeTarget{kMovedIp, true}) && (round[1] == ProbeTarget{kOtherIp, true}));
    assert(log_detail(network, "host_ip_updated") == " host=0 saved=1 status=updated");
    assert(count_logs(network, "host_ip_updated") == 1);

    const auto reloaded = load_lan_hosts(path);
    assert(reloaded.hosts.size() == 2);
    assert(reloaded.hosts[0].host == "192.168.1.119" && reloaded.hosts[1].host == "192.168.1.60");
    assert(reloaded.hosts[0].regist_key == console.regist_key);
    assert(reloaded.hosts[0].morning == console.morning);
    assert(reloaded.hosts[1].regist_key == other.regist_key);
    std::string after;
    assert(cloudplay::storage_read_file(path, kLanHostsMaxBytes, after));
    // Only the "host" value of the first entry changed.
    const size_t at = before.find("192.168.1.50");
    assert(at != std::string::npos);
    std::string expected = before;
    expected.replace(at, std::string("192.168.1.50").size(), "192.168.1.119");
    assert(after == expected);

    // Wake goes to the healed address.
    service.wake(0);
    service.step(0);
    assert(network.wakes.size() == 1 && network.wakes[0].host == "192.168.1.119");
    assert_logs_are_clean(network);
    cloudplay::storage_remove(path);

    // Persist failure is logged, the in-memory host still heals.
    FakeNetwork unsaved;
    unsaved.console_ip = kMovedIp;
    DiscoveryService third(fake_options(unsaved, "/nonexistent/lan_hosts.json"));
    third.start({make_host(kMac, "192.168.1.50")}, false);
    run_for(third, unsaved, kDiscoveryProbeIntervalMs);
    assert(third.host(0)->host == "192.168.1.119");
    assert(log_detail(unsaved, "host_ip_updated") == " host=0 saved=0 status=read_failed");
}

void service_set_hosts_and_unregistered() {
    FakeNetwork network;
    DiscoveryService service(fake_options(network));
    service.start({make_host(kOtherMac, "192.168.1.60")}, false);
    service.step(0);  // the console that answers is not registered
    assert(count_logs(network, "discovery_unregistered_console") == 1);
    assert(service.snapshot().hosts[0].presence == HostPresence::Unknown);
    // The setup page still sees it, so it can be registered.
    auto listed = service.snapshot().discovered;
    assert(listed.size() == 1 && listed[0].mac == kMac && listed[0].host == "192.168.1.50");
    assert(listed[0].nickname == "PS5-STOCK" && listed[0].ps5 && listed[0].state == ReplyState::Standby);
    service.pause();
    service.step(0);
    assert(service.snapshot().discovered.empty());
    service.resume();
    assert(count_logs(network, "discovery_broadcast_ok") == 0);  // no known host yet

    service.set_hosts({make_host(kOtherMac, "192.168.1.60"), make_host(kMac, "192.168.1.50")});
    network.now += kDiscoveryProbeIntervalMs;
    service.step(0);
    auto snap = service.snapshot();
    assert(snap.hosts.size() == 2 && snap.hosts[1].presence == HostPresence::Standby);
    assert(count_logs(network, "discovery_broadcast_ok") == 1);
    assert(count_logs(network, "discovery_unregistered_console") == 1);
}

void service_ignores_this_ps5() {
    FakeNetwork network;
    DiscoveryService service(fake_options(network));
    service.set_self_address(kHostIp);  // the console that answers is "us"
    service.start({make_host(kMac, "192.168.1.50")}, false);
    run_for(service, network, kDiscoveryProbeIntervalMs);
    const auto snap = service.snapshot();
    assert(snap.discovered.empty());
    assert(snap.hosts[0].presence == HostPresence::Unknown && !snap.hosts[0].seen);
    service.set_self_address(0);
    run_for(service, network, kDiscoveryProbeIntervalMs);
    assert(service.snapshot().discovered.size() == 1);
}

void service_socket_failure_retries() {
    FakeNetwork network;
    network.open_fails = true;
    DiscoveryService service(fake_options(network));
    service.start({make_host(kMac, "192.168.1.50")}, false);
    assert(!service.step(0));
    assert(service.wake(0));
    assert(!service.step(0));  // no sockets: wake is dropped, not sent
    assert(service.snapshot().hosts[0].wake == WakeResult::Failed);
    assert(count_logs(network, "wake_dropped") == 1 && network.wakes.empty());
    assert(network.opens == 1 && !service.snapshot().listening);
    network.now += 4999;
    service.step(0);
    assert(network.opens == 1);  // waits before retrying
    network.open_fails = false;
    network.now += 1;
    assert(service.step(0));
    assert(network.opens == 2 && service.snapshot().listening);
    assert(count_logs(network, "discovery_socket_failed") == 1);
    assert(log_detail(network, "discovery_socket_failed") == " result=9");
}

void service_filters_and_errors() {
    // Datagrams that do not come from a discovery port are ignored.
    FakeNetwork network;
    network.reply_port = 4444;
    DiscoveryService service(fake_options(network));
    service.start({make_host(kMac, "192.168.1.50")}, false);
    run_for(service, network, kDiscoveryProbeIntervalMs);
    assert(!service.snapshot().hosts[0].seen);
    network.reply_port = kDiscoveryPortPs4;  // PS4 discovery port is accepted
    run_for(service, network, kDiscoveryProbeIntervalMs);
    assert(service.snapshot().hosts[0].seen);

    // A failing socket is closed and reopened after a delay, not spun on.
    network.receive_fails = true;
    const int closes = network.closes;
    assert(!service.step(0));
    assert(network.closes == closes + 1 && !service.snapshot().listening);
    assert(count_logs(network, "discovery_socket_error") == 1);
    network.receive_fails = false;
    network.now += 1000;
    assert(!service.step(0));  // still waiting to reopen
    network.now += 4000;
    assert(service.step(0) && service.snapshot().listening);

    // Wake needs an IPv4 host: a hostname would block on DNS.
    FakeNetwork named;
    DiscoveryService second(fake_options(named));
    second.start({make_host(kMac, "ps5.local")}, false);
    second.step(0);
    assert(second.wake(0));
    second.step(0);
    assert(named.wakes.empty() && second.snapshot().hosts[0].wake == WakeResult::Failed);
    assert(count_logs(named, "wake_invalid_address") == 1);
}

void number_ranges() {
    const std::string entry =
        R"({"mac":"aa:bb:cc:dd:ee:ff","host":"10.0.0.2","regist_key_hex":"00112233445566778899aabbccddeeff",)"
        R"("rp_key_hex":"00112233445566778899aabbccddeeff","rp_key_type":4294967297})";
    assert(parse_lan_hosts(R"({"version":4294967297,"hosts":[]})").error == "unsupported_version");
    assert(parse_lan_hosts(R"({"version":-1,"hosts":[]})").error == "unsupported_version");
    const auto parsed = parse_lan_hosts(R"({"version":1,"hosts":[)" + entry + "]}");
    assert(parsed.hosts.size() == 1 && parsed.hosts[0].rp_key_type == 0);
}

void service_worker_thread() {
    FakeNetwork network;
    DiscoveryOptions options = fake_options(network);
    std::atomic<uint64_t> clock{1000};
    options.clock = [&clock] { return clock.fetch_add(10); };
    options.log = [](const char *, const std::string &) {};
    options.max_wait_ms = 1;
    DiscoveryService service(std::move(options));
    assert(service.start({make_host(kMac, "192.168.1.50")}));
    for (int i = 0; i < 2000 && service.snapshot().hosts[0].presence != HostPresence::Standby; ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    assert(service.snapshot().hosts[0].presence == HostPresence::Standby);
    service.pause();
    service.resume();
    service.stop();
    assert(!service.snapshot().running);
    service.stop();  // idempotent
}

void no_transport_on_host_builds() {
    DiscoveryService service;  // default options: no transport outside the PS5 app
    assert(!service.start({make_host(kMac, "192.168.1.50")}));
    assert(!service.snapshot().running);
}

} // namespace

int main() {
    parses_replies();
    wake_credentials();
    maps_states_and_offline();
    matches_by_mac_then_address();
    detects_ip_change();
    probe_targets_unique_and_ports();
    wake_flow();
    wake_timeout_and_failure();
    restart_window_and_set_hosts();
    broadcast_verdict();
    discovered_consoles_list();
    service_probes_and_states();
    service_broadcast_failure_keeps_unicast();
    service_pause_resume();
    service_wake_and_play();
    service_wake_timeout_and_errors();
    service_heals_ip_and_persists();
    service_set_hosts_and_unregistered();
    service_ignores_this_ps5();
    service_socket_failure_retries();
    service_filters_and_errors();
    number_ranges();
    service_worker_thread();
    no_transport_on_host_builds();
    return 0;
}
