// SPDX-License-Identifier: GPL-3.0-or-later
// Sony's names over DNS-over-HTTPS when the console's own DNS blocks them.
//
// DNS filters on jailbroken consoles (nanoDNS and the like) answer Sony's
// names with 0.0.0.0 or the console's own address. While "Play over PSN" is on,
// LanPlay looks those names up itself: first the system answer, and only when
// that is missing or holds no public address, RFC 8484 queries
// (application/dns-message) to resolvers addressed by IP. The system DNS and
// every other name stay as they are. Everything here is pure or takes its
// transport as a function, so it is host-tested; the libcurl transport and the
// getaddrinfo hook are in src/lan_net_defaults.cpp.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lanplay {

// The names LanPlay resolves itself: these domains and everything below them.
inline constexpr std::array<std::string_view, 4> kPsnDnsSuffixes = {
    "playstation.net", "playstation.com", "sony.com", "sonyentertainmentnetwork.com"};
// Tried in this order. Addressed by IP, so no lookup is needed to reach them.
inline constexpr std::array<const char *, 2> kPsnDohUrls = {"https://1.1.1.1/dns-query",
                                                            "https://8.8.8.8/dns-query"};
inline constexpr size_t kPsnDnsMaxMessageBytes = 65535;
inline constexpr size_t kPsnDnsMaxAddresses = 8;  // kept from one answer
inline constexpr size_t kPsnDnsCacheSize = 32;    // names
inline constexpr uint32_t kPsnDnsMinTtlSeconds = 10;
inline constexpr uint32_t kPsnDnsMaxTtlSeconds = 3600;

// True for one of kPsnDnsSuffixes or a name below it: letters, digits and
// inner hyphens, labels of 1-63 characters, any case, one trailing dot.
bool psn_dns_name(std::string_view host);

// Addresses are in host byte order (0xC0000201 is 192.0.2.1). Not public:
// 0.0.0.0/8, loopback, 10/8, 172.16/12, 192.168/16, link-local 169.254/16,
// carrier-grade NAT 100.64/10, multicast and reserved (224/3), and `self`, the
// console's own address (0 when unknown).
bool psn_dns_public(uint32_t address, uint32_t self);
// The rule for falling back to DNS-over-HTTPS: the system answer is missing
// (empty) or holds no public address.
bool psn_dns_blocked(const std::vector<uint32_t> &answer, uint32_t self);

// RFC 1035 query for the A record of `host`: ID 0 (RFC 8484 section 4.1),
// recursion desired, the name in lowercase. Empty when `host` is not a valid
// name.
std::vector<uint8_t> psn_dns_query(std::string_view host);

// Logged as numbers ("result=2"), so keep the values.
enum class PsnDnsResult : uint8_t {
    Ok = 0,
    Http = 1,           // no HTTP 200 answer from the resolver
    Malformed = 2,      // not a valid DNS response
    Truncated = 3,      // cut short, or the TC flag is set
    Mismatch = 4,       // the answer to another question
    ServerFailure = 5,  // RCODE other than NOERROR and NXDOMAIN
    NoName = 6,         // NXDOMAIN
    NoAddress = 7,      // no (public) IPv4 address at the end of the CNAME chain
    Off = 8,            // "Play over PSN" is off
    Skipped = 9,        // not one of Sony's names
};

struct PsnDnsAnswer {
    PsnDnsResult result = PsnDnsResult::Malformed;
    std::vector<uint32_t> addresses;  // A records of the name the CNAME chain ends at
    uint32_t ttl = 0;                 // smallest TTL along the chain, in seconds
};

// Parses a DNS response to psn_dns_query(host). Follows CNAME records (at
// most 8, no loops), ignores other types and classes and the authority and
// additional sections. Never reads outside `message`.
PsnDnsAnswer psn_dns_parse(const std::vector<uint8_t> &message, std::string_view host);

// One HTTPS exchange with a resolver: POST of `query`, the body of an HTTP 200
// reply. `ok` is false for anything else.
struct PsnDohReply {
    bool ok = false;
    std::vector<uint8_t> body;
};
using PsnDohPost = std::function<PsnDohReply(const std::string &url, const std::vector<uint8_t> &query)>;
// Receives " psn_dns=doh system=... result=N resolver=N": flags and numbers
// only, never a name or an address.
using PsnDnsLog = std::function<void(const std::string &detail)>;

struct PsnDnsLookup {
    PsnDnsResult result = PsnDnsResult::Off;
    std::vector<uint32_t> addresses;  // public ones only
    int resolver = 0;                 // 1-based index into kPsnDohUrls; 0 when none answered
};

// Thread-safe: the getaddrinfo hook runs on whichever thread looks a name up.
// The network calls run without the lock held.
class PsnDnsResolver {
public:
    explicit PsnDnsResolver(PsnDohPost post, PsnDnsLog log = {});
    PsnDnsResolver(const PsnDnsResolver &) = delete;
    PsnDnsResolver &operator=(const PsnDnsResolver &) = delete;

    // Follows "Play over PSN". Off forgets every cached answer.
    void set_enabled(bool enabled);
    bool enabled() const;
    void set_self_address(uint32_t address);
    uint32_t self_address() const;
    // Enabled and one of Sony's names: the getaddrinfo hook takes it.
    bool handles(std::string_view host) const;
    // A DNS-over-HTTPS answer still within its TTL at `now_ms` (monotonic).
    std::optional<std::vector<uint32_t>> cached(std::string_view host, int64_t now_ms);
    // Blocking: asks the resolvers in turn until one gives a public address,
    // and caches that answer for its TTL (kPsnDnsMinTtlSeconds to
    // kPsnDnsMaxTtlSeconds). `system_answered` only goes to the log: whether
    // the system DNS gave a blocked answer or none at all.
    PsnDnsLookup resolve(std::string_view host, int64_t now_ms, bool system_answered);
    size_t cache_size() const;

private:
    struct Entry {
        std::string name;
        std::vector<uint32_t> addresses;
        int64_t expires_ms = 0;
    };

    void store_locked(const std::string &name, std::vector<uint32_t> addresses,
                      uint32_t ttl, int64_t now_ms);

    PsnDohPost post_;
    PsnDnsLog log_;
    mutable std::mutex mutex_;
    bool enabled_ = false;
    uint32_t self_ = 0;
    uint64_t generation_ = 0;  // changes on every switch, so late answers are dropped
    std::vector<Entry> cache_;
};

#if CLOUDPLAY_PS5
// The resolver behind the getaddrinfo hook, with the libcurl transport
// (src/lan_net_defaults.cpp). main.cpp switches it with "Play over PSN".
PsnDnsResolver &psn_dns_resolver();
#endif

} // namespace lanplay
