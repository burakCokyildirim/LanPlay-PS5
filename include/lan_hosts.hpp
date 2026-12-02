// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lanplay {

inline constexpr const char *kLanHostsPath = "/download0/lan_hosts.json";
inline constexpr size_t kLanHostsMaxBytes = 64 * 1024;
inline constexpr size_t kLanKeySize = 16;  // CHIAKI_SESSION_AUTH_SIZE / morning
inline constexpr uint32_t kPs5TargetMin = 1000000;
// Longest DNS name in text form (RFC 1035), the limit of a remote address.
inline constexpr size_t kRemoteAddressMaxLength = 253;

using LanMac = std::array<uint8_t, 6>;

// One registered console from lan_hosts.json v1 (schema in docs/ARCHITECTURE.md).
// regist_key and morning are secrets: never log or print them.
struct LanHost {
    std::string nickname;
    LanMac mac{};
    uint32_t target = 0;
    bool ps5 = false;
    std::string host;
    // Optional "remote_host": the console's address from outside the home
    // (a public IPv4 or a DDNS name, routed by port forwarding), in the form
    // normalize_remote_address() returns. Empty when not set. Never log it.
    std::string remote_host;
    std::array<uint8_t, kLanKeySize> regist_key{};  // -> ChiakiConnectInfo.regist_key
    std::array<uint8_t, kLanKeySize> morning{};     // rp_key -> ChiakiConnectInfo.morning
    uint32_t rp_key_type = 0;
};

struct LanHostsResult {
    std::vector<LanHost> hosts;
    // Number of entries that were present but rejected. Error text never
    // contains key material.
    size_t rejected = 0;
    std::string error;  // non-empty if the document itself is unusable
};

// Parses a lan_hosts.json document. Entries with a bad MAC, missing host or
// wrong key length are skipped and counted in `rejected`. An unusable
// "remote_host" is dropped without rejecting its entry.
LanHostsResult parse_lan_hosts(std::string_view json_text);

// Reads and parses kLanHostsPath (or `path`). Missing file -> empty result
// with error "missing".
LanHostsResult load_lan_hosts(const std::string &path = kLanHostsPath);

// Writing. The serialized text holds key material: never log it.

// A lan_hosts.json v1 document for `hosts` (keys as lowercase hex;
// "remote_host" only when set). Members LanHost does not know are not kept,
// so changes to existing entries (the manual IP and remote address edits) go
// through update_host_ip / update_host_remote instead; this is for writing a
// new list (registration). Load, change and save under one caller: the lock
// only covers the write.
std::string serialize_lan_hosts(const std::vector<LanHost> &hosts);

// Atomically replaces `path` with serialize_lan_hosts(hosts).
bool save_lan_hosts(const std::vector<LanHost> &hosts, const std::string &path = kLanHostsPath);

// Result of update_host_ip and update_host_remote.
enum class HostIpUpdate : uint8_t {
    Updated,          // at least one entry now has the new address
    Unchanged,        // every matching entry already had it
    NotFound,         // no entry has this MAC
    InvalidAddress,   // not a usable IPv4 host address (see is_host_ipv4) / remote address
    InvalidDocument,  // not a lan_hosts.json v1 document
    ReadFailed,
    WriteFailed,
};
const char *host_ip_update_name(HostIpUpdate result);

// Sets "host" of every entry whose MAC is `mac` to `address` (canonical
// dotted quad). Every other member of every entry, the key strings included,
// keeps its exact text; member order is kept too.
HostIpUpdate update_host_ip_in_document(std::string &json_text, const LanMac &mac,
                                        std::string_view address);

// Read-modify-write of `path` with update_host_ip_in_document and an atomic
// save. Serialized with save_lan_hosts, so it is safe from several threads.
HostIpUpdate update_host_ip(const LanMac &mac, std::string_view address,
                            const std::string &path = kLanHostsPath);

// Sets "remote_host" of every entry whose MAC is `mac` (placed right after
// "host"), or removes the member when `remote` is empty. `remote` must be in
// the form normalize_remote_address() returns (InvalidAddress otherwise).
// Every other member keeps its exact text and order, like update_host_ip.
HostIpUpdate update_host_remote_in_document(std::string &json_text, const LanMac &mac,
                                            std::string_view remote);
// Read-modify-write of `path` with update_host_remote_in_document; same lock
// and atomic save as update_host_ip.
HostIpUpdate update_host_remote(const LanMac &mac, std::string_view remote,
                                const std::string &path = kLanHostsPath);

// MAC text: "aa:bb:cc:dd:ee:ff", "AA-BB-CC-DD-EE-FF" or 12 bare hex digits
// (the discovery "host-id" form).
std::optional<LanMac> parse_mac(std::string_view text);
std::string format_mac(const LanMac &mac);  // lowercase, ':'-separated

// IPv4. Addresses are in host byte order.

// Strict dotted quad: four decimal octets 0-255, no leading zeros, no spaces.
std::optional<uint32_t> parse_ipv4(std::string_view text);
std::string format_ipv4(uint32_t address);
// True when `address` can be a console on the LAN: not 0.0.0.0/8, not
// loopback 127/8, not multicast/reserved 224.0.0.0 and up (255.255.255.255
// included).
bool is_host_ipv4(uint32_t address);
// Manual IP edit: trims surrounding whitespace and returns the canonical
// dotted quad when the text is a usable host address, otherwise nullopt.
std::optional<std::string> normalize_host_ipv4(std::string_view input);
// RFC 1918 (10/8, 172.16/12, 192.168/16) or link-local 169.254/16: where a
// console on a home network lives. Carrier-grade NAT (100.64/10) is not.
bool is_private_ipv4(uint32_t address);

// Remote address: an IPv4 host address (is_host_ipv4) or a DNS name of at
// most kRemoteAddressMaxLength characters, with labels of 1-63 letters,
// digits and inner hyphens and a last label that is not all digits. IPv6,
// ports, URLs and "localhost" are refused. Trims surrounding whitespace and
// returns the canonical form (dotted quad, or the name in lowercase without a
// trailing dot), otherwise nullopt (also for empty text).
std::optional<std::string> normalize_remote_address(std::string_view input);
// The remote address edit: "" (clear) for blank text, the canonical form for
// a valid address, nullopt otherwise.
std::optional<std::string> parse_remote_address_input(std::string_view input);

} // namespace lanplay
