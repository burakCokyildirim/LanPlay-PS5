// SPDX-License-Identifier: GPL-3.0-or-later
// PS4-specific choices: registration target and touch coordinates.
#include "lan_console_target.hpp"
#include "lan_touch.hpp"

#include <cassert>
#include <vector>

using namespace lanplay;

namespace {

DiscoveredConsole console(const char *host, bool ps5, const char *version) {
    DiscoveredConsole value;
    value.host = host;
    value.ps5 = ps5;
    value.system_version = version;
    return value;
}

void maps_system_versions() {
    assert(ps4_target_from_system_version("11508011") == kRegistTargetPs4_10);
    assert(ps4_target_from_system_version("08000000") == kRegistTargetPs4_10);
    assert(ps4_target_from_system_version("07999999") == kRegistTargetPs4_9);
    assert(ps4_target_from_system_version("07000000") == kRegistTargetPs4_9);
    assert(ps4_target_from_system_version("06720000") == kRegistTargetPs4_8);
    assert(ps4_target_from_system_version("") == kTargetUnknown);
    assert(ps4_target_from_system_version("abc") == kTargetUnknown);
    assert(ps4_target_from_system_version("99999999999") == kTargetUnknown);
}

void picks_targets_for_discovered_consoles() {
    const std::vector<DiscoveredConsole> found = {
        console("192.168.1.10", true, "09040001"), console("192.168.1.11", false, "11508011"),
        console("192.168.1.12", false, "07550000"), console("192.168.1.13", false, "05050000"),
        console("192.168.1.14", false, ""), console("192.168.1.15", true, "00000001")};
    assert(regist_targets("192.168.1.10", found) == std::vector<uint32_t>{kRegistTargetPs5});
    assert(regist_targets("192.168.1.11", found) == std::vector<uint32_t>{kRegistTargetPs4_10});
    assert(regist_targets("192.168.1.12", found) == std::vector<uint32_t>{kRegistTargetPs4_9});
    assert(regist_targets("192.168.1.13", found).empty());  // needs an online ID
    assert(regist_targets("192.168.1.14", found) == std::vector<uint32_t>{kRegistTargetPs4_10});
    assert(regist_targets("192.168.1.15", found) == std::vector<uint32_t>{kRegistTargetPs5});
}

void tries_both_types_for_a_typed_address() {
    const std::vector<uint32_t> both = {kRegistTargetPs5, kRegistTargetPs4_10};
    assert(regist_targets("192.168.1.99", {}) == both);
    assert(regist_targets("192.168.1.99", {console("192.168.1.9", false, "11508011")}) == both);
}

void only_retries_before_a_pin_was_sent() {
    assert(regist_may_try_next_target(RegistError::Unreachable));
    assert(regist_may_try_next_target(RegistError::LinkScreenClosed));
    for (const RegistError error :
         {RegistError::None, RegistError::WrongPin, RegistError::NoResponse,
          RegistError::AccountRejected, RegistError::ConsoleBusy, RegistError::Rejected,
          RegistError::BadResponse, RegistError::AlreadyRegistered, RegistError::Internal})
        assert(!regist_may_try_next_target(error));
}

void scales_touch_for_ps4_only() {
    assert(console_touch_x(1234, true) == 1234 && console_touch_y(1079, true) == 1079);
    assert(console_touch_x(0, false) == 0 && console_touch_y(0, false) == 0);
    assert(console_touch_x(1919, false) == 1920 && console_touch_y(1079, false) == 942);
    assert(console_touch_y(540, false) == 471);
    assert(console_touch_y(65535, false) == 942);  // never outside the DualShock 4 pad
}

} // namespace

int main() {
    maps_system_versions();
    picks_targets_for_discovered_consoles();
    tries_both_types_for_a_typed_address();
    only_retries_before_a_pin_was_sent();
    scales_touch_for_ps4_only();
    return 0;
}
