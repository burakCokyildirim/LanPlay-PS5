// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <string>

namespace lanplay {

// IPv4 address of this PS5 on the LAN ("192.168.1.215"), or empty while the
// network is down. Picks the interface of the default route with a UDP
// connect, which sends no packet and does not block.
std::string local_ipv4_address();

} // namespace lanplay
