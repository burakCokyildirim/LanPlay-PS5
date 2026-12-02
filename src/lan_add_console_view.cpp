// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_add_console_view.hpp"

#if CLOUDPLAY_PS5

#include "ui/glyphs.hpp"

#include <array>
#include <cstddef>
#include <string>

namespace lanplay {
namespace {

using hui::gfx::Align;
using hui::gfx::DrawList;
using hui::gfx::Rect;

constexpr float kSheetW = 960.0f;
constexpr float kSheetH = 780.0f;
constexpr float kPad = 56.0f;
constexpr float kRowH = 84.0f;
constexpr float kRowGap = 12.0f;
constexpr float kValueX = 256.0f;

void draw_row(const PaperFrame &frame, const AddConsoleRow &row, const Rect &line, bool button) {
    const PaperPalette &palette = frame.palette;
    DrawList &overlay = frame.overlay;
    const float border = row.focused ? 4.0f : 1.5f;
    const hui::gfx::Color edge = row.focused ? palette.gold : palette.ink.with_alpha(0.12f);
    overlay.bordered_rect(line, 16, button ? palette.accent.with_alpha(0.9f)
                                           : palette.print.with_alpha(0.6f),
                          border, edge);
    if (button) {
        hui::ui::text(overlay, frame.fonts.semibold, row.label, line.cx(), line.cy() + 9, 26,
                      palette.on_dark, Align::center);
        return;
    }
    hui::ui::text(overlay, frame.fonts.regular, row.label, line.x + 24, line.cy() + 8, 21,
                  palette.ink_muted);
    const bool arrows = row.cycles && row.focused;
    const float inset = arrows ? 44.0f : 0.0f;
    const float value_w = line.w - kValueX - 24 - 2 * inset;
    hui::ui::text(overlay, frame.fonts.semibold,
                  frame.fonts.semibold.font->fit(row.value, 26, value_w),
                  line.x + kValueX + inset, line.cy() + 9, 26, palette.ink);
    if (!arrows) return;
    hui::ui::text(overlay, frame.fonts.semibold, "<", line.x + kValueX, line.cy() + 9, 26,
                  palette.ink_muted);
    hui::ui::text(overlay, frame.fonts.semibold, ">", line.x + line.w - 24, line.cy() + 9, 26,
                  palette.ink_muted, Align::right);
}

void draw_sheet_hints(const PaperFrame &frame, const AddConsoleView &view, const Rect &sheet) {
    std::array<hui::ui::Hint, 3> hints{};
    int count = 0;
    if (!view.cross_hint.empty())
        hints[static_cast<std::size_t>(count++)] = {hui::ui::Button::cross, view.cross_hint.c_str()};
    if (!view.square_hint.empty())
        hints[static_cast<std::size_t>(count++)] = {hui::ui::Button::square,
                                                    view.square_hint.c_str()};
    hints[static_cast<std::size_t>(count++)] = {hui::ui::Button::circle, view.circle_hint.c_str()};
    hui::ui::HintLayout layout;
    layout.size = 34;
    layout.text_size = 22;
    layout.cy = sheet.y + sheet.h - 50;
    layout.item_gap = 42;
    hui::ui::draw_hints(frame.overlay, frame.fonts, hui::ui::GlyphStyle::light(), hints.data(),
                        count, sheet.x + kPad, false, layout);
}

} // namespace

void draw_add_console(const PaperFrame &frame, const AddConsoleView &view) {
    const PaperPalette &palette = frame.palette;
    DrawList &overlay = frame.overlay;
    overlay.rounded_rect({0, 0, hui::gfx::kVirtualWidth, hui::gfx::kVirtualHeight}, 0,
                         palette.black.with_alpha(0.58f));
    const Rect sheet{(hui::gfx::kVirtualWidth - kSheetW) * 0.5f, 150, kSheetW, kSheetH};
    overlay.shadow({sheet.x, sheet.y + 15, sheet.w, sheet.h}, 30, 50,
                   palette.black.with_alpha(0.65f));
    overlay.gradient_rect(sheet, 30, palette.paper, palette.paper_shade);
    hui::ui::text(overlay, frame.fonts.semibold, "ADD A CONSOLE", sheet.x + kPad, sheet.y + 70, 15,
                  palette.ink_muted, Align::left, 3.0f);
    hui::ui::text(overlay, frame.fonts.display, "Link with PIN", sheet.x + kPad, sheet.y + 124, 38,
                  palette.ink);
    const float after = hui::ui::paragraph(
        overlay, frame.fonts.regular,
        "On that console open Settings > System > Remote Play > Link Device and keep the screen "
        "open. The account ID belongs to the PSN user signed in there.",
        sheet.x + kPad, sheet.y + 164, 20, sheet.w - 2 * kPad, 28, palette.ink_muted, 2);

    float y = after + 8;
    for (std::size_t index = 0; index < view.rows.size(); ++index) {
        const Rect line{sheet.x + 40, y, sheet.w - 80, kRowH};
        draw_row(frame, view.rows[index], line, index + 1 == view.rows.size());
        y += kRowH + kRowGap;
    }
    if (!view.message.empty()) {
        const bool error = view.kind == AddMessageKind::Error;
        overlay.circle(sheet.x + kPad + 6, y + 16, 6,
                       error ? hui::gfx::Color::rgb(0xc2302a) : palette.accent);
        hui::ui::paragraph(overlay, frame.fonts.regular, view.message, sheet.x + kPad + 26, y + 23,
                           21, sheet.w - 2 * kPad - 26, 29, palette.ink, 3);
    }
    draw_sheet_hints(frame, view, sheet);
}

} // namespace lanplay

#endif
