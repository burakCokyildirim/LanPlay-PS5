// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "lan_psn_connect.hpp"

#include <memory>

namespace lanplay {

// PsnBackend over libchiaki's holepunch API and the app's PSN HTTP client.
std::shared_ptr<PsnBackend> make_chiaki_psn_backend();

} // namespace lanplay
