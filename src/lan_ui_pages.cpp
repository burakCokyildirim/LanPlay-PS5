// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_ui_pages.hpp"

#if CLOUDPLAY_PS5

#include "core/tween.hpp"
#include "lan_add_console_view.hpp"
#include "lan_branding.hpp"
#include "ui/glyphs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>

namespace lanplay {
namespace {

using hui::gfx::Align;
using hui::gfx::DrawList;
using hui::gfx::Rect;

constexpr float kMargin = 96.0f;
constexpr float kRight = hui::gfx::kVirtualWidth - kMargin;
constexpr float kCardW = 408.0f;
constexpr float kCardH = 300.0f;
constexpr float kCardGap = 32.0f;
constexpr float kGridTop = 262.0f;
constexpr float kCardRadius = 18.0f;
constexpr float kLift = 1.045f;

Rect card_rect(int slot) {
    return {kMargin + static_cast<float>(slot % kConsoleColumns) * (kCardW + kCardGap),
            kGridTop + static_cast<float>(slot / kConsoleColumns) * (kCardH + kCardGap), kCardW,
            kCardH};
}

Rect scaled(const Rect &rect, float scale) {
    return {rect.cx() - rect.w * scale * 0.5f, rect.cy() - rect.h * scale * 0.5f,
            rect.w * scale, rect.h * scale};
}

// An abstract console, not a product image: an upright tower for PS5, a flat
// slab for PS4. s scales it with the card.
void draw_console_glyph(DrawList &scene, const PaperPalette &palette, float cx, float cy, float s,
                        bool ps5) {
    if (ps5) {
        const hui::gfx::Color panel = palette.on_dark.with_alpha(0.92f);
        scene.rounded_rect({cx - 31 * s, cy - 50 * s, 24 * s, 100 * s}, 12 * s, panel);
        scene.rounded_rect({cx - 8 * s, cy - 46 * s, 16 * s, 92 * s}, 5 * s,
                           palette.black.with_alpha(0.85f));
        scene.rounded_rect({cx + 7 * s, cy - 50 * s, 24 * s, 100 * s}, 12 * s, panel);
        scene.rounded_rect({cx - 22 * s, cy + 53 * s, 44 * s, 5 * s}, 2.5f * s,
                           palette.on_dark.with_alpha(0.22f));
        return;
    }
    scene.rounded_rect({cx - 76 * s, cy - 18 * s, 152 * s, 36 * s}, 7 * s,
                       palette.black.with_alpha(0.85f));
    scene.rounded_rect({cx - 76 * s, cy - 18 * s, 152 * s, 10 * s}, 5 * s,
                       palette.on_dark.with_alpha(0.16f));
    scene.rounded_rect({cx - 60 * s, cy + 2 * s, 120 * s, 3 * s}, 1.5f * s,
                       palette.accent.with_alpha(0.9f));
}

// Dot colour of the discovery badge on a card.
hui::gfx::Color presence_color(const PaperPalette &palette, HostPresence presence) {
    switch (presence) {
    case HostPresence::Ready: return hui::gfx::Color::rgb(0x62d69d);
    case HostPresence::Standby: return palette.gold;
    case HostPresence::Waking: return palette.accent;
    case HostPresence::Offline: return palette.ink_muted;
    case HostPresence::Unknown: break;
    }
    return palette.on_dark.with_alpha(0.5f);
}

void label_text(DrawList &list, const PaperFrame &frame, const char *text, float x, float baseline,
                hui::gfx::Color color) {
    hui::ui::text(list, frame.fonts.semibold, text, x, baseline, 15, color, Align::left, 3.0f);
}

// The "Add a console" tile: an empty slot with a plus, not a paper card.
void draw_add_tile(const PaperFrame &frame, const ConsoleCard &card, const Rect &slot, float s) {
    const PaperPalette &palette = frame.palette;
    DrawList &scene = frame.scene;
    scene.bordered_rect(slot, kCardRadius, palette.on_dark.with_alpha(0.06f), 2,
                        palette.on_dark.with_alpha(0.22f));
    const float cy = slot.cy() - 24 * s;
    scene.rounded_rect({slot.cx() - 30 * s, cy - 4 * s, 60 * s, 8 * s}, 4 * s, palette.gold);
    scene.rounded_rect({slot.cx() - 4 * s, cy - 30 * s, 8 * s, 60 * s}, 4 * s, palette.gold);
    hui::ui::text(scene, frame.fonts.semibold, card.title, slot.cx(), slot.cy() + 68 * s, 26 * s,
                  palette.on_dark, Align::center);
}

} // namespace

void LanUiPages::screen_changed() {
    focus_ring_ready_ = false;
    cards_age_ = 0.0f;
}

void LanUiPages::draw_card(const PaperFrame &frame, const ConsoleCard &card, int slot,
                           bool focused, float appear) {
    const PaperPalette &palette = frame.palette;
    DrawList &scene = frame.scene;
    Rect rect = card_rect(slot);
    rect.y += 24.0f * (1.0f - appear);
    const Rect paper = focused ? scaled(rect, kLift) : rect;
    const float s = paper.w / kCardW;
    scene.push_opacity(appear);
    if (card.add) {
        draw_add_tile(frame, card, paper, s);
        scene.pop_opacity();
        return;
    }
    scene.shadow({paper.x, paper.y + (focused ? 18.0f : 8.0f), paper.w, paper.h}, kCardRadius,
                 focused ? 36.0f : 18.0f, palette.black.with_alpha(focused ? 0.6f : 0.4f));
    scene.gradient_rect(paper, kCardRadius, palette.paper, palette.paper_shade);

    const Rect screen{paper.x + 14 * s, paper.y + 14 * s, paper.w - 28 * s, 152 * s};
    scene.gradient_rect(screen, 10 * s, palette.night_top, palette.night_bottom);
    scene.glow({screen.cx() - 44 * s, screen.cy() - 44 * s, 88 * s, 88 * s}, 44 * s, 30 * s,
               palette.gold.with_alpha(focused ? 0.2f + 0.08f * hui::ui::breathe(frame.clock)
                                               : 0.1f));
    draw_console_glyph(scene, palette, screen.cx(), screen.cy() + 2 * s, s, card.badge == "PS5");
    const Rect pill{screen.x + 14 * s, screen.y + 14 * s, 62 * s, 30 * s};
    scene.rounded_rect(pill, 15 * s, palette.on_dark.with_alpha(0.14f));
    hui::ui::text(scene, frame.fonts.semibold, card.badge, pill.cx(), pill.y + 21 * s, 17 * s,
                  palette.on_dark, Align::center);
    if (!card.presence_label.empty()) {
        const float label_w =
            frame.fonts.semibold.font->measure(card.presence_label, 17 * s) + 48 * s;
        const Rect state{screen.x + screen.w - 14 * s - label_w, screen.y + 14 * s, label_w,
                         30 * s};
        scene.rounded_rect(state, 15 * s, palette.black.with_alpha(0.42f));
        const float pulse = card.presence == HostPresence::Waking
                                ? 0.55f + 0.45f * hui::ui::breathe(frame.clock * 2.0f)
                                : 1.0f;
        scene.circle(state.x + 18 * s, state.cy(), 6 * s,
                     presence_color(palette, card.presence).with_alpha(pulse));
        hui::ui::text(scene, frame.fonts.semibold, card.presence_label, state.x + 32 * s,
                      state.y + 21 * s, 17 * s, palette.on_dark);
    }

    const float text_x = paper.x + 22 * s;
    const float text_w = paper.w - 44 * s;
    const float below = screen.y + screen.h;
    hui::ui::text(scene, frame.fonts.semibold,
                  frame.fonts.semibold.font->fit(card.title, 30 * s, text_w), text_x,
                  below + 46 * s, 30 * s, palette.ink);
    hui::ui::text(scene, frame.fonts.regular,
                  frame.fonts.regular.font->fit(card.address, 21 * s, text_w), text_x,
                  below + 76 * s, 21 * s, palette.ink_muted);
    hui::ui::text(scene, frame.fonts.regular,
                  frame.fonts.regular.font->fit(card.last_used, 19 * s, text_w), text_x,
                  paper.y + paper.h - 20 * s, 19 * s, palette.ink_muted);
    scene.pop_opacity();
}

void LanUiPages::draw_empty(const PaperFrame &frame, const cloudplay::CloudUiModel &model) {
    const PaperPalette &palette = frame.palette;
    DrawList &scene = frame.scene;
    const Rect note{560, 372, 800, 300};
    scene.shadow({note.x, note.y + 12, note.w, note.h}, 28, 36, palette.black.with_alpha(0.5f));
    scene.rotated_rect(note, 28, 0.012f, palette.paper_shade);
    scene.gradient_rect(note, 28, palette.paper, palette.paper_shade);
    hui::ui::text(scene, frame.fonts.display, "Add a console", note.cx(), note.y + 98, 38,
                  palette.ink, Align::center);
    hui::ui::paragraph(scene, frame.fonts.regular, model.consoles_empty_message, note.cx(),
                       note.y + 154, 23, note.w - 140, 33, palette.ink_muted, 3, Align::center);
}

void LanUiPages::draw_details(const PaperFrame &frame, const cloudplay::CloudUiModel &model) {
    const PaperPalette &palette = frame.palette;
    DrawList &overlay = frame.overlay;
    overlay.rounded_rect({0, 0, hui::gfx::kVirtualWidth, hui::gfx::kVirtualHeight}, 0,
                         palette.black.with_alpha(0.58f));
    const Rect sheet{460, 150, 1000, 780};
    overlay.shadow({sheet.x, sheet.y + 15, sheet.w, sheet.h}, 30, 50,
                   palette.black.with_alpha(0.65f));
    overlay.gradient_rect(sheet, 30, palette.paper, palette.paper_shade);
    label_text(overlay, frame, "CONSOLE DETAILS", sheet.x + 56, sheet.y + 70, palette.ink_muted);
    hui::ui::text(overlay, frame.fonts.display,
                  frame.fonts.display.font->fit(model.details_title, 38, sheet.w - 112),
                  sheet.x + 56, sheet.y + 124, 38, palette.ink);

    // The rows share the height five rows had, so the remote address fits too.
    constexpr float kRowArea = 480.0f;
    constexpr float kRowPitchMax = 96.0f;
    constexpr float kRowGap = 10.0f;
    constexpr float kValueX = 236.0f;
    const float pitch = std::min(
        kRowPitchMax, kRowArea / static_cast<float>(std::max<std::size_t>(1, model.details.size())));
    float y = sheet.y + 168;
    for (const ConsoleDetail &row : model.details) {
        const Rect line{sheet.x + 40, y, sheet.w - 80, pitch - kRowGap};
        overlay.bordered_rect(line, 16, palette.print.with_alpha(0.6f), 1.5f,
                              palette.ink.with_alpha(0.12f));
        hui::ui::text(overlay, frame.fonts.regular, row.label, line.x + 24, line.cy() + 8, 21,
                      palette.ink_muted);
        hui::ui::text(overlay, frame.fonts.semibold,
                      frame.fonts.semibold.font->fit(row.value, 26, line.w - kValueX - 24),
                      line.x + kValueX, line.cy() + 9, 26, palette.ink);
        y += pitch;
    }
    hui::ui::paragraph(overlay, frame.fonts.regular,
                       "Registration keys stay on this PS5 and are never shown.", sheet.x + 56,
                       y + 22, 20, sheet.w - 112, 28, palette.ink_muted, 2);

    std::array<hui::ui::Hint, 5> hints{};
    int hint_count = 0;
    hints[hint_count++] = {hui::ui::Button::cross, model.console_stream_hint.empty()
                                                       ? "Stream"
                                                       : model.console_stream_hint.c_str()};
    hints[hint_count++] = {hui::ui::Button::triangle, "Edit IP"};
    hints[hint_count++] = {hui::ui::Button::square, "Remote address"};
    if (model.console_can_remove) hints[hint_count++] = {hui::ui::Button::options, "Remove"};
    hints[hint_count++] = {hui::ui::Button::circle, "Close"};
    hui::ui::HintLayout layout;
    layout.size = 34;
    layout.text_size = 22;
    layout.cy = sheet.y + sheet.h - 56;
    layout.item_gap = 42;
    // Five hints: close the gaps rather than run past the sheet.
    while (layout.item_gap > 18.0f &&
           hui::ui::measure_hints(frame.fonts, hints.data(), hint_count, layout) > sheet.w - 112)
        layout.item_gap -= 4.0f;
    if (model.showing_confirm) {
        draw_confirm(frame, model);
        return;
    }
    hui::ui::draw_hints(overlay, frame.fonts, hui::ui::GlyphStyle::light(), hints.data(),
                        hint_count, sheet.x + 56, false, layout);
}

void LanUiPages::draw_confirm(const PaperFrame &frame, const cloudplay::CloudUiModel &model) {
    const PaperPalette &palette = frame.palette;
    DrawList &overlay = frame.overlay;
    overlay.rounded_rect({0, 0, hui::gfx::kVirtualWidth, hui::gfx::kVirtualHeight}, 0,
                         palette.black.with_alpha(0.5f));
    const Rect dialog{610, 370, 700, 340};
    overlay.shadow({dialog.x, dialog.y + 14, dialog.w, dialog.h}, 28, 46,
                   palette.black.with_alpha(0.7f));
    overlay.gradient_rect(dialog, 28, palette.paper, palette.paper_shade);
    label_text(overlay, frame, "CONFIRM", dialog.x + 52, dialog.y + 64, palette.ink_muted);
    hui::ui::text(overlay, frame.fonts.display,
                  frame.fonts.display.font->fit(model.confirm_title, 34, dialog.w - 104),
                  dialog.x + 52, dialog.y + 116, 34, palette.ink);
    hui::ui::paragraph(overlay, frame.fonts.regular, model.confirm_message, dialog.x + 52,
                       dialog.y + 164, 21, dialog.w - 104, 30, palette.ink_muted, 3);
    const std::array<hui::ui::Hint, 2> hints{{{hui::ui::Button::cross, "Remove"},
                                              {hui::ui::Button::circle, "Cancel"}}};
    hui::ui::HintLayout layout;
    layout.size = 34;
    layout.text_size = 22;
    layout.cy = dialog.y + dialog.h - 50;
    layout.item_gap = 42;
    hui::ui::draw_hints(overlay, frame.fonts, hui::ui::GlyphStyle::light(), hints.data(),
                        static_cast<int>(hints.size()), dialog.x + 52, false, layout);
}

bool LanUiPages::prepare_qr(const std::string &text) {
    if (text == qr_text_) return qr_size_ > 0;
    qr_text_ = text;
    qr_size_ = 0;
    if (text.empty()) return false;
    std::array<std::uint8_t, qrcodegen_BUFFER_LEN_MAX> temp{};
    if (!qrcodegen_encodeText(text.c_str(), temp.data(), qr_.data(), qrcodegen_Ecc_MEDIUM,
                              qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO,
                              true))
        return false;
    qr_size_ = qrcodegen_getSize(qr_.data());
    return qr_size_ > 0;
}

// Dark modules on white with a four-module quiet zone, as phones expect.
void LanUiPages::draw_qr(const PaperFrame &frame, const Rect &box) const {
    constexpr int kQuiet = 4;
    const int total = qr_size_ + kQuiet * 2;
    const float module = std::floor(box.w / static_cast<float>(total));
    const float side = module * static_cast<float>(total);
    const Rect qr{box.x + (box.w - side) * 0.5f, box.y, side, side};
    DrawList &overlay = frame.overlay;
    overlay.rounded_rect(qr, 12, hui::gfx::Color::rgb(0xffffff));
    const float origin_x = qr.x + module * kQuiet;
    const float origin_y = qr.y + module * kQuiet;
    for (int y = 0; y < qr_size_; ++y) {
        int x = 0;
        while (x < qr_size_) {
            while (x < qr_size_ && !qrcodegen_getModule(qr_.data(), x, y)) ++x;
            const int first = x;
            while (x < qr_size_ && qrcodegen_getModule(qr_.data(), x, y)) ++x;
            if (first < x)
                overlay.rounded_rect({origin_x + module * static_cast<float>(first),
                                      origin_y + module * static_cast<float>(y),
                                      module * static_cast<float>(x - first), module},
                                     0, frame.palette.black);
        }
    }
}

void LanUiPages::draw_dialog(const PaperFrame &frame, const cloudplay::CloudUiModel &model) {
    const PaperPalette &palette = frame.palette;
    DrawList &overlay = frame.overlay;
    overlay.rounded_rect({0, 0, hui::gfx::kVirtualWidth, hui::gfx::kVirtualHeight}, 0,
                         palette.black.with_alpha(0.55f));
    constexpr float kQrSide = 300.0f;
    const bool qr = prepare_qr(model.dialog_qr);
    const float width = qr ? 1240.0f : 1000.0f;
    const float lines_height = (qr ? 105.0f : 74.0f) * static_cast<float>(model.dialog_lines.size());
    const float height = std::max(250.0f + lines_height, qr ? 64.0f + kQrSide + 110.0f : 0.0f);
    const Rect dialog{(hui::gfx::kVirtualWidth - width) * 0.5f,
                      (hui::gfx::kVirtualHeight - height) * 0.5f, width, height};
    overlay.shadow({dialog.x, dialog.y + 14, dialog.w, dialog.h}, 30, 48,
                   palette.black.with_alpha(0.7f));
    overlay.gradient_rect(dialog, 30, palette.paper, palette.paper_shade);
    const float text_width = dialog.w - 112 - (qr ? kQrSide + 48 : 0.0f);
    label_text(overlay, frame, model.dialog_eyebrow.c_str(), dialog.x + 56, dialog.y + 66,
               palette.ink_muted);
    hui::ui::text(overlay, frame.fonts.display,
                  frame.fonts.display.font->fit(model.dialog_title, 36, text_width),
                  dialog.x + 56, dialog.y + 120, 36, palette.ink);
    float y = dialog.y + 170;
    for (const std::string &line : model.dialog_lines) {
        hui::ui::paragraph(overlay, frame.fonts.regular, line, dialog.x + 56, y, 22, text_width, 31,
                           palette.ink, qr ? 3 : 2);
        y += qr ? 105 : 74;
    }
    if (qr) draw_qr(frame, {dialog.x + dialog.w - 56 - kQrSide, dialog.y + 64, kQrSide, kQrSide});
    const std::array<hui::ui::Hint, 1> hints{{{hui::ui::Button::cross, "OK"}}};
    hui::ui::HintLayout layout;
    layout.size = 34;
    layout.text_size = 22;
    layout.cy = dialog.y + dialog.h - 48;
    hui::ui::draw_hints(overlay, frame.fonts, hui::ui::GlyphStyle::light(), hints.data(),
                        static_cast<int>(hints.size()), dialog.x + 56, false, layout);
}

void LanUiPages::draw_consoles(const PaperFrame &frame, const cloudplay::CloudUiModel &model) {
    const PaperPalette &palette = frame.palette;
    DrawList &scene = frame.scene;
    cards_age_ += frame.dt;
    hui::ui::text(scene, frame.fonts.display, "Consoles", kMargin, 148, 52, palette.on_dark);
    hui::ui::text(scene, frame.fonts.regular, model.consoles_count, kRight, 143, 23,
                  palette.on_dark.with_alpha(0.58f), Align::right);
    hui::ui::text(scene, frame.fonts.regular,
                  "Stream a console from your home network. Options + Circle ends a stream.",
                  kMargin, 202, 22, palette.on_dark.with_alpha(0.58f));

    if (model.consoles.empty()) {
        focus_ring_ready_ = false;
        draw_empty(frame, model);
        if (model.add_console.open) draw_add_console(frame, model.add_console);
        if (model.showing_dialog) draw_dialog(frame, model);
        return;
    }

    std::string signature = model.consoles_count;
    for (const ConsoleCard &card : model.consoles) signature += "\n" + card.title;
    if (signature != cards_signature_) {
        cards_signature_ = std::move(signature);
        cards_age_ = 0.0f;
    }

    const int shown = static_cast<int>(std::min(model.consoles.size(), kConsoleVisibleCards));
    int focused_slot = -1;
    for (int slot = 0; slot < shown; ++slot)
        if (model.consoles[static_cast<std::size_t>(slot)].selected) focused_slot = slot;
    if (focused_slot >= 0) {
        const Rect target = scaled(card_rect(focused_slot), kLift).inset(-10);
        if (!focus_ring_ready_) {
            focus_ring_.snap(target);
            focus_ring_ready_ = true;
        } else {
            focus_ring_.target(target);
            focus_ring_.update(frame.dt, 20.0f);
        }
    } else {
        focus_ring_ready_ = false;
    }

    for (int slot = 0; slot < shown; ++slot) {
        if (slot == focused_slot) continue;
        draw_card(frame, model.consoles[static_cast<std::size_t>(slot)], slot, false,
                  hui::tween::stagger(cards_age_, slot, 0.04f, 0.34f));
    }
    if (focus_ring_ready_)
        scene.glow(focus_ring_.value(), 24, 28,
                   palette.gold.with_alpha(0.28f + 0.16f * hui::ui::breathe(frame.clock)));
    if (focused_slot >= 0)
        draw_card(frame, model.consoles[static_cast<std::size_t>(focused_slot)], focused_slot, true,
                  hui::tween::stagger(cards_age_, focused_slot, 0.04f, 0.34f));
    if (focus_ring_ready_)
        scene.bordered_rect(focus_ring_.value(), 24, palette.clear, 4, palette.gold);

    if (model.showing_console_details) draw_details(frame, model);
    if (model.add_console.open) draw_add_console(frame, model.add_console);
    if (model.showing_dialog) draw_dialog(frame, model);
}

void LanUiPages::draw_about(const PaperFrame &frame) {
    const PaperPalette &palette = frame.palette;
    DrawList &scene = frame.scene;
    label_text(scene, frame, "ABOUT", kMargin, 150, palette.gold);
    hui::ui::text(scene, frame.fonts.display, kAppName, kMargin, 204, 48, palette.on_dark);
    hui::ui::text(scene, frame.fonts.regular,
                  std::string("Version ") + kAppVersion + " \xC2\xB7 " + kAppTagline, kMargin,
                  240, 22, palette.on_dark.with_alpha(0.58f));

    const Rect sheet{150, 276, 1620, 664};
    scene.shadow({sheet.x, sheet.y + 10, sheet.w, sheet.h}, 28, 34,
                 palette.black.with_alpha(0.42f));
    scene.gradient_rect(sheet, 28, palette.paper, palette.paper_shade);

    const float left = sheet.x + 56;
    const float divider = sheet.x + 960;
    label_text(scene, frame, "BUILT ON", left, sheet.y + 64, palette.ink_muted);
    float y = sheet.y + 112;
    for (const Credit &credit : kCredits) {
        hui::ui::text(scene, frame.fonts.semibold, credit.name, left, y, 26, palette.ink);
        hui::ui::text(scene, frame.fonts.regular,
                      frame.fonts.regular.font->fit(credit.role, 20, divider - left - 56), left,
                      y + 30, 20, palette.ink_muted);
        y += 84;
    }

    scene.line(divider, sheet.y + 48, divider, sheet.y + sheet.h - 48, 1.5f,
               palette.ink.with_alpha(0.12f));
    const float right = divider + 56;
    const float width = sheet.x + sheet.w - 56 - right;
    label_text(scene, frame, "DISCLAIMER", right, sheet.y + 64, palette.ink_muted);
    const float after = hui::ui::paragraph(scene, frame.fonts.regular, kDisclaimer, right,
                                           sheet.y + 112, 22, width, 32, palette.ink, 8);
    label_text(scene, frame, "LICENSE", right, after + 24, palette.ink_muted);
    hui::ui::paragraph(scene, frame.fonts.regular, kLicenseNote, right, after + 72, 22, width, 32,
                       palette.ink, 6);
}

} // namespace lanplay

#endif
