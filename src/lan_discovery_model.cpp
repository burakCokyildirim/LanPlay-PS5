// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_discovery_model.hpp"

#include <algorithm>
#include <cstdlib>

namespace lanplay {
namespace {

uint64_t elapsed(uint64_t now_ms, uint64_t since_ms) {
    return now_ms > since_ms ? now_ms - since_ms : 0;
}

bool equals_ignore_case(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        char x = a[i];
        char y = b[i];
        if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}

bool is_hex_digit(char ch) {
    return (ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F');
}

HostPresence presence_from_reply(ReplyState state) {
    switch (state) {
    case ReplyState::Ready: return HostPresence::Ready;
    case ReplyState::Standby: return HostPresence::Standby;
    case ReplyState::Unknown: break;
    }
    return HostPresence::Unknown;
}

// Header values are short in practice; cap them so a malformed datagram
// cannot grow the host list's strings.
constexpr size_t kMaxHeaderValue = 64;

// Wait before looking a failing remote name up again: kRemoteResolveRetryMs,
// doubled per further failure, at most kRemoteResolveIntervalMs.
uint64_t lookup_retry_ms(unsigned failures) {
    const unsigned doublings = std::min(failures > 0 ? failures - 1 : 0u, 3u);
    return std::min(kRemoteResolveRetryMs << doublings, kRemoteResolveIntervalMs);
}

constexpr std::string_view kProtocolVersionPs4 = "00020020";  // CHIAKI_DISCOVERY_PROTOCOL_VERSION_PS4

} // namespace

ReplyState reply_state_from_http_code(int code) {
    if (code == 200) return ReplyState::Ready;
    if (code == 620) return ReplyState::Standby;
    return ReplyState::Unknown;
}

std::optional<DiscoveryReply> parse_discovery_reply(std::string_view datagram, uint32_t sender) {
    const size_t nul = datagram.find('\0');
    if (nul != std::string_view::npos) datagram = datagram.substr(0, nul);
    constexpr std::string_view kVersion = "HTTP/1.1 ";
    if (datagram.substr(0, kVersion.size()) != kVersion) return std::nullopt;
    datagram.remove_prefix(kVersion.size());
    const size_t status_end = datagram.find('\n');
    if (status_end == std::string_view::npos) return std::nullopt;

    int code = 0;
    size_t digits = 0;
    while (digits < status_end && datagram[digits] >= '0' && datagram[digits] <= '9') {
        if (digits == 4) return std::nullopt;
        code = code * 10 + (datagram[digits] - '0');
        ++digits;
    }
    if (digits == 0 || code == 0) return std::nullopt;

    DiscoveryReply reply;
    reply.state = reply_state_from_http_code(code);
    reply.sender = sender;
    std::string_view rest = datagram.substr(status_end + 1);
    while (!rest.empty()) {
        const size_t end = rest.find('\n');
        std::string_view line = rest.substr(0, end);
        rest = end == std::string_view::npos ? std::string_view{} : rest.substr(end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const size_t colon = line.find(':');
        if (colon == std::string_view::npos || colon == 0) continue;
        const std::string_view key = line.substr(0, colon);
        std::string_view value = line.substr(colon + 1);
        if (!value.empty() && value.front() == ' ') value.remove_prefix(1);
        if (value.empty() || value.size() > kMaxHeaderValue) continue;
        if (equals_ignore_case(key, "host-id"))
            reply.host_id = value;
        else if (equals_ignore_case(key, "host-type"))
            reply.host_type = value;
        else if (equals_ignore_case(key, "host-name"))
            reply.host_name = value;
        else if (equals_ignore_case(key, "device-discovery-protocol-version"))
            reply.protocol_version = value;
        else if (equals_ignore_case(key, "system-version"))
            reply.system_version = value;
    }
    return reply;
}

bool reply_is_ps5(const DiscoveryReply &reply) {
    if (reply.host_type == "PS4") return false;
    if (reply.host_type == "PS5") return true;
    return reply.protocol_version != kProtocolVersionPs4;
}

std::optional<uint64_t> wake_credential(const std::array<uint8_t, kLanKeySize> &regist_key) {
    // chiaki-ng gui/src/discoverymanager.cpp SendWakeup: cut at the first NUL,
    // reject more than 8 characters or anything toULongLong(16) rejects.
    // switch/src/host.cpp and cli/src/wakeup.c: strtoull(key, NULL, 16).
    char text[kLanKeySize + 1] = {};
    size_t length = 0;
    while (length < regist_key.size() && regist_key[length] != 0) {
        text[length] = static_cast<char>(regist_key[length]);
        ++length;
    }
    bool valid = length > 0 && length <= 8;
    for (size_t i = 0; valid && i < length; ++i) valid = is_hex_digit(text[i]);
    std::optional<uint64_t> credential;
    if (valid) credential = static_cast<uint64_t>(std::strtoull(text, nullptr, 16));
    volatile char *scrub = text;
    for (size_t i = 0; i < sizeof(text); ++i) scrub[i] = 0;
    return credential;
}

const char *host_presence_name(HostPresence presence) {
    switch (presence) {
    case HostPresence::Unknown: return "unknown";
    case HostPresence::Ready: return "ready";
    case HostPresence::Standby: return "standby";
    case HostPresence::Offline: return "offline";
    case HostPresence::Waking: return "waking";
    }
    return "unknown";
}

const char *wake_result_name(WakeResult result) {
    switch (result) {
    case WakeResult::None: return "none";
    case WakeResult::Pending: return "pending";
    case WakeResult::Succeeded: return "succeeded";
    case WakeResult::TimedOut: return "timed_out";
    case WakeResult::Failed: return "failed";
    }
    return "none";
}

void DiscoveryModel::set_hosts(const std::vector<LanHost> &hosts, uint64_t now_ms) {
    std::vector<Tracked> next;
    next.reserve(hosts.size());
    for (size_t i = 0; i < hosts.size(); ++i) {
        const LanHost &host = hosts[i];
        Tracked tracked;
        const auto previous = std::find_if(hosts_.begin(), hosts_.end(), [&](const Tracked &t) {
            return t.status.mac == host.mac;
        });
        const bool known = previous != hosts_.end();
        if (known) {
            tracked = *previous;
        } else {
            tracked.window_ms = now_ms;
        }
        tracked.status.index = i;
        tracked.status.nickname = host.nickname;
        tracked.status.mac = host.mac;
        tracked.status.host = host.host;
        tracked.status.ps5 = host.ps5;
        tracked.address = parse_ipv4(host.host);
        if (!known || tracked.remote_name != host.remote_host) {
            // New or edited remote address: its old answers say nothing.
            const auto literal = parse_ipv4(host.remote_host);
            tracked.remote_name = host.remote_host;
            tracked.remote_literal = literal.has_value();
            tracked.remote_address =
                literal && is_host_ipv4(*literal) ? literal : std::optional<uint32_t>{};
            tracked.looked_up = false;
            tracked.lookup_ok = false;
            tracked.lookup_failures = 0;
            tracked.lookup_ms = 0;
            forget_remote_answers(tracked, now_ms);
        }
        next.push_back(std::move(tracked));
    }
    hosts_ = std::move(next);
}

std::optional<size_t> DiscoveryModel::on_reply(const DiscoveryReply &reply, uint64_t now_ms,
                                               std::vector<ModelEvent> &events) {
    std::optional<size_t> index;
    bool by_mac = false;
    if (const auto mac = parse_mac(reply.host_id)) {
        for (size_t i = 0; i < hosts_.size() && !index; ++i)
            if (hosts_[i].status.mac == *mac) index = i;
        // A different MAC at a known address is a different console.
        by_mac = true;
    } else {
        for (size_t i = 0; i < hosts_.size() && !index; ++i)
            if (hosts_[i].address == reply.sender) index = i;
        for (size_t i = 0; i < hosts_.size() && !index; ++i)
            if (is_remote_sender(hosts_[i], reply.sender)) index = i;
    }
    if (!index) return std::nullopt;

    const Tracked &tracked = hosts_[*index];
    if (is_remote_sender(tracked, reply.sender)) {
        on_remote_reply(*index, reply, now_ms, events);
        return index;
    }
    // A console on a private network never answers from a public address
    // (e.g. a late answer to a remote probe whose name has moved on since):
    // no evidence for the LAN, and never a reason to heal its address.
    if (tracked.address && is_private_ipv4(*tracked.address) && !is_private_ipv4(reply.sender))
        return std::nullopt;
    on_lan_reply(*index, reply, by_mac, now_ms, events);
    return index;
}

void DiscoveryModel::on_lan_reply(size_t index, const DiscoveryReply &reply, bool by_mac,
                                  uint64_t now_ms, std::vector<ModelEvent> &events) {
    Tracked &tracked = hosts_[index];
    tracked.status.seen = true;
    tracked.status.last_seen_ms = now_ms;
    tracked.last_reply = reply.state;

    if (by_mac && tracked.address && *tracked.address != reply.sender &&
        is_host_ipv4(reply.sender)) {
        if (tracked.moving_to != reply.sender) {
            tracked.moving_to = reply.sender;
            tracked.moving_replies = 0;
        }
        ++tracked.moving_replies;
    } else {
        tracked.moving_replies = 0;
    }
    if (tracked.moving_replies >= kHostMoveConfirmations) {
        tracked.moving_replies = 0;
        tracked.address = reply.sender;
        tracked.status.host = format_ipv4(reply.sender);
        ModelEvent moved;
        moved.kind = ModelEvent::Kind::HostMoved;
        moved.index = index;
        moved.presence = tracked.status.presence;
        moved.mac = tracked.status.mac;
        moved.host = tracked.status.host;
        events.push_back(std::move(moved));
    }

    if (tracked.status.presence == HostPresence::Waking) {
        // A console that is booting keeps answering Standby; only Ready ends it.
        if (reply.state == ReplyState::Ready) succeed_wake(index, false, now_ms, events);
    } else {
        set_presence(index, settled(tracked, now_ms), events);
    }
}

void DiscoveryModel::on_remote_reply(size_t index, const DiscoveryReply &reply, uint64_t now_ms,
                                     std::vector<ModelEvent> &events) {
    Tracked &tracked = hosts_[index];
    tracked.remote_seen = true;
    tracked.remote_last_seen_ms = now_ms;
    tracked.remote_last_reply = reply.state;
    if (tracked.status.presence == HostPresence::Waking) {
        if (reply.state == ReplyState::Ready) succeed_wake(index, true, now_ms, events);
        return;
    }
    set_presence(index, settled(tracked, now_ms), events);
}

void DiscoveryModel::succeed_wake(size_t index, bool remote, uint64_t now_ms,
                                  std::vector<ModelEvent> &events) {
    Tracked &tracked = hosts_[index];
    tracked.status.wake = WakeResult::Succeeded;
    set_presence(index, Shown{HostPresence::Ready, remote}, events);
    ModelEvent ready;
    ready.kind = ModelEvent::Kind::HostReady;
    ready.index = index;
    ready.presence = HostPresence::Ready;
    ready.remote = remote;
    ready.elapsed_ms = elapsed(now_ms, tracked.wake_started_ms);
    events.push_back(ready);
}

void DiscoveryModel::tick(uint64_t now_ms, std::vector<ModelEvent> &events) {
    for (size_t i = 0; i < hosts_.size(); ++i) {
        Tracked &tracked = hosts_[i];
        if (tracked.status.presence == HostPresence::Waking) {
            if (elapsed(now_ms, tracked.wake_started_ms) < kWakeTimeoutMs) continue;
            tracked.status.wake = WakeResult::TimedOut;
            set_presence(i, settled(tracked, now_ms), events);
            ModelEvent timeout;
            timeout.kind = ModelEvent::Kind::WakeTimedOut;
            timeout.index = i;
            timeout.presence = tracked.status.presence;
            timeout.remote = tracked.status.remote;
            events.push_back(timeout);
            continue;
        }
        // Offline stays until an answer. Otherwise only the side the host
        // shows going quiet changes it: to the other side's fresh state, or
        // Offline (a stale state is never revived here).
        if (tracked.status.presence == HostPresence::Offline) continue;
        const HostPresence side = tracked.status.remote ? settled_remote(tracked, now_ms)
                                                        : settled_presence(tracked, now_ms);
        const bool quiet = tracked.status.remote
                               ? side != HostPresence::Ready && side != HostPresence::Standby
                               : side == HostPresence::Offline;
        if (!quiet) continue;
        Shown next = settled(tracked, now_ms);
        if (next.presence == HostPresence::Unknown) next = Shown{HostPresence::Offline, false};
        set_presence(i, next, events);
    }
}

bool DiscoveryModel::begin_wake(size_t index, uint64_t now_ms, std::vector<ModelEvent> &events) {
    if (index >= hosts_.size()) return false;
    // Waking shows the route the wake takes (wake_target).
    const auto target = wake_target(index);
    Tracked &tracked = hosts_[index];
    tracked.status.wake = WakeResult::Pending;
    tracked.wake_started_ms = now_ms;
    set_presence(index, Shown{HostPresence::Waking, target && target->remote}, events);
    return true;
}

void DiscoveryModel::fail_wake(size_t index, uint64_t now_ms, std::vector<ModelEvent> &events) {
    if (index >= hosts_.size()) return;
    Tracked &tracked = hosts_[index];
    tracked.status.wake = WakeResult::Failed;
    if (tracked.status.presence == HostPresence::Waking)
        set_presence(index, settled(tracked, now_ms), events);
}

void DiscoveryModel::restart_window(uint64_t now_ms) {
    for (Tracked &tracked : hosts_) {
        // An Offline host stays so until it answers; reviving its old state
        // would show a console that went away while the stream ran.
        if (tracked.status.presence == HostPresence::Offline) continue;
        if (tracked.status.remote)
            tracked.remote_window_ms = now_ms;
        else
            tracked.window_ms = now_ms;
    }
}

std::vector<ProbeTarget> DiscoveryModel::probe_targets() const {
    std::vector<ProbeTarget> targets;
    for (const Tracked &tracked : hosts_) {
        if (!tracked.address || !is_host_ipv4(*tracked.address)) continue;
        const ProbeTarget target{*tracked.address, tracked.status.ps5};
        if (std::find(targets.begin(), targets.end(), target) == targets.end())
            targets.push_back(target);
    }
    return targets;
}

std::vector<ProbeTarget> DiscoveryModel::remote_probe_targets(uint64_t now_ms) const {
    std::vector<ProbeTarget> targets;
    for (const Tracked &tracked : hosts_) {
        if (!tracked.remote_address || !lan_quiet(tracked, now_ms)) continue;
        if (tracked.address == *tracked.remote_address) continue;  // the LAN probe covers it
        const ProbeTarget target{*tracked.remote_address, tracked.status.ps5};
        if (std::find(targets.begin(), targets.end(), target) == targets.end())
            targets.push_back(target);
    }
    return targets;
}

std::vector<RemoteLookup> DiscoveryModel::remote_lookups(uint64_t now_ms) const {
    std::vector<RemoteLookup> lookups;
    for (size_t i = 0; i < hosts_.size(); ++i) {
        const Tracked &tracked = hosts_[i];
        if (tracked.remote_name.empty() || tracked.remote_literal || !lan_quiet(tracked, now_ms))
            continue;
        if (tracked.looked_up &&
            elapsed(now_ms, tracked.lookup_ms) < (tracked.lookup_ok
                                                      ? kRemoteResolveIntervalMs
                                                      : lookup_retry_ms(tracked.lookup_failures)))
            continue;
        lookups.push_back(RemoteLookup{i, tracked.remote_name});
    }
    return lookups;
}

void DiscoveryModel::forget_remote_answers(Tracked &tracked, uint64_t now_ms) {
    tracked.remote_seen = false;
    tracked.remote_last_seen_ms = 0;
    tracked.remote_last_reply = ReplyState::Unknown;
    tracked.remote_window_ms = now_ms;
    if (!tracked.status.remote) return;
    if (tracked.status.presence == HostPresence::Waking) tracked.status.wake = WakeResult::Failed;
    tracked.status.presence = HostPresence::Unknown;
    tracked.status.remote = false;
}

std::optional<bool> DiscoveryModel::set_remote_address(size_t index, const std::string &name,
                                                       std::optional<uint32_t> address,
                                                       uint64_t now_ms) {
    if (index >= hosts_.size()) return std::nullopt;
    Tracked &tracked = hosts_[index];
    if (tracked.remote_literal || tracked.remote_name.empty() || tracked.remote_name != name)
        return std::nullopt;
    const bool first = !tracked.looked_up;
    const bool was_ok = tracked.looked_up && tracked.lookup_ok;
    tracked.looked_up = true;
    tracked.lookup_ms = now_ms;
    if (!address || !is_host_ipv4(*address)) {
        tracked.lookup_ok = false;  // keeps probing the last address meanwhile
        ++tracked.lookup_failures;
        if (first || was_ok) return false;
        return std::nullopt;
    }
    tracked.lookup_ok = true;
    tracked.lookup_failures = 0;
    const bool moved = tracked.remote_address != *address;
    // The name points elsewhere now (a DDNS update): forget the old address.
    if (moved && tracked.remote_address) forget_remote_answers(tracked, now_ms);
    tracked.remote_address = *address;
    if (moved || !was_ok) return true;
    return std::nullopt;
}

bool DiscoveryModel::is_remote_address(uint32_t address) const {
    return std::any_of(hosts_.begin(), hosts_.end(),
                       [&](const Tracked &tracked) { return is_remote_sender(tracked, address); });
}

std::optional<WakeTarget> DiscoveryModel::wake_target(size_t index) const {
    if (index >= hosts_.size()) return std::nullopt;
    const Tracked &tracked = hosts_[index];
    if (tracked.status.remote && tracked.remote_address)
        return WakeTarget{*tracked.remote_address, true};
    if (tracked.address && is_host_ipv4(*tracked.address)) return WakeTarget{*tracked.address, false};
    return std::nullopt;
}

std::vector<HostStatus> DiscoveryModel::statuses() const {
    std::vector<HostStatus> result;
    result.reserve(hosts_.size());
    for (const Tracked &tracked : hosts_) result.push_back(tracked.status);
    return result;
}

HostPresence DiscoveryModel::settled_presence(const Tracked &tracked, uint64_t now_ms) const {
    const uint64_t since = tracked.status.seen
                               ? std::max(tracked.status.last_seen_ms, tracked.window_ms)
                               : tracked.window_ms;
    if (elapsed(now_ms, since) >= kDiscoveryOfflineAfterMs) return HostPresence::Offline;
    if (!tracked.status.seen) return HostPresence::Unknown;
    return presence_from_reply(tracked.last_reply);
}

HostPresence DiscoveryModel::settled_remote(const Tracked &tracked, uint64_t now_ms) const {
    if (!tracked.remote_seen) return HostPresence::Unknown;
    const uint64_t since = std::max(tracked.remote_last_seen_ms, tracked.remote_window_ms);
    if (elapsed(now_ms, since) >= kDiscoveryOfflineAfterMs) return HostPresence::Offline;
    return presence_from_reply(tracked.remote_last_reply);
}

DiscoveryModel::Shown DiscoveryModel::settled(const Tracked &tracked, uint64_t now_ms) const {
    const HostPresence lan = settled_presence(tracked, now_ms);
    if (lan == HostPresence::Ready || lan == HostPresence::Standby) return Shown{lan, false};
    const HostPresence remote = settled_remote(tracked, now_ms);
    if (remote == HostPresence::Ready || remote == HostPresence::Standby) return Shown{remote, true};
    return Shown{lan, false};
}

bool DiscoveryModel::lan_quiet(const Tracked &tracked, uint64_t now_ms) const {
    const uint64_t since = tracked.status.seen
                               ? std::max(tracked.status.last_seen_ms, tracked.window_ms)
                               : tracked.window_ms;
    return elapsed(now_ms, since) >= kRemoteProbeAfterMs;
}

bool DiscoveryModel::is_remote_sender(const Tracked &tracked, uint32_t sender) const {
    return tracked.remote_address && *tracked.remote_address == sender && tracked.address != sender;
}

void DiscoveryModel::set_presence(size_t index, Shown shown, std::vector<ModelEvent> &events) {
    HostStatus &status = hosts_[index].status;
    if (status.presence == shown.presence && status.remote == shown.remote) return;
    status.presence = shown.presence;
    status.remote = shown.remote;
    ModelEvent event;
    event.kind = ModelEvent::Kind::Presence;
    event.index = index;
    event.presence = shown.presence;
    event.remote = shown.remote;
    events.push_back(event);
}

void BroadcastVerdict::on_broadcast_sent(bool sent) {
    if (decided_) return;
    if (sent) {
        send_failures_ = 0;
        return;
    }
    if (++send_failures_ >= kBroadcastVerdictSendFailures) decide(false);
}

void BroadcastVerdict::on_known_reply(bool via_broadcast, uint64_t now_ms) {
    if (decided_) return;
    if (via_broadcast) {
        decide(true);
        return;
    }
    if (!first_unicast_ms_) first_unicast_ms_ = now_ms;
}

void BroadcastVerdict::on_resume() {
    if (decided_) return;
    first_unicast_ms_.reset();
    send_failures_ = 0;
}

std::optional<bool> BroadcastVerdict::take(uint64_t now_ms) {
    if (!decided_ && first_unicast_ms_ &&
        elapsed(now_ms, *first_unicast_ms_) >= kBroadcastVerdictGraceMs)
        decide(false);
    if (!decided_ || reported_) return std::nullopt;
    reported_ = true;
    return result_;
}

void BroadcastVerdict::decide(bool result) {
    decided_ = true;
    result_ = result;
}

bool DiscoveredConsoles::on_reply(const DiscoveryReply &reply, uint64_t now_ms) {
    const auto mac = parse_mac(reply.host_id);
    if (!mac || reply.state == ReplyState::Unknown) return false;
    DiscoveredConsole entry;
    entry.mac = *mac;
    entry.nickname = reply.host_name.substr(0, 64);
    entry.host = format_ipv4(reply.sender);
    entry.ps5 = reply_is_ps5(reply);
    entry.system_version = reply.system_version;
    entry.state = reply.state;
    entry.last_seen_ms = now_ms;
    for (DiscoveredConsole &known : consoles_) {
        if (known.mac != entry.mac) continue;
        known = std::move(entry);
        return true;
    }
    if (consoles_.size() >= kDiscoveredConsolesMax) return false;
    consoles_.push_back(std::move(entry));
    return true;
}

void DiscoveredConsoles::prune(uint64_t now_ms) {
    consoles_.erase(std::remove_if(consoles_.begin(), consoles_.end(),
                                   [now_ms](const DiscoveredConsole &console) {
                                       return elapsed(now_ms, console.last_seen_ms) >=
                                              kDiscoveryOfflineAfterMs;
                                   }),
                    consoles_.end());
}

} // namespace lanplay
