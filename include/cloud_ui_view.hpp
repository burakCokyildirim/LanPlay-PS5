// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#if CLOUDPLAY_PS5

#include "cloud_cover_image.hpp"
#include "lan_add_console.hpp"
#include "lan_consoles.hpp"

#include <memory>
#include <string>
#include <vector>

namespace cloudplay {

enum class CloudUiScreen { Settings, Tokens, Resolves, Catalog, Consoles, About };

// One page tab in the header; the caller decides which pages exist.
struct CloudUiTab {
    std::string label;
    bool enabled = true;
};

struct CloudUiRow {
    std::string label;
    std::string value;
    std::string default_value;
    bool focused = false;
    int slider_percent = -1;
};

struct CloudUiCard {
    std::string title;
    std::string platform;
    std::string availability;
    std::string cover_source;
    std::shared_ptr<const CloudCoverImage> cover_image;
    bool selected = false;
};

struct CloudUiModel {
    CloudUiScreen screen = CloudUiScreen::Settings;
    std::string app_title;
    std::vector<CloudUiTab> tabs;
    int active_tab = -1;
    // Bottom line shown while there is no status message.
    std::string footer;
    // Row screens: override the built-in sheet header when set.
    std::string sheet_eyebrow;
    std::string sheet_title;
    std::string sheet_subtitle;
    std::vector<CloudUiRow> rows;
    std::vector<CloudUiCard> cards;
    std::vector<std::string> filters;
    std::vector<std::string> variants;
    std::string count;
    std::string status;
    std::string controls;
    std::string selected_game;
    std::string purchase_game;
    std::string purchase_url;
    int focused_filter = -1;
    int selected_variant = -1;
    bool choosing_variant = false;
    bool showing_purchase = false;
    bool catalog_loading = false;
    bool catalog_controls_enabled = false;
    std::string catalog_empty_message;
    // LanPlay Consoles page (see lan_consoles.hpp).
    std::vector<lanplay::ConsoleCard> consoles;
    std::string consoles_count;
    std::string consoles_empty_message;
    bool showing_console_details = false;
    std::string details_title;
    std::vector<lanplay::ConsoleDetail> details;
    // Cross label for the focused console ("Stream", "Wake and play").
    std::string console_stream_hint;
    bool console_can_wake = false;    // Triangle wakes the focused console
    bool console_is_add_tile = false; // the focused tile is "Add a console"
    lanplay::AddConsoleView add_console;
    bool console_can_remove = false;  // details: Options removes it
    // Confirm dialog over the details sheet ("Remove PS5-123?").
    bool showing_confirm = false;
    std::string confirm_title;
    std::string confirm_message;
    // Message dialog over the Consoles page: stream error screens and the
    // controls help. Cross or Circle closes it.
    bool showing_dialog = false;
    std::string dialog_eyebrow;
    std::string dialog_title;
    std::vector<std::string> dialog_lines;
    // Text shown as a QR code beside the lines (the phone page's address).
    std::string dialog_qr;
    // Short notice above the status line ("Console added: PS5-123").
    std::string toast;
};

class CloudUiView {
public:
    CloudUiView();
    ~CloudUiView();
    CloudUiView(const CloudUiView &) = delete;
    CloudUiView &operator=(const CloudUiView &) = delete;

    bool initialize();
    void shutdown();
    bool ready() const;
    void present(const CloudUiModel &model);

private:
    struct Impl;
    Impl *impl_ = nullptr;
};

} // namespace cloudplay

#endif
