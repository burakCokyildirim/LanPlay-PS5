// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_console_target.hpp"

#include "lan_hosts.hpp"

namespace lanplay {
namespace {

// Bounds from chiaki_discovery_host_system_version_target().
constexpr uint32_t kPs4Version8 = 8000000;  // >= 8.00: Remote Play 10
constexpr uint32_t kPs4Version7 = 7000000;  // >= 7.00: Remote Play 9
constexpr size_t kMaxVersionDigits = 9;

bool same_address(std::string_view a, std::string_view b) {
    const auto left = parse_ipv4(a);
    const auto right = parse_ipv4(b);
    return left && right ? *left == *right : a == b;
}

} // namespace

uint32_t ps4_target_from_system_version(std::string_view version) {
    uint32_t value = 0;
    size_t digits = 0;
    for (const char ch : version) {
        if (ch < '0' || ch > '9') break;  // atoi stops here too
        if (++digits > kMaxVersionDigits) return kTargetUnknown;
        value = value * 10 + static_cast<uint32_t>(ch - '0');
    }
    if (value >= kPs4Version8) return kRegistTargetPs4_10;
    if (value >= kPs4Version7) return kRegistTargetPs4_9;
    if (value > 0) return kRegistTargetPs4_8;
    return kTargetUnknown;
}

std::vector<uint32_t> regist_targets(std::string_view host,
                                     const std::vector<DiscoveredConsole> &discovered) {
    for (const DiscoveredConsole &console : discovered) {
        if (!same_address(console.host, host)) continue;
        if (console.ps5) return {kRegistTargetPs5};
        const uint32_t target = ps4_target_from_system_version(console.system_version);
        if (target == kRegistTargetPs4_8) return {};
        return {target == kTargetUnknown ? kRegistTargetPs4_10 : target};
    }
    return {kRegistTargetPs5, kRegistTargetPs4_10};
}

bool regist_may_try_next_target(RegistError error) {
    return error == RegistError::Unreachable || error == RegistError::LinkScreenClosed;
}

} // namespace lanplay
