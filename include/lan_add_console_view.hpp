// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#if CLOUDPLAY_PS5

#include "lan_add_console.hpp"
#include "lan_ui_pages.hpp"

namespace lanplay {

// The "Add a console" sheet over the Consoles page.
void draw_add_console(const PaperFrame &frame, const AddConsoleView &view);

} // namespace lanplay

#endif
