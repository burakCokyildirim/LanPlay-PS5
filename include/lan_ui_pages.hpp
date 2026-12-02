// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#if CLOUDPLAY_PS5

#include "cloud_ui_view.hpp"
#include "gfx/draw_list.hpp"
#include "qr/qrcodegen.h"
#include "ui/fonts.hpp"
#include "ui/motion.hpp"

#include <array>
#include <cstdint>
#include <string>

namespace lanplay {

// The Paper colours, handed over by CloudUiView so all pages share one palette.
struct PaperPalette {
    hui::gfx::Color night_top;
    hui::gfx::Color night_bottom;
    hui::gfx::Color paper;
    hui::gfx::Color paper_shade;
    hui::gfx::Color print;
    hui::gfx::Color ink;
    hui::gfx::Color ink_muted;
    hui::gfx::Color on_dark;
    hui::gfx::Color gold;
    hui::gfx::Color black;
    hui::gfx::Color clear;
    hui::gfx::Color accent;
};

// What one frame draws into. scene is the page, overlay sits above a blurred
// copy of it (dialogs).
struct PaperFrame {
    hui::gfx::DrawList &scene;
    hui::gfx::DrawList &overlay;
    const hui::ui::Fonts &fonts;
    const PaperPalette &palette;
    float clock;
    float dt;
};

// Draws the LanPlay pages (Consoles, About). The header, tabs, status line and
// hint row stay with CloudUiView, so every page keeps the same chrome.
class LanUiPages {
public:
    void screen_changed();
    void draw_consoles(const PaperFrame &frame, const cloudplay::CloudUiModel &model);
    void draw_about(const PaperFrame &frame);
    // The message dialog (showing_dialog), with a QR code of dialog_qr beside
    // its lines when that is set. Also drawn over the Settings rows.
    void draw_dialog(const PaperFrame &frame, const cloudplay::CloudUiModel &model);

private:
    void draw_card(const PaperFrame &frame, const ConsoleCard &card, int slot, bool focused,
                   float appear);
    void draw_empty(const PaperFrame &frame, const cloudplay::CloudUiModel &model);
    void draw_details(const PaperFrame &frame, const cloudplay::CloudUiModel &model);
    void draw_confirm(const PaperFrame &frame, const cloudplay::CloudUiModel &model);
    bool prepare_qr(const std::string &text);
    void draw_qr(const PaperFrame &frame, const hui::gfx::Rect &box) const;

    hui::ui::SpringRect focus_ring_;
    bool focus_ring_ready_ = false;
    std::string cards_signature_;
    float cards_age_ = 0.0f;
    std::string qr_text_;
    std::array<std::uint8_t, qrcodegen_BUFFER_LEN_MAX> qr_{};
    int qr_size_ = 0;
};

} // namespace lanplay

#endif
