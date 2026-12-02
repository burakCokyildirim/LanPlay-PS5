// SPDX-License-Identifier: GPL-3.0-or-later
// Pure discovery logic (no sockets, injected clock): reply parsing, host
// matching, Ready/Standby/Offline/Waking states, wake timeout, IP change
// detection, the broadcast verdict for STATUS.md A3 and the wake credential.
#pragma once

#include "lan_hosts.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lanplay {

inline constexpr uint16_t kDiscoveryPortPs5 = 9302;  // CHIAKI_DISCOVERY_PORT_PS5
inline constexpr uint16_t kDiscoveryPortPs4 = 987;   // CHIAKI_DISCOVERY_PORT_PS4
inline constexpr uint64_t kDiscoveryProbeIntervalMs = 2500;
inline constexpr uint64_t kDiscoveryOfflineAfterMs = 8000;
inline constexpr uint64_t kWakeTimeoutMs = 30000;
// After the first unicast reply from a known host, broadcast has this long to
// produce a reply of its own before it is judged not working.
inline constexpr uint64_t kBroadcastVerdictGraceMs = 2 * kDiscoveryProbeIntervalMs;
inline constexpr unsigned kBroadcastVerdictSendFailures = 3;
// Replies in a row from one new address before a console counts as moved,
// so a stray datagram or a console flapping between two links does not
// rewrite lan_hosts.json.
inline constexpr unsigned kHostMoveConfirmations = 2;

// Same numeric values as ChiakiDiscoveryHostState (static_assert in
// lan_discovery_chiaki.cpp).
enum class ReplyState : uint8_t { Unknown = 0, Ready = 1, Standby = 2 };

// One answer to a SRCH probe.
struct DiscoveryReply {
    ReplyState state = ReplyState::Unknown;
    uint32_t sender = 0;           // IPv4, host byte order
    std::string host_id;           // console MAC as 12 hex digits
    std::string host_type;         // "PS5" / "PS4"
    std::string host_name;
    std::string protocol_version;  // device-discovery-protocol-version
    std::string system_version;    // system-version, e.g. "11508011"
};

// chiaki_discovery_srch_response_parse: HTTP 200 -> Ready, 620 -> Standby.
ReplyState reply_state_from_http_code(int code);

// Parses a discovery datagram ("HTTP/1.1 620 Server Standby\nhost-id:..."),
// following chiaki's http response parser. nullopt if it is not a response.
std::optional<DiscoveryReply> parse_discovery_reply(std::string_view datagram, uint32_t sender);

// By "host-type", else by the protocol version (chiaki_discovery_host_is_ps5).
bool reply_is_ps5(const DiscoveryReply &reply);

// Wake credential, as chiaki-ng's DiscoveryManager::SendWakeup computes it:
// the ASCII regist key up to its first NUL, 1-8 hex digits, read with
// strtoull(..., 16). nullopt for keys upstream rejects. The value is secret.
std::optional<uint64_t> wake_credential(const std::array<uint8_t, kLanKeySize> &regist_key);

// Card badge. Unknown = not heard from yet (or an unexpected reply code).
enum class HostPresence : uint8_t { Unknown, Ready, Standby, Offline, Waking };
// Result of the last wake() of a host; stays until the next wake.
enum class WakeResult : uint8_t { None, Pending, Succeeded, TimedOut, Failed };
const char *host_presence_name(HostPresence presence);
const char *wake_result_name(WakeResult result);

struct HostStatus {
    size_t index = 0;          // position in the hosts list given to the service
    std::string nickname;
    LanMac mac{};
    std::string host;          // current address (healed when the console moved)
    bool ps5 = false;
    HostPresence presence = HostPresence::Unknown;
    bool seen = false;         // a reply was matched to this host
    uint64_t last_seen_ms = 0; // service clock of the last reply, valid if `seen`
    WakeResult wake = WakeResult::None;

    bool operator==(const HostStatus &) const = default;
};

struct ModelEvent {
    enum class Kind : uint8_t {
        Presence,      // presence changed
        HostReady,     // a waking host answered Ready
        WakeTimedOut,  // no Ready within kWakeTimeoutMs
        HostMoved,     // the console's MAC answered kHostMoveConfirmations times
                       // in a row from a new IPv4 address
    };
    Kind kind = Kind::Presence;
    size_t index = 0;
    HostPresence presence = HostPresence::Unknown;
    uint64_t elapsed_ms = 0;  // HostReady: since the wake packet
    LanMac mac{};             // HostMoved: the console. Never log it.
    std::string host;         // HostMoved: the new address. Never log it.
};

struct ProbeTarget {
    uint32_t address = 0;  // IPv4, host byte order
    bool ps5 = true;

    bool operator==(const ProbeTarget &) const = default;
};

class DiscoveryModel {
public:
    // Replaces the host list. Hosts whose MAC was tracked before keep their
    // state; new ones start Unknown with a fresh offline window.
    void set_hosts(const std::vector<LanHost> &hosts, uint64_t now_ms);

    // Applies a reply. Matching is by MAC from "host-id"; only replies without
    // a usable host-id fall back to the sender address. Returns the matched
    // index, or nullopt for a console that is not in the list.
    std::optional<size_t> on_reply(const DiscoveryReply &reply, uint64_t now_ms,
                                   std::vector<ModelEvent> &events);

    // Offline after kDiscoveryOfflineAfterMs without a reply; wake timeout.
    void tick(uint64_t now_ms, std::vector<ModelEvent> &events);

    // Waking until a Ready reply or kWakeTimeoutMs. False for a bad index.
    bool begin_wake(size_t index, uint64_t now_ms, std::vector<ModelEvent> &events);
    // The wake packet could not be sent (or the key is unusable).
    void fail_wake(size_t index, uint64_t now_ms, std::vector<ModelEvent> &events);

    // After a pause: every host gets a fresh offline window, so the last known
    // state is kept until fresh replies arrive.
    void restart_window(uint64_t now_ms);

    // Unique unicast probe destinations (hosts whose address is IPv4).
    std::vector<ProbeTarget> probe_targets() const;
    std::vector<HostStatus> statuses() const;
    const HostStatus *status(size_t index) const {
        return index < hosts_.size() ? &hosts_[index].status : nullptr;
    }
    size_t size() const { return hosts_.size(); }

private:
    struct Tracked {
        HostStatus status;
        std::optional<uint32_t> address;  // nullopt: host is not an IPv4 literal
        ReplyState last_reply = ReplyState::Unknown;
        uint64_t window_ms = 0;           // offline timing starts here at the earliest
        uint64_t wake_started_ms = 0;
        uint32_t moving_to = 0;      // candidate new address
        unsigned moving_replies = 0; // consecutive replies from moving_to
    };

    HostPresence settled_presence(const Tracked &tracked, uint64_t now_ms) const;
    void set_presence(size_t index, HostPresence presence, std::vector<ModelEvent> &events);

    std::vector<Tracked> hosts_;
};

// A console that answered a probe, registered or not. The setup page offers
// these for PIN registration (GET /consoles "discovered").
struct DiscoveredConsole {
    LanMac mac{};
    std::string nickname;  // "host-name"
    std::string host;      // address it answered from, dotted quad
    bool ps5 = true;       // reply_is_ps5()
    std::string system_version;  // picks the registration target of a PS4
    ReplyState state = ReplyState::Unknown;
    uint64_t last_seen_ms = 0;

    bool operator==(const DiscoveredConsole &) const = default;
};

inline constexpr size_t kDiscoveredConsolesMax = 16;

// Consoles heard from within kDiscoveryOfflineAfterMs, one entry per MAC.
class DiscoveredConsoles {
public:
    // False for replies without a usable host-id (or a full list).
    bool on_reply(const DiscoveryReply &reply, uint64_t now_ms);
    void prune(uint64_t now_ms);
    void clear() { consoles_.clear(); }
    const std::vector<DiscoveredConsole> &consoles() const { return consoles_; }

private:
    std::vector<DiscoveredConsole> consoles_;
};

// Decides once per run whether broadcast probes reach consoles (A3):
//  true  - a known console answered on the broadcast socket;
//  false - a known console answered unicast but not broadcast within
//          kBroadcastVerdictGraceMs, or kBroadcastVerdictSendFailures
//          broadcast sends failed in a row.
// Undecided while no known console answers at all.
class BroadcastVerdict {
public:
    void on_broadcast_sent(bool sent);
    void on_known_reply(bool via_broadcast, uint64_t now_ms);
    // A pause stops probing, so pending unicast evidence is dropped.
    void on_resume();
    // Returns the verdict the first time it is available, then nullopt.
    std::optional<bool> take(uint64_t now_ms);

private:
    void decide(bool result);

    bool decided_ = false;
    bool reported_ = false;
    bool result_ = false;
    unsigned send_failures_ = 0;
    std::optional<uint64_t> first_unicast_ms_;
};

} // namespace lanplay
