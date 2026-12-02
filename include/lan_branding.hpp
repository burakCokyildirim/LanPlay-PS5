// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// In-app identity and attribution. The PS5 home screen title comes from
// sce_sys/param.json ("LanPlay" until D-005 picks the public name).

namespace lanplay {

inline constexpr const char *kAppName = "LanPlay";
inline constexpr const char *kAppVersion = "0.2.0-beta.1";
inline constexpr const char *kAppTagline = "Remote Play for the consoles on your home network.";
inline constexpr const char *kFooter =
    "LanPlay 0.2.0-beta.1 \xC2\xB7 unofficial homebrew, not affiliated with Sony";

struct Credit {
    const char *name;
    const char *role;
};

inline constexpr Credit kCredits[] = {
    {"Cloud Play", "Base app: PS5 build, video decode and presentation, input, UI shell"},
    {"chiaki-ngc", "Bundled chiaki library used by Cloud Play (AGPL-3.0)"},
    {"chiaki-ng", "Remote Play protocol and registration reference (AGPL-3.0)"},
    {"ps5-homebrew-ui", "Paper interface design, drawing code, glyphs and EGL platform code"},
    {"ProsperoLight", "PS5 runtime shim, sockets, controller and keyboard code"},
    {"ps5-opengl", "OpenGL 4.6 stack for PS5 homebrew"},
};

inline constexpr const char *kDisclaimer =
    "LanPlay is an independent, unofficial homebrew project. It is not affiliated with, "
    "endorsed by, certified by, or sponsored by Sony Interactive Entertainment. PlayStation, "
    "PS5, PS4 and DualSense are trademarks of their respective owners.";

inline constexpr const char *kLicenseNote =
    "Free software under GPL-3.0-or-later. The bundled chiaki library is AGPL-3.0-only, so every "
    "release links its exact source code.";

} // namespace lanplay
