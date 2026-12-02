// SPDX-License-Identifier: GPL-3.0-or-later
// LANPLAY_ENABLE_CLOUD=1 (Makefile) adds the Cloud Play catalog, PSN setup and
// cloud streaming back; the default LAN build compiles them out (D-007).
#ifndef LANPLAY_ENABLE_CLOUD
#define LANPLAY_ENABLE_CLOUD 0
#endif

#include "cloud_settings.hpp"
#include "radio_input.hpp"
#include "radio_ime.hpp"
#include "app_log.hpp"
#include "lan_consoles.hpp"
#include "credential_http.hpp"
#if LANPLAY_ENABLE_CLOUD
#include "recent_launches.hpp"
#endif
#if CLOUDPLAY_PS5
#if LANPLAY_ENABLE_CLOUD
#include "cloud_catalog_client.hpp"
#include "cloud_cover_downloader.hpp"
#include "cloud_stream_client.hpp"
#include "psn_resolve.h"
#endif
#include "cloud_ui_view.hpp"
#include "lan_account.hpp"
#include "lan_add_console.hpp"
#include "lan_branding.hpp"
#include "lan_discovery.hpp"
#include "lan_host_import.hpp"
#include "lan_hosts.hpp"
#include "lan_quit_messages.hpp"
#include "lan_regist.hpp"
#include "lan_settings.hpp"
#include "lan_setup_routes.hpp"
#include "lan_local_ip.hpp"
#include "lan_state.hpp"
#include "lan_internet_play.hpp"
#include "lan_psn_chiaki.hpp"
#include "lan_psn_dns.hpp"
#include "lan_stream_client.hpp"
#include <chiaki/common.h>
#endif

#include <SDL2/SDL.h>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

#if LANPLAY_ENABLE_CLOUD
constexpr size_t catalog_columns = 6;
constexpr size_t catalog_rows = 2;
constexpr size_t catalog_slots = catalog_columns * catalog_rows;
#endif
#if CLOUDPLAY_PS5
int trigger_test_mode = 0; // 0 clear, 1 feedback, 2 weapon, 3 vibration
std::string trigger_test_label = "Press X to test";
#endif
#if CLOUDPLAY_PS5 && LANPLAY_ENABLE_CLOUD
constexpr uint64_t catalog_repeat_delay_ms = 320;
constexpr uint64_t catalog_repeat_interval_ms = 90;
#endif
// The setup HTTP server's port (Cloud Play setup now, Add console in phase 04).
constexpr uint16_t setup_http_port = 9055;
#if CLOUDPLAY_PS5
// How often the empty Consoles page retries to learn this PS5's address.
constexpr uint64_t local_ip_retry_ms = 5000;
constexpr uint64_t local_ip_recheck_ms = 30000;
// How long a toast ("Console added: PS5-123") stays on screen.
constexpr uint64_t toast_ms = 4000;
// The Add console page: "/" in the LAN build; the Cloud Play setup keeps "/".
#if LANPLAY_ENABLE_CLOUD
constexpr const char *add_console_path = "/lan";
#else
constexpr const char *add_console_path = "/";
#endif
// Wake and play gives up a little after the discovery engine's own timeout.
constexpr uint64_t wake_play_timeout_ms = lanplay::kWakeTimeoutMs + 1000;

// A wake the user asked for on the Consoles page; `play` streams once Ready.
struct WakeRequest {
    bool active = false;
    bool play = false;
    lanplay::LanMac mac{};
    std::string name;
    uint64_t deadline_ms = 0;
};

// Manual IP or remote address edit: the on-screen keyboard reports back
// through this.
struct IpEdit {
    bool open = false;      // keyboard requested, no answer yet
    bool answered = false;  // `text` holds the entered value
    bool remote = false;    // the remote address, not the LAN IP
    lanplay::LanMac mac{};
    std::string text;
};

void ip_entered(const char *value, void *user) {
    auto *edit = static_cast<IpEdit *>(user);
    if (!edit || !value) return;
    edit->text = value;
    edit->answered = true;
}
#endif

// Pages, in L1/R1 order. Stream is not a page: the UI is released while it runs.
enum class View {
    Consoles,
#if LANPLAY_ENABLE_CLOUD
    Catalog,
#endif
    Settings,
#if LANPLAY_ENABLE_CLOUD
    Tokens,
    Resolves,
#endif
    About,
    Stream
};

constexpr View pages[] = {
    View::Consoles,
#if LANPLAY_ENABLE_CLOUD
    View::Catalog,
#endif
    View::Settings,
#if LANPLAY_ENABLE_CLOUD
    View::Tokens,
    View::Resolves,
#endif
    View::About,
};

// Rows of the Settings page. The default build keeps only what LAN streams use.
enum class SettingRow {
#if LANPLAY_ENABLE_CLOUD
    CloudService,
    Resolution,
    GameLanguage,
    Datacenter,
    Bitrate,
    VideoRecovery,
#endif
    // LAN stream settings (lan_settings.json), in kLanSettingFields order.
    LanResolution,
    LanFps,
    LanBitrate,
    LanCodec,
    LanHdr,
    LanStats,
    LanTouch,
    LanOnExit,
    // "Play over PSN (experimental)" and its sign-in (lan_account.hpp).
    PsnPlay,
    PsnSignin,
    TriggerTest
};

constexpr SettingRow setting_rows[] = {
#if LANPLAY_ENABLE_CLOUD
    SettingRow::CloudService, SettingRow::Resolution, SettingRow::GameLanguage,
    SettingRow::Datacenter,   SettingRow::Bitrate,    SettingRow::VideoRecovery,
#endif
    SettingRow::LanResolution, SettingRow::LanFps,   SettingRow::LanBitrate,
    SettingRow::LanCodec,      SettingRow::LanHdr,   SettingRow::LanStats,
    SettingRow::LanTouch,      SettingRow::LanOnExit, SettingRow::PsnPlay,
    SettingRow::PsnSignin,     SettingRow::TriggerTest,
};

// The lan_settings field a Settings row edits, if any.
std::optional<lanplay::LanSettingField> lan_field(SettingRow row) {
    switch (row) {
    case SettingRow::LanResolution: return lanplay::LanSettingField::Resolution;
    case SettingRow::LanFps: return lanplay::LanSettingField::Fps;
    case SettingRow::LanBitrate: return lanplay::LanSettingField::Bitrate;
    case SettingRow::LanCodec: return lanplay::LanSettingField::Codec;
    case SettingRow::LanHdr: return lanplay::LanSettingField::Hdr;
    case SettingRow::LanStats: return lanplay::LanSettingField::StatsOverlay;
    case SettingRow::LanTouch: return lanplay::LanSettingField::TouchpadTouch;
    case SettingRow::LanOnExit: return lanplay::LanSettingField::OnExit;
    default: return std::nullopt;
    }
}
constexpr int settings_row_count = static_cast<int>(std::size(setting_rows));

void debug_event(const char *event, int result = 0) {
    cloudplay::app_log("app", event, result);
}

#if CLOUDPLAY_PS5
void apply_trigger_test(int direction) {
    trigger_test_mode = (trigger_test_mode + direction + 4) % 4;
    const int result = radio_input_run_trigger_test(trigger_test_mode);
    const int privilege = radio_input_last_privilege_result();
    char buf[96];
    std::snprintf(buf, sizeof(buf), "priv=%d effect=0x%08X", privilege,
                  static_cast<unsigned>(result));
    trigger_test_label = buf;
    debug_event("trigger_test", result);
}

const char *page_label(View page) {
    switch (page) {
    case View::Consoles: return "Consoles";
#if LANPLAY_ENABLE_CLOUD
    case View::Catalog: return "Games";
    case View::Tokens: return "PSN Tokens";
    case View::Resolves: return "DNS Resolves";
#endif
    case View::Settings: return "Settings";
    case View::About: return "About";
    case View::Stream: break;
    }
    return "";
}
#endif

#if LANPLAY_ENABLE_CLOUD
std::string resolution_label(int value) { return std::to_string(value) + "p"; }

struct CatalogView {
    std::vector<cloudplay::CloudGame> games;
    cloudplay::CloudCatalogContext context;
    std::vector<size_t> visible;
    std::string search;
    std::string status;
    int category = 1;
    int platform = 0;
    int service = 0;
    int sort = 0;
    int focus = 0; // 0..4 filters, 5 cards
    size_t selected = 0;
    bool choosing_variant = false;
    bool showing_purchase = false;
    std::string purchase_url;
    size_t variant_choice = 0;
    std::vector<cloudplay::RecentLaunch> recent_launches;
#if CLOUDPLAY_PS5
    cloudplay::CloudGame launch_game;
    cloudplay::CloudVariant launch_variant;
#endif
};

std::string lowercase(std::string value) {
    for (char &ch : value)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return value;
}

bool equal_ci(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (size_t i = 0; i < left.size(); ++i)
        if (std::tolower(static_cast<unsigned char>(left[i])) !=
            std::tolower(static_cast<unsigned char>(right[i]))) return false;
    return true;
}

bool contains_lower(std::string_view value, std::string_view lower_needle) {
    if (lower_needle.empty()) return true;
    if (lower_needle.size() > value.size()) return false;
    for (size_t start = 0; start + lower_needle.size() <= value.size(); ++start) {
        size_t i = 0;
        while (i < lower_needle.size() &&
               std::tolower(static_cast<unsigned char>(value[start + i])) ==
                   static_cast<unsigned char>(lower_needle[i])) ++i;
        if (i == lower_needle.size()) return true;
    }
    return false;
}

void replace_all(std::string &value, std::string_view needle, std::string_view replacement) {
    if (needle.empty()) return;
    size_t position = 0;
    while ((position = value.find(needle, position)) != std::string::npos) {
        value.replace(position, needle.size(), replacement);
        position += replacement.size();
    }
}

std::string display_game_name(std::string value) {
    replace_all(value, "\xE2\x80\x98", "'");
    replace_all(value, "\xE2\x80\x99", "'");
    replace_all(value, "\xCA\xBC", "'");
    replace_all(value, "\xC2\xAE", " (R)");
    replace_all(value, "\xE2\x84\xA2", " TM");
    return value;
}

int compare_ci(std::string_view left, std::string_view right) {
    const size_t count = std::min(left.size(), right.size());
    for (size_t i = 0; i < count; ++i) {
        const unsigned char a = static_cast<unsigned char>(
            std::tolower(static_cast<unsigned char>(left[i])));
        const unsigned char b = static_cast<unsigned char>(
            std::tolower(static_cast<unsigned char>(right[i])));
        if (a != b) return a < b ? -1 : 1;
    }
    return left.size() == right.size() ? 0 : left.size() < right.size() ? -1 : 1;
}

void filter_catalog(CatalogView &view) {
    view.choosing_variant = false;
    view.showing_purchase = false;
    view.visible.clear();
    static const char *platforms[] = {"", "ps5", "ps4", "ps3"};
    static const char *services[] = {"", "pscloud", "psnow"};
    const std::string query = lowercase(view.search);
    auto recent_rank = [&](const cloudplay::CloudGame &game) {
        for (size_t rank = 0; rank < view.recent_launches.size(); ++rank)
            if (cloudplay::recent_launch_matches_game(view.recent_launches[rank], game))
                return rank;
        return view.recent_launches.size();
    };
    for (size_t i = 0; i < view.games.size(); ++i) {
        const auto &game = view.games[i];
        if (view.category == 0 && recent_rank(game) == view.recent_launches.size()) continue;
        if (view.category == 2 && !game.is_playable) continue;
        if (view.category == 3 && !equal_ci(game.category, "owned")) continue;
        if (view.category == 4 && !equal_ci(game.category, "streamable")) continue;
        if (view.category == 5 && !equal_ci(game.category, "purchaseable")) continue;
        auto matches_variant = [&](const cloudplay::CloudVariant &variant) {
            return (view.platform == 0 || equal_ci(variant.platform, platforms[view.platform])) &&
                   (view.service == 0 || equal_ci(variant.service_type, services[view.service]));
        };
        bool matching = game.variants.empty() && matches_variant(game);
        for (const auto &variant : game.variants)
            matching = matching || matches_variant(variant);
        if (!matching) continue;
        if (!query.empty() && !contains_lower(game.name, query) &&
            !contains_lower(game.product_id, query)) continue;
        view.visible.push_back(i);
    }
    std::sort(view.visible.begin(), view.visible.end(), [&](size_t a, size_t b) {
        const auto &left = view.games[a];
        const auto &right = view.games[b];
        if (view.category == 0)
            return recent_rank(left) < recent_rank(right);
        if (view.sort == 0) {
            const int left_rank = left.is_playable ? (left.is_owned ? 0 : 1) :
                                  (left.is_owned ? 2 : 3);
            const int right_rank = right.is_playable ? (right.is_owned ? 0 : 1) :
                                   (right.is_owned ? 2 : 3);
            if (left_rank != right_rank) return left_rank < right_rank;
        }
        const int order = compare_ci(left.name, right.name);
        return view.sort == 2 ? order > 0 : order < 0;
    });
    if (view.selected >= view.visible.size()) view.selected = 0;
}

bool has_recent_games(const CatalogView &view) {
    return std::any_of(view.games.begin(), view.games.end(), [&](const auto &game) {
        return std::any_of(view.recent_launches.begin(), view.recent_launches.end(),
                           [&](const auto &launch) {
            return cloudplay::recent_launch_matches_game(launch, game);
        });
    });
}

void reset_focused_catalog_filter(CatalogView &view) {
    if (view.focus == 0)
        view.search.clear();
    else if (view.focus == 1)
        view.category = has_recent_games(view) ? 0 : 1;
    else if (view.focus == 2)
        view.platform = 0;
    else if (view.focus == 3)
        view.service = 0;
    else if (view.focus == 4)
        view.sort = 0;
    else
        return;
    view.selected = 0;
    filter_catalog(view);
}

#if CLOUDPLAY_PS5
void search_result(const char *value, void *user) {
    auto *view = static_cast<CatalogView *>(user);
    if (view && value) {
        view->search = value;
        filter_catalog(*view);
    }
}
#endif

void move_catalog(CatalogView &view, int direction) {
    if (view.showing_purchase) return;
    if (view.choosing_variant && !view.visible.empty()) {
        const auto &game = view.games[view.visible[view.selected]];
        if (!game.variants.empty())
            view.variant_choice = direction > 0 ?
                (view.variant_choice + 1) % game.variants.size() :
                (view.variant_choice + game.variants.size() - 1) % game.variants.size();
        return;
    }
    if (view.focus < 5) {
        if (direction == static_cast<int>(catalog_columns)) view.focus = 5;
        else if (direction == 1 || direction == -1)
            view.focus = (view.focus + direction + 5) % 5;
        return;
    }
    if (direction == -static_cast<int>(catalog_columns) &&
        view.selected < catalog_columns) { view.focus = 0; return; }
    if (view.visible.empty()) return;
    const int next = static_cast<int>(view.selected) + direction;
    if (next >= 0 && next < static_cast<int>(view.visible.size()))
        view.selected = static_cast<size_t>(next);
}

bool activate_catalog(CatalogView &view
#if CLOUDPLAY_PS5
                      , const std::string &npsso
#endif
                      ) {
    if (view.showing_purchase) return false;
    if (view.focus == 0) {
#if CLOUDPLAY_PS5
        radio_ime_request(view.search.c_str(), "Search games", "Game title",
                          search_result, &view);
#endif
        return false;
    }
    if (view.focus < 5) {
        int *option = view.focus == 1 ? &view.category :
                      view.focus == 2 ? &view.platform :
                      view.focus == 3 ? &view.service : &view.sort;
        const int count = view.focus == 1 ? 6 : view.focus == 2 ? 4 : 3;
        *option = (*option + 1) % count;
        filter_catalog(view);
        return false;
    }
    if (view.visible.empty()) return false;
    const auto &game = view.games[view.visible[view.selected]];
    if (!view.choosing_variant && game.variants.size() > 1) {
        view.choosing_variant = true;
        view.variant_choice = 0;
        const auto recent = std::find_if(view.recent_launches.begin(),
                                        view.recent_launches.end(), [&](const auto &launch) {
            return cloudplay::recent_launch_matches_game(launch, game);
        });
        if (recent != view.recent_launches.end()) {
            for (size_t index = 0; index < game.variants.size(); ++index) {
                const auto &candidate = game.variants[index];
                const bool identifier_match = !recent->variant_id.empty() &&
                    candidate.identifier == recent->variant_id;
                const bool service_match = recent->variant_id.empty() &&
                    candidate.platform == recent->platform &&
                    candidate.service_type == recent->service_type;
                if (identifier_match || service_match) {
                    view.variant_choice = index;
                    break;
                }
            }
        }
        return false;
    }
    const auto &variant = view.choosing_variant ? game.variants[view.variant_choice] :
                           static_cast<const cloudplay::CloudVariant &>(game);
    if (!variant.is_playable || variant.identifier.empty()) {
        const bool purchasable = equal_ci(game.category, "purchaseable") ||
                                 equal_ci(game.category, "purchasable");
        if (purchasable && (!game.concept_id.empty() || !game.product_id.empty())) {
            std::string locale = view.context.locale;
            if (locale.empty()) locale = view.context.store_language;
            if (locale.empty()) locale = "en-us";
            for (char &ch : locale) {
                if (ch == '_') ch = '-';
                else ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
            }
            locale.erase(std::remove_if(locale.begin(), locale.end(), [](unsigned char ch) {
                return !std::isalnum(ch) && ch != '-';
            }), locale.end());
            if (locale.find('-') == std::string::npos && !view.context.store_country.empty()) {
                locale += "-";
                for (unsigned char ch : view.context.store_country)
                    if (std::isalnum(ch)) locale += static_cast<char>(std::tolower(ch));
            }
            if (locale.empty()) locale = "en-us";
            view.purchase_url = "https://store.playstation.com/" + locale +
                (game.concept_id.empty() ? "/product/" + game.product_id :
                                           "/concept/" + game.concept_id);
            view.showing_purchase = true;
            view.status.clear();
        } else {
            view.status = "This version cannot be streamed";
        }
        view.choosing_variant = false;
        return false;
    }
#if CLOUDPLAY_PS5
    if (npsso.empty()) {
        view.status = "Set NPSSO before launching Cloud Play";
        return false;
    }
    view.launch_game = game;
    view.launch_variant = variant;
    view.status = "Allocating Cloud Play session";
#else
    view.status = "Stream launch requires PS5 hardware";
#endif
    view.choosing_variant = false;
#if CLOUDPLAY_PS5
    return true;
#else
    return false;
#endif
}
#endif

void change(cloudplay::CloudSettings &settings, SettingRow row, int direction) {
    using namespace cloudplay;
    (void)direction;
    switch (row) {
#if LANPLAY_ENABLE_CLOUD
    case SettingRow::CloudService:
        settings.service = settings.service == CloudService::PS5Cloud ?
            CloudService::PSNow : CloudService::PS5Cloud;
        break;
    case SettingRow::Resolution: {
        constexpr int resolutions[] = {720, 1080, 1440, 2160};
        int at = 1;
        for (int i = 0; i < 4; ++i)
            if (resolutions[i] == settings.selected().resolution) at = i;
        settings.selected().resolution = resolutions[(at + direction + 4) % 4];
        break;
    }
    case SettingRow::GameLanguage: {
        size_t count = 0;
        const char *const *languages = supported_cloud_languages(count);
        size_t at = 0;
        for (size_t i = 0; i < count; ++i)
            if (settings.selected().game_language == languages[i]) at = i + 1;
        at = (at + count + 1 + direction) % (count + 1);
        settings.selected().game_language = at ? languages[at - 1] : "";
        break;
    }
    case SettingRow::Datacenter: {
        const auto choices = cloud_datacenter_names(settings.selected());
        size_t at = 0;
        for (size_t i = 0; i < choices.size(); ++i)
            if (choices[i] == settings.selected().datacenter) at = i;
        settings.selected().datacenter = choices[
            (at + choices.size() + direction) % choices.size()];
        break;
    }
    case SettingRow::Bitrate: {
        int mbps = settings.selected().bitrate_kbps / 1000 + direction;
        if (mbps < 2) mbps = 2;
        if (mbps > 200) mbps = 200;
        settings.selected().bitrate_kbps = mbps * 1000;
        break;
    }
    case SettingRow::VideoRecovery: {
        int mode = static_cast<int>(settings.selected().video_recovery_mode);
        mode = (mode + direction + 3) % 3;
        settings.selected().video_recovery_mode =
            static_cast<VideoRecoveryMode>(mode);
        break;
    }
#endif
    default:
        break; // LAN rows and the trigger test are handled in the input loop
    }
}

#if CLOUDPLAY_PS5
#if LANPLAY_ENABLE_CLOUD
const char *recovery_label(cloudplay::VideoRecoveryMode mode) {
    switch (mode) {
    case cloudplay::VideoRecoveryMode::Simple: return "Simple";
    case cloudplay::VideoRecoveryMode::IDR: return "IDR";
    case cloudplay::VideoRecoveryMode::Hybrid: return "Hybrid";
    }
    return "IDR";
}
#endif

cloudplay::CloudUiRow settings_row(SettingRow row, const cloudplay::CloudSettings &settings,
                                   const cloudplay::CloudSettings &defaults,
                                   const lanplay::LanStreamSettings &lan,
                                   const lanplay::AccountStatus &psn) {
    using namespace cloudplay;
    CloudUiRow result;
    if (const auto field = lan_field(row)) {
        result.label = lanplay::lan_setting_label(*field);
        result.value = lanplay::lan_setting_value_text(lan, *field);
        result.default_value =
            "Default " + lanplay::lan_setting_value_text(lanplay::LanStreamSettings{}, *field);
        if (*field == lanplay::LanSettingField::Bitrate) {
            const auto &presets = lanplay::kLanBitratePresetsKbps;
            const auto at = std::find(presets.begin(), presets.end(), lan.bitrate_kbps);
            if (at != presets.end())
                result.slider_percent = static_cast<int>((at - presets.begin()) * 100 /
                                                         static_cast<long>(presets.size() - 1));
        }
        return result;
    }
#if LANPLAY_ENABLE_CLOUD
    const ServiceSettings &selected = settings.selected();
    const ServiceSettings &default_service = settings.service == CloudService::PS5Cloud ?
        defaults.ps5_cloud : defaults.ps_now;
#endif
    switch (row) {
#if LANPLAY_ENABLE_CLOUD
    case SettingRow::CloudService:
        result.label = "Cloud service";
        result.value = settings.service == CloudService::PS5Cloud ? "PS5 Cloud" : "PS Now";
        break;
    case SettingRow::Resolution:
        result.label = "Resolution";
        result.value = resolution_label(selected.resolution);
        result.default_value = "Default " + resolution_label(default_service.resolution);
        break;
    case SettingRow::GameLanguage:
        result.label = "Game language";
        result.value = selected.game_language.empty() ? "Auto" : selected.game_language;
        result.default_value = "Default " + (default_service.game_language.empty() ?
            std::string("Auto") : default_service.game_language);
        break;
    case SettingRow::Datacenter:
        result.label = "Datacenter";
        result.value = selected.datacenter;
        result.default_value = "Default " + default_service.datacenter;
        break;
    case SettingRow::Bitrate: {
        const int mbps = selected.bitrate_kbps / 1000;
        result.label = "Bitrate";
        result.value = std::to_string(mbps) + " Mbps";
        result.default_value =
            "Default " + std::to_string(default_service.bitrate_kbps / 1000) + " Mbps";
        result.slider_percent = std::clamp((mbps - 2) * 100 / 198, 0, 100);
        break;
    }
    case SettingRow::VideoRecovery:
        result.label = "Video recovery";
        result.value = recovery_label(selected.video_recovery_mode);
        result.default_value =
            "Default " + std::string(recovery_label(default_service.video_recovery_mode));
        break;
#endif
    case SettingRow::PsnPlay:
        result.label = "Play over PSN (experimental)";
        result.value = lanplay::psn_setting_text(psn).play;
        result.default_value = "Default Off";
        break;
    case SettingRow::PsnSignin: {
        const lanplay::PsnSettingText text = lanplay::psn_setting_text(psn);
        result.label = "PSN sign-in";
        result.value = text.signin;
        result.default_value = text.signin_hint;
        break;
    }
    default:
        break;
    case SettingRow::TriggerTest: {
        static const char *const trigger_modes[] = {"Off / clear", "Soft resistance",
                                                    "Weapon click", "Trigger vibrate"};
        result.label = "Trigger test";
        result.value = std::string(trigger_modes[trigger_test_mode % 4]) + " · " +
            trigger_test_label;
        result.default_value = "No game needed — feel L2/R2";
        break;
    }
    }
    return result;
}

cloudplay::CloudUiModel settings_ui_model(const cloudplay::CloudSettings &settings,
                                          const cloudplay::CloudSettings &defaults,
                                          const lanplay::LanStreamSettings &lan, int focused,
                                          const lanplay::AccountStatus &psn) {
    using namespace cloudplay;
    CloudUiModel model;
    model.screen = CloudUiScreen::Settings;
    for (int index = 0; index < settings_row_count; ++index) {
        CloudUiRow row = settings_row(setting_rows[index], settings, defaults, lan, psn);
        row.focused = focused == index;
        model.rows.push_back(std::move(row));
    }
#if !LANPLAY_ENABLE_CLOUD
    model.sheet_eyebrow = "LANPLAY";
    model.sheet_title = "Settings";
    model.sheet_subtitle =
        "Stream and controller options. Changes apply when the next stream starts.";
#endif
    if (const auto field = lan_field(setting_rows[focused]);
        field == lanplay::LanSettingField::Resolution &&
        lanplay::lan_resolution_experimental(lan.resolution))
        model.status = "1440p and 2160p are experimental: the console or the decoder may refuse them.";
    if (setting_rows[focused] == SettingRow::PsnPlay)
        model.status = "Experimental. On, LanPlay can play a PS5 that is not on this network through "
                       "your PSN sign-in, made on the phone page. Off signs out and deletes it.";
    else if (setting_rows[focused] == SettingRow::PsnSignin)
        model.status = !psn.enabled ? "Turn on Play over PSN first."
                       : psn.signed_in
                           ? "X signs out: this PS5 forgets the PSN tokens and the account ID."
                           : "Sign in on your phone: X shows the page's address and a QR code.";
    model.controls = "X - Change value · Trigger test applies immediately";
    return model;
}

cloudplay::CloudUiModel consoles_ui_model(const std::vector<lanplay::LanHost> &hosts,
                                          const lanplay::LanState &state,
                                          const lanplay::ConsolesFocus &page,
                                          const std::string &empty_message,
                                          const std::vector<lanplay::ConsoleLive> &live) {
    using namespace cloudplay;
    CloudUiModel model;
    model.screen = CloudUiScreen::Consoles;
    const int64_t now = lanplay::lan_unix_now();
    model.consoles = lanplay::console_cards(hosts, state, page.selected, now, live, true);
    const lanplay::ConsoleLive focused =
        page.selected < live.size() ? live[page.selected] : lanplay::ConsoleLive{};
    const bool asleep = focused.presence == lanplay::HostPresence::Standby ||
                        focused.presence == lanplay::HostPresence::Waking;
    model.console_is_add_tile = page.selected >= hosts.size();
    model.console_stream_hint = model.console_is_add_tile ? "Add a console" :
                                asleep ? "Wake and play" : "Stream";
    model.console_can_wake = focused.presence == lanplay::HostPresence::Standby;
    model.consoles_count = lanplay::console_count_label(hosts.size());
    model.consoles_empty_message = empty_message;
    if (page.details_open && page.selected < hosts.size()) {
        const lanplay::LanHost &host = hosts[page.selected];
        model.showing_console_details = true;
        model.details_title = lanplay::console_title(host);
        model.details = lanplay::console_details(host, state, now, focused);
        model.console_can_remove = true;
    }
    return model;
}

cloudplay::CloudUiModel about_ui_model() {
    cloudplay::CloudUiModel model;
    model.screen = cloudplay::CloudUiScreen::About;
    return model;
}

#if LANPLAY_ENABLE_CLOUD
cloudplay::CloudUiModel tokens_ui_model(const cloudplay::CredentialHttpServer &server) {
    using namespace cloudplay;
    CloudUiModel model;
    model.screen = CloudUiScreen::Tokens;
    const Credentials &credentials = server.credentials();
    const PsnTokenExpiryState expiry_state = psn_token_expiry_state(credentials);
    std::string expiry = credentials.psn_auth_token_expiry.empty() ? "Not set" :
        credentials.psn_auth_token_expiry;
    if (expiry_state == PsnTokenExpiryState::Expired) expiry += " · Expired";
    else if (expiry_state == PsnTokenExpiryState::Invalid) expiry += " · Invalid expiry";
    const char *labels[] = {"NPSSO", "PSN access token", "PSN refresh token",
                            "Access token expiry", "PSN account ID"};
    const std::string values[] = {
        credentials.npsso.empty() ? "Not set" : "••••••••••••••••••••••••••••••••",
        credentials.psn_access_token.empty() ? "Not set" :
            "••••••••••••••••••••••••••••••••",
        credentials.psn_refresh_token.empty() ? "Not set" :
            "••••••••••••••••••••••••••••••••",
        expiry,
        credentials.psn_account_id.empty() ? "Not set" :
            "••••••••••••••••••••••••••••••••"
    };
    for (int index = 0; index < 5; ++index) {
        CloudUiRow row;
        row.label = labels[index];
        row.value = values[index];
        model.rows.push_back(std::move(row));
    }
    model.status = server.status();
    model.controls.clear();
    return model;
}

cloudplay::CloudUiModel resolves_ui_model(size_t scroll) {
    using namespace cloudplay;
    CloudUiModel model;
    model.screen = CloudUiScreen::Resolves;
    const auto rules = psn_resolve_rules();
    const size_t first = rules.size() > 5 ? std::min(scroll, rules.size() - 5) : 0;
    for (size_t slot = 0; slot < 5 && first + slot < rules.size(); ++slot) {
        CloudUiRow row;
        row.label = rules[first + slot].first;
        row.value = rules[first + slot].second;
        model.rows.push_back(std::move(row));
    }
    model.status = std::to_string(rules.size()) + " DNS resolves active";
    model.controls.clear();
    return model;
}

cloudplay::CloudUiModel catalog_ui_model(
    const CatalogView &view, const cloudplay::CredentialHttpServer &server,
    const cloudplay::CloudCoverDownloader &cover_downloader,
    bool catalog_loading) {
    using namespace cloudplay;
    CloudUiModel model;
    model.screen = CloudUiScreen::Catalog;
    static const char *category_labels[] = {"Recently played", "All games", "Playable",
                                            "Owned", "Streamable", "Purchasable"};
    static const char *platform_labels[] = {"All systems", "PS5", "PS4", "PS3"};
    static const char *service_labels[] = {"All services", "PS5 Cloud", "PS Now"};
    static const char *sort_labels[] = {"Playable first", "A–Z", "Z–A"};
    model.filters = {view.search.empty() ? "Search games" : view.search,
                     category_labels[view.category], platform_labels[view.platform],
                     service_labels[view.service],
                     view.category == 0 ? "Recent first" : sort_labels[view.sort]};
    model.catalog_loading = catalog_loading;
    model.catalog_controls_enabled = !catalog_loading && !view.games.empty();
    model.focused_filter = model.catalog_controls_enabled && view.focus < 5 ? view.focus : -1;
    model.count = std::to_string(view.visible.size()) + " / " +
                  std::to_string(view.games.size());
    const size_t first_row = view.selected / catalog_columns > 1 ?
        view.selected / catalog_columns - 1 : 0;
    const size_t first = first_row * catalog_columns;
    for (size_t slot = 0; slot < catalog_slots && first + slot < view.visible.size(); ++slot) {
        const CloudGame &game = view.games[view.visible[first + slot]];
        const std::string id = game.product_id.empty() ? game.identifier : game.product_id;
        CloudUiCard card;
        card.title = display_game_name(game.name);
        card.platform = game.platform;
        card.availability = game.is_owned ? (game.is_playable ? "Owned · Cloud" : "Owned") :
                            (game.is_playable ? "Cloud" : "Store");
        if (!id.empty()) {
            const std::string key = cloud_cover_key(id);
            card.cover_image = cover_downloader.image(key);
            if (card.cover_image) card.cover_source = "memory-cover://" + key;
        }
        card.selected = view.focus == 5 && first + slot == view.selected;
        model.cards.push_back(std::move(card));
    }
    model.choosing_variant = view.choosing_variant && !view.visible.empty();
    model.showing_purchase = view.showing_purchase && !view.visible.empty();
    model.selected_variant = static_cast<int>(view.variant_choice);
    if (model.choosing_variant) {
        const CloudGame &game = view.games[view.visible[view.selected]];
        model.selected_game = display_game_name(game.name);
        for (size_t index = 0; index < game.variants.size() && index < 4; ++index) {
            const CloudVariant &variant = game.variants[index];
            model.variants.push_back(variant.platform +
                (variant.service_type.empty() ? std::string() : " · " + variant.service_type));
        }
    }
    if (model.showing_purchase) {
        const CloudGame &game = view.games[view.visible[view.selected]];
        model.purchase_game = display_game_name(game.name);
        model.purchase_url = view.purchase_url;
    }
    model.status = server.access_state() == CloudAccessState::Expired ?
        server.status() : (view.status.empty() ? server.status() : view.status);
    model.controls = "X - Launch  •  OPTIONS - Refresh";
    model.catalog_empty_message = view.games.empty() ?
        "Catalog could not be loaded. Press OPTIONS to try again." :
        view.category == 0 ? "Games you launch will appear here." :
                             "No games match the selected filters.";
    return model;
}
#endif
#endif

} // namespace

int main(int argc, char **argv) {
    using namespace cloudplay;
    debug_event("boot");
#if CLOUDPLAY_PS5
    app_log_allocator("app", "allocator_ready");
#endif
    SDL_SetMainReady();
    if (SDL_Init(SDL_INIT_AUDIO | SDL_INIT_TIMER | SDL_INIT_EVENTS) != 0) {
        debug_event("sdl_runtime_failed");
        return 1;
    }
    debug_event("sdl_runtime_ready");
#if CLOUDPLAY_PS5
    debug_event("paper_ui_construct_start");
    CloudUiView cloud_ui;
    debug_event("paper_ui_construct_done");
    debug_event("paper_ui_initialize_start");
    const bool paper_ui_ready = cloud_ui.initialize();
    debug_event("paper_ui_ready", paper_ui_ready);
    if (!paper_ui_ready) {
        SDL_Quit();
        return 1;
    }
#else
    debug_event("paper_ui_required");
    SDL_Quit();
    return 1;
#endif
#if CLOUDPLAY_PS5
    const char *settings_path = "/download0/settings.json";
#else
    const char *settings_path = "./chiaki-cloud-settings.json";
#endif
    CloudSettingsStore settings_store(settings_path);
    CloudSettings build_defaults;
    CloudSettings settings = build_defaults;
    CloudSettings stored_settings;
    const bool settings_loaded = settings_store.load(stored_settings);
    if (settings_loaded) settings = std::move(stored_settings);
    debug_event("settings_loaded", settings_loaded);
    lanplay::ConsolesFocus consoles;
    // LAN stream settings live in lan_settings.json. A phase 01 user's stats and
    // touchpad choice from settings.json is carried over once.
    lanplay::LanStreamSettings lan_settings;
    bool lan_settings_dirty = false;
    {
        const lanplay::LanSettingsResult loaded = lanplay::load_lan_settings();
        lan_settings = loaded.settings;
        cloudplay::app_log("lan", "lan_settings_loaded", loaded.error.empty() ? 1 : 0);
        if (loaded.fallbacks)
            cloudplay::app_log("lan", "lan_settings_fallbacks", static_cast<int>(loaded.fallbacks));
        if (loaded.error == "missing") {
            lan_settings.stats_overlay = settings.show_stream_stats;
            lan_settings.touchpad_touch = settings.touchpad_touch;
            lan_settings_dirty = true;
        }
    }
    auto change_setting = [&](SettingRow row, int direction) {
        if (const auto field = lan_field(row)) {
            lan_settings = lanplay::lan_settings_step(lan_settings, *field, direction);
            lan_settings_dirty = true;  // saved when the Settings page is left
#if LANPLAY_ENABLE_CLOUD
            if (*field == lanplay::LanSettingField::StatsOverlay) {
                settings.show_stream_stats = lan_settings.stats_overlay;  // cloud streams
                debug_event("settings_saved", settings_store.save(settings));
            }
#endif
            return;
        }
        change(settings, row, direction);
        debug_event("settings_saved", settings_store.save(settings));
    };
#if LANPLAY_ENABLE_CLOUD
#if CLOUDPLAY_PS5
    psn_set_resolve_rules(settings.dns_resolves);
#endif
    const char *catalog_path =
#if CLOUDPLAY_PS5
        "/download0/catalog.json";
#else
        "./chiaki-cloud-catalog.json";
#endif
    CloudCatalogStore catalog_store(catalog_path);
    const char *recent_path =
#if CLOUDPLAY_PS5
        "/download0/recent.json";
#else
        "./recent.json";
#endif
    RecentLaunchStore recent_store(recent_path);
    debug_event("cloud_access_ready", cloud_access_ready(settings));
    CredentialHttpServer server{settings_store, settings};
    debug_event("credentials_loaded", !server.credentials().npsso.empty());
#if CLOUDPLAY_PS5
    debug_event("psn_auth_present", !server.credentials().psn_access_token.empty());
    debug_event("psn_refresh_present", !server.credentials().psn_refresh_token.empty());
    debug_event("psn_expiry_present", !server.credentials().psn_auth_token_expiry.empty());
    debug_event("psn_account_present", !server.credentials().psn_account_id.empty());
#endif
    CatalogView catalog;
    catalog.focus = 5;
    debug_event("recent_loaded", recent_store.load(catalog.recent_launches));
    const bool catalog_loaded = catalog_store.load(catalog.games, &catalog.context);
    debug_event("catalog_loaded", catalog_loaded);
    catalog.category = has_recent_games(catalog) ? 0 : 1;
    filter_catalog(catalog);
    debug_event("http_server", server.start(setup_http_port));
    debug_event("http_error_step", server.error_step());
    debug_event("http_errno", server.error_number());
#endif
    (void)argc;
    (void)argv;
#if CLOUDPLAY_PS5
#if LANPLAY_ENABLE_CLOUD
    CloudCatalogClient online_catalog(catalog_store);
#endif
    const bool streaming_backend_ready = chiaki_lib_init() == CHIAKI_ERR_SUCCESS;
    debug_event("streaming_backend_ready", streaming_backend_ready);
#if LANPLAY_ENABLE_CLOUD
    auto stream = std::make_unique<CloudStreamClient>();
    auto cover_downloader = std::make_unique<CloudCoverDownloader>();
    bool pending_catalog_refresh = false;
    bool catalog_opened_once = false;
    bool default_catalog_mode_pending = catalog.games.empty();
    unsigned loaded_online_catalog_generation = 0;
    std::string last_online_status;
#endif
    const bool pad_ready = radio_input_init();
    const bool ime_ready = pad_ready && radio_ime_init();
    debug_event("pad_ready", pad_ready);
    debug_event("ime_ready", ime_ready);
    // Consoles come from lan_hosts.json; last use per console from lan_state.json.
    lanplay::LanHostsResult lan_hosts = lanplay::load_lan_hosts();
    cloudplay::app_log("lan", "hosts_loaded", static_cast<int>(lan_hosts.hosts.size()));
    if (lan_hosts.rejected)
        cloudplay::app_log("lan", "hosts_rejected", static_cast<int>(lan_hosts.rejected));
    lanplay::LanState lan_state = lanplay::load_lan_state();
    cloudplay::app_log("lan", "state_loaded", static_cast<int>(lan_state.hosts.size()));
    auto lan_stream = std::make_unique<lanplay::LanStreamClient>();
    bool lan_streaming = false;
    std::string lan_stream_name;  // console title of the running LAN stream
    bool lan_stream_remote = false;  // ... and whether it goes to the remote address
    // Options + Circle with "On exit: Ask": the Rest Mode question is up.
    bool exit_prompt = false;
    bool exit_prompt_armed = false;  // the chord's own presses are ignored
    std::string lan_status = lanplay::hosts_notice(lan_hosts);
    std::string local_ip = lanplay::local_ipv4_address();
    uint64_t local_ip_checked_at = SDL_GetTicks64();
    bool consoles_presented = false;
    // Discovery runs while the Consoles page is visible and never during a stream.
    lanplay::DiscoveryService discovery;
    discovery.set_self_address(lanplay::parse_ipv4(local_ip).value_or(0));
    const bool discovery_ready = discovery.start(lan_hosts.hosts);
    cloudplay::app_log("lan", "discovery_ready", discovery_ready ? 1 : 0);
    bool discovery_active = true;
    lanplay::DiscoverySnapshot discovery_snapshot;
    uint64_t synced_revision = 0;
    WakeRequest wake_request;
    IpEdit ip_edit;
    bool remove_confirm = false;
    // Stream error screen or controls help over the Consoles page.
    struct Dialog {
        bool open = false;
        std::string eyebrow;
        std::string title;
        std::vector<std::string> lines;
    } dialog;
    auto show_help = [&]() {
        dialog = Dialog{true, "CONTROLS", "Playing with LanPlay", {
            "Options + Circle ends a stream and brings you back here. Settings › On exit "
            "chooses whether the console goes to Rest Mode.",
            "Options + Triangle presses the PS button on the console you stream. The PS button "
            "itself opens the menu of the PS5 running LanPlay.",
            "X streams the selected console, through its remote address when it is not on this "
            "network, or over PSN when you turned that on and signed in; a console in Rest Mode "
            "is woken first. Triangle only wakes it.",
            "The Add a console tile links another console with the PIN of its Link Device screen.",
            "Square shows details: change the IP address, set a remote address for playing away "
            "from home (Square again) or remove the console."}};
    };
    std::string toast;
    uint64_t toast_until = 0;
    auto show_toast = [&](std::string text) {
        toast = std::move(text);
        toast_until = SDL_GetTicks64() + toast_ms;
    };
    // Replaces the console list after lan_hosts.json was written.
    auto apply_hosts = [&](std::vector<lanplay::LanHost> hosts) {
        for (lanplay::LanHost &old : lan_hosts.hosts) {
            old.regist_key.fill(0);
            old.morning.fill(0);
        }
        lan_hosts.hosts = std::move(hosts);
        lan_hosts.rejected = 0;
        lan_hosts.error.clear();
        discovery.set_hosts(lan_hosts.hosts);
        if (consoles.selected >= lan_hosts.hosts.size())
            consoles.selected = lan_hosts.hosts.empty() ? 0 : lan_hosts.hosts.size() - 1;
        wake_request.active = false;
        cloudplay::app_log("lan", "hosts_loaded", static_cast<int>(lan_hosts.hosts.size()));
    };
    // Phone "Add console" page on the setup HTTP server (port 9055).
    lanplay::LanRegistWorker regist;
    lanplay::LanSetupContext setup_context;
    setup_context.registered = [&] { return lan_hosts.hosts; };
    setup_context.local_ip = [&] { return local_ip; };
    setup_context.discovered = [&] {
        std::vector<lanplay::ConsoleSummary> found;
        for (const lanplay::DiscoveredConsole &console : discovery_snapshot.discovered)
            found.push_back({console.nickname, lanplay::format_mac(console.mac), console.host,
                             console.ps5,
                             console.state == lanplay::ReplyState::Ready ? "ready" : "standby"});
        return found;
    };
    setup_context.start_regist = [&](const lanplay::RegistRequest &request) {
        return regist.start(request, lan_hosts.hosts, discovery_snapshot.discovered);
    };
    setup_context.regist_status = [&] { return regist.status(); };
    setup_context.import_hosts = [&](const std::vector<lanplay::LanHost> &incoming) {
        lanplay::ImportOutcome outcome;
        outcome.merge = lanplay::merge_hosts_by_mac(lan_hosts.hosts, incoming);
        if (!outcome.merge.ok) return outcome;
        // A small atomic write on the UI thread, like the settings saves.
        outcome.saved = lanplay::save_lan_hosts(outcome.merge.hosts);
        cloudplay::app_log("lan", "hosts_saved", outcome.saved ? 1 : 0);
        if (outcome.saved) {
            apply_hosts(outcome.merge.hosts);
            const size_t count = outcome.merge.added + outcome.merge.updated;
            show_toast(count == 1 && incoming.size() == 1
                           ? "Console added: " + lanplay::console_title(incoming.front())
                           : std::to_string(count) + " consoles imported");
        }
        return outcome;
    };
    // "Play over PSN" (experimental, D-009): off until the user turns it on in
    // Settings. lan_psn.json holds the opt-in and the phone page's sign-in,
    // which also supplies the account ID for PIN registration.
    auto psn_tokens = std::make_shared<lanplay::PsnTokenStore>();
    const std::string psn_loaded = psn_tokens->load();
    cloudplay::app_log("lan", "psn_loaded", psn_loaded.empty() ? 1 : 0);
    // A file that cannot be used, or one left over by switching off, goes.
    if (psn_loaded == "invalid" || (psn_loaded.empty() && !psn_tokens->opted_in()))
        cloudplay::app_log("lan", "psn_file_removed", psn_tokens->set_opt_in(false) ? 1 : 0);
    lanplay::LanAccount account(psn_tokens, lanplay::ps5_account_exchange);
    // Sony's names over DNS-over-HTTPS while PSN play is on (lan_psn_dns.hpp).
    lanplay::psn_dns_resolver().set_self_address(lanplay::parse_ipv4(local_ip).value_or(0));
    lanplay::psn_dns_resolver().set_enabled(psn_tokens->opted_in());
    setup_context.saved_account = [&] { return account.account(); };
    setup_context.account_status = [&] { return account.status(); };
    setup_context.start_signin = [&](lanplay::SigninRequest request) {
        return account.start(std::move(request));
    };
    setup_context.sign_out = [&] { return account.sign_out(); };
    setup_context.login_url = [] { return lanplay::psn_login_url(); };
    // "Add a console" sheet on the Consoles page, on the same worker and save path.
    lanplay::AddConsoleHooks add_hooks;
    add_hooks.local_ip = setup_context.local_ip;
    add_hooks.candidates = [&] {
        return lanplay::addable_consoles(setup_context.discovered(), lan_hosts.hosts, local_ip);
    };
    add_hooks.saved_account = setup_context.saved_account;
    add_hooks.phone_signin = [&] { return psn_tokens->opted_in(); };
    add_hooks.start_regist = setup_context.start_regist;
    add_hooks.cancel_regist = [&] { regist.cancel(); };
    add_hooks.regist_status = setup_context.regist_status;
    lanplay::use_ps5_keyboard(add_hooks, ime_ready);
    lanplay::AddConsoleSheet add_console(std::move(add_hooks));
    lanplay::LanSetupRoutes setup_routes(setup_context, add_console_path);
    lanplay::LanInternetPlay internet_play(psn_tokens, lanplay::make_chiaki_psn_backend());
    // Settings: the QR code of the phone page, for signing in to PSN there.
    bool psn_qr_open = false;
    bool psn_was_signed_in = psn_tokens->ready();
    auto psn_page_url = [&]() -> std::string {
        if (local_ip.empty()) return {};
        return "http://" + local_ip + ":" + std::to_string(setup_http_port) + add_console_path;
    };
    // "Play over PSN" switches with X or Left/Right. "PSN sign-in": X shows the
    // phone page, or signs out.
    auto psn_setting = [&](SettingRow row, bool cross) {
        const lanplay::AccountStatus psn = account.status();
        if (row == SettingRow::PsnPlay) {
            const bool on = !psn.enabled;
            const bool saved = account.set_enabled(on);
            lanplay::psn_dns_resolver().set_enabled(psn_tokens->opted_in());
            psn_was_signed_in = psn_tokens->ready();
            if (on) {
                psn_qr_open = saved;  // sign in on the phone next
                if (!saved) show_toast("Could not turn on Play over PSN");
            } else {
                psn_qr_open = false;
                show_toast(!saved        ? "Play over PSN is off, but its file could not be deleted"
                           : psn.signed_in ? "Signed out of PSN. Nothing is kept on this PS5."
                                           : "Play over PSN is off");
            }
            return;
        }
        if (!cross) return;
        if (!psn.enabled) {
            show_toast("Turn on Play over PSN first");
        } else if (psn.signed_in) {
            show_toast(account.sign_out() ? "Signed out of PSN" : "Could not sign out right now");
            psn_was_signed_in = psn_tokens->ready();
        } else {
            psn_qr_open = true;
        }
    };
#if !LANPLAY_ENABLE_CLOUD
    CredentialHttpServer server{settings_store, settings};
    server.set_routes(&setup_routes, false);
    debug_event("http_server", server.start(setup_http_port));
    debug_event("http_error_step", server.error_step());
#else
    server.set_routes(&setup_routes, true);
#endif
#endif
    View view = View::Consoles;
    int focused = 0;
#if CLOUDPLAY_PS5 && LANPLAY_ENABLE_CLOUD
    size_t resolve_scroll = 0;
    int catalog_repeat_direction = 0;
    uint64_t catalog_repeat_at = 0;
#endif
    bool running = true;
    uint64_t last_draw = 0;
#if LANPLAY_ENABLE_CLOUD
    unsigned loaded_settings_generation = 0;
    CloudAccessState observed_access_state = cloud_access_state(settings);
#endif
    bool first_frame = true;
#if CLOUDPLAY_PS5
    bool ui_video_active = true;
    auto close_ui_video = [&]() {
        cloud_ui.shutdown();
        ui_video_active = false;
        debug_event("ui_video_released_for_agc");
    };
    auto open_ui_video = [&]() {
        if (ui_video_active) return true;
        SDL_Delay(100);
        const bool restored = cloud_ui.initialize();
        debug_event("paper_ui_restored", restored);
        if (!restored)
            return false;
        ui_video_active = true;
        last_draw = 0;
        return true;
    };
#if LANPLAY_ENABLE_CLOUD
    auto start_native_stream = [&]() {
        pending_catalog_refresh = false;
        close_ui_video();
        SDL_Delay(100);
        if (!stream->start(catalog.launch_game, catalog.launch_variant, settings,
                           catalog.context, server.credentials().npsso)) {
            debug_event("stream_start_failed");
            catalog.status = stream->status();
            (void)open_ui_video();
            return false;
        }
        record_recent_launch(catalog.recent_launches, catalog.launch_game,
                             catalog.launch_variant);
        debug_event("recent_saved", recent_store.save(catalog.recent_launches));
        if (catalog.category == 0) {
            catalog.selected = 0;
            filter_catalog(catalog);
        }
        view = View::Stream;
        debug_event("stream_started_native");
        return true;
    };
#endif
    // Same EGL -> AGC handoff as the cloud stream: release the UI, then start.
    // `remote` streams to the console's remote address (port forwarding).
    auto start_lan_stream = [&](size_t index, bool remote,
                                std::shared_ptr<lanplay::PsnLink> internet = {}) {
        if (index >= lan_hosts.hosts.size()) return false;
        consoles.details_open = false;
        if (!streaming_backend_ready) {
            lan_status = "Streaming backend initialization failed";
            return false;
        }
        const lanplay::LanHost &listed = lan_hosts.hosts[index];
        if (remote && listed.remote_host.empty()) remote = false;
        // Never stream the PS5 running LanPlay: it loops its own video output.
        if (local_ip.empty()) local_ip = lanplay::local_ipv4_address();
        if (lanplay::is_self_address(remote ? listed.remote_host : listed.host, local_ip)) {
            show_toast(lanplay::kSelfHostMessage);
            cloudplay::app_log("lan", "self_host_refused", 2);
            return false;
        }
        // No discovery traffic while streaming; the loop resumes it on Consoles.
        discovery.pause();
        discovery_active = false;
        wake_request.active = false;
        // The discovery copy carries an address healed since the list was loaded.
        const std::optional<lanplay::LanHost> healed = discovery.host(index);
        const lanplay::LanHost &host = healed && healed->mac == lan_hosts.hosts[index].mac &&
                                               !lanplay::is_self_address(healed->host, local_ip)
                                           ? *healed
                                           : lan_hosts.hosts[index];
        close_ui_video();
        SDL_Delay(100);
        lanplay::LanStreamOptions options;
        options.show_stream_stats = lan_settings.stats_overlay;
        options.forward_touchpad_touch = lan_settings.touchpad_touch;
        options.video = lanplay::lan_video_profile(lan_settings, host.ps5);
        options.remote = remote;
        options.internet = std::move(internet);
        if (!lan_stream->start(host, options)) {
            lan_status = lan_stream->status();
            debug_event("lan_stream_start_failed");
            (void)open_ui_video();
            return false;
        }
        lan_streaming = true;
        lan_stream_name = lanplay::console_title(host);
        lan_stream_remote = remote;
        lan_status.clear();
        // The UI is released here, so this small write cannot stall a frame.
        lan_state = lanplay::with_last_used(lan_state, host.mac, lanplay::lan_unix_now());
        cloudplay::app_log("lan", "state_saved", lanplay::save_lan_state(lan_state) ? 1 : 0);
        view = View::Stream;
        return true;
    };
    auto stop_native_stream = [&]() {
        exit_prompt = false;
        const bool was_lan = lan_streaming;
        if (was_lan) {
            lan_stream->stop();
            lan_status = lan_stream->status();
            lan_streaming = false;
            // Error screen with a one-line fix for streams that ended badly.
            const int reason = lan_stream->last_quit_reason();
            const bool login_pin = lan_stream->login_pin_requested();
            if (reason >= 0 || login_pin) {
                const lanplay::LanQuitKind kind = lanplay::lan_quit_kind(reason, login_pin);
                const lanplay::LanQuitMessage message =
                    lanplay::lan_quit_message(kind, lan_stream_remote);
                cloudplay::app_log("lan", "quit_kind", static_cast<int>(kind));
                if (message.is_error)
                    dialog = Dialog{true, "STREAM ENDED", message.title, {message.fix}};
            }
        }
#if LANPLAY_ENABLE_CLOUD
        else {
            stream->stop();
            catalog.status = stream->status();
        }
#endif
        SDL_Delay(100);
        if (!open_ui_video()) running = false;
#if LANPLAY_ENABLE_CLOUD
        view = was_lan ? View::Consoles : View::Catalog;
#else
        view = View::Consoles;
#endif
        debug_event("stream_stopped_native");
    };
    // Options + Circle: ends the stream, and puts the console to sleep when the
    // "On exit" setting (or the answer to its question) says so.
    auto finish_stream_exit = [&](bool rest_mode, const char *source) {
        exit_prompt = false;
        bool sent = false;
        if (rest_mode && lan_streaming) sent = lan_stream->request_rest_mode();
        cloudplay::app_log_text("lan", "exit_choice",
                                std::string(" choice=") + (rest_mode ? "rest_mode" : "keep_on") +
                                    " source=" + source + " sent=" + (sent ? "1" : "0"));
        const std::string name = lan_stream_name;
        // Its teardown talks to PSN; the main loop finishes once it is inactive.
        if (lan_streaming && lan_stream->request_internet_stop())
            (void)lan_stream->show_exit_prompt("Closing the PSN session");
        else
            stop_native_stream();
        if (rest_mode) show_toast(sent ? name + " is going to Rest Mode" :
                                         "Could not put " + name + " into Rest Mode");
    };
    auto begin_stream_exit = [&]() {
        if (!lan_streaming) {
            stop_native_stream();
            return;
        }
        if (lan_stream->internet_stop_pending()) return;
        switch (lan_settings.exit_action) {
        case lanplay::LanExitAction::RestMode: finish_stream_exit(true, "setting"); return;
        case lanplay::LanExitAction::KeepOn: finish_stream_exit(false, "setting"); return;
        case lanplay::LanExitAction::Ask: break;
        }
        const std::string name = lan_stream_name.size() > 14 ? lan_stream_name.substr(0, 14)
                                                             : lan_stream_name;
        // The loading screen shows one short line (at most 64 characters).
        if (lan_stream->show_exit_prompt("Put " + name +
                                         " into Rest Mode? X yes, O keep on (Settings)")) {
            exit_prompt = true;
        } else {
            finish_stream_exit(false, "prompt_failed");
        }
    };
    auto active_stream_send_pad = [&](const radio_input_pad_state_t &pad) {
#if LANPLAY_ENABLE_CLOUD
        if (!lan_streaming) {
            stream->send_pad(pad);
            return;
        }
#endif
        lan_stream->send_pad(pad);
    };
    auto active_stream_running = [&]() {
#if LANPLAY_ENABLE_CLOUD
        if (!lan_streaming) return stream->active();
#endif
        return lan_stream->active();
    };
    // Discovery's view of console `index`: its badge and whether it was found
    // at its remote address.
    auto live_of = [&](size_t index) {
        const auto &statuses = discovery_snapshot.hosts;
        if (index >= statuses.size() || index >= lan_hosts.hosts.size() ||
            statuses[index].mac != lan_hosts.hosts[index].mac)
            return lanplay::ConsoleLive{};
        return lanplay::ConsoleLive{statuses[index].presence, statuses[index].remote};
    };
    auto presence_of = [&](size_t index) { return live_of(index).presence; };
    // Triangle (play = false) or Cross on a sleeping console (play = true).
    auto wake_console = [&](size_t index, bool play) {
        if (index >= lan_hosts.hosts.size()) return false;
        const lanplay::LanHost &host = lan_hosts.hosts[index];
        if (lanplay::is_self_address(host.host, local_ip)) {
            show_toast(lanplay::kSelfHostMessage);
            cloudplay::app_log("lan", "self_host_refused", 3);
            return false;
        }
        const std::string name = lanplay::console_title(host);
        const lanplay::HostPresence presence = presence_of(index);
        if (!play && presence != lanplay::HostPresence::Standby) {
            lan_status = presence == lanplay::HostPresence::Ready ? name + " is already on" :
                         presence == lanplay::HostPresence::Waking ? name + " is waking up" :
                         presence == lanplay::HostPresence::Offline ?
                             (host.remote_host.empty()
                                  ? name + " is offline. Turn it on or check its network."
                                  : name + " does not answer here or at its remote address.") :
                             "Still looking for " + name + " on the network";
            return false;
        }
        const bool already_waking = presence == lanplay::HostPresence::Waking;
        if (!already_waking && !discovery.wake(index)) {
            lan_status = "Could not send the wake request to " + name;
            return false;
        }
        wake_request.active = true;
        wake_request.play = play || (already_waking && wake_request.play);
        wake_request.mac = host.mac;
        wake_request.name = name;
        if (!already_waking) wake_request.deadline_ms = SDL_GetTicks64() + wake_play_timeout_ms;
        lan_status = wake_request.play ?
            "Waking " + name + "\xE2\x80\xA6 the stream starts when it is ready" :
            "Waking " + name + "\xE2\x80\xA6";
        return true;
    };
    // Cross on a card or in the details sheet: the LAN when discovery found
    // the console here, else its remote address, else PSN when signed in
    // (choose_console_action). A console in Rest Mode is woken first, the same
    // way. PSN asks first ("Play over PSN").
    auto activate_console = [&](size_t index) {
        if (index >= lan_hosts.hosts.size()) return false;
        const lanplay::ConsoleAction action = lanplay::choose_console_action(
            lan_hosts.hosts[index], live_of(index), psn_tokens->ready());
        if (action.wake_first) return wake_console(index, true);
        if (action.route == lanplay::ConsoleRoute::Psn &&
            internet_play.offer(lan_hosts.hosts[index], presence_of(index)))
            return true;
        // Not heard from yet, or Offline without a remote address: try the
        // LAN anyway, discovery may not see it (A3).
        return start_lan_stream(index, action.route == lanplay::ConsoleRoute::Remote);
    };
    // Triangle (LAN IP) or Square (remote address) in the details sheet.
    auto edit_console_address = [&](size_t index, bool remote) {
        if (index >= lan_hosts.hosts.size() || ip_edit.open) return;
        if (!ime_ready) {
            lan_status = "The on-screen keyboard is not available";
            return;
        }
        const lanplay::LanHost &host = lan_hosts.hosts[index];
        ip_edit = IpEdit{};
        ip_edit.remote = remote;
        ip_edit.mac = host.mac;
        ip_edit.open = remote ? radio_ime_request(host.remote_host.c_str(),
                                                  "Remote address (public IP or DDNS name)",
                                                  "home.example.net - empty removes it", ip_entered,
                                                  &ip_edit)
                              : radio_ime_request(host.host.c_str(), "Console IP address",
                                                  "192.168.1.50", ip_entered, &ip_edit);
        if (!ip_edit.open) lan_status = "Could not open the on-screen keyboard";
    };
    auto remove_console = [&](size_t index) {
        if (index >= lan_hosts.hosts.size()) return;
        const std::string name = lanplay::console_title(lan_hosts.hosts[index]);
        const lanplay::RemoveResult removed =
            lanplay::remove_host_by_mac(lan_hosts.hosts, lan_hosts.hosts[index].mac);
        const bool saved = removed.removed && lanplay::save_lan_hosts(removed.hosts);
        cloudplay::app_log("lan", "host_removed", saved ? 1 : 0);
        if (!saved) {
            lan_status = "Could not remove " + name;
            return;
        }
        consoles.details_open = false;
        apply_hosts(removed.hosts);
        show_toast("Console removed: " + name);
    };
    auto handle_add_console_key = [&](radio_input_key_t key) {
        const uint64_t at = SDL_GetTicks64();
        switch (key) {
        case RADIO_INPUT_UP: add_console.handle(lanplay::AddKey::Up, at); break;
        case RADIO_INPUT_DOWN: add_console.handle(lanplay::AddKey::Down, at); break;
        case RADIO_INPUT_LEFT: add_console.handle(lanplay::AddKey::Left, at); break;
        case RADIO_INPUT_RIGHT: add_console.handle(lanplay::AddKey::Right, at); break;
        case RADIO_INPUT_CROSS: add_console.handle(lanplay::AddKey::Cross, at); break;
        case RADIO_INPUT_SQUARE: add_console.handle(lanplay::AddKey::Square, at); break;
        case RADIO_INPUT_CIRCLE: add_console.handle(lanplay::AddKey::Circle, at); break;
        default: break;
        }
    };
    auto handle_consoles_key = [&](radio_input_key_t key) {
        if (internet_play.dialog_open()) {
            if (key == RADIO_INPUT_CROSS || key == RADIO_INPUT_CIRCLE)
                internet_play.press(key == RADIO_INPUT_CROSS);
            return;
        }
        if (dialog.open) {
            if (key == RADIO_INPUT_CROSS || key == RADIO_INPUT_CIRCLE || key == RADIO_INPUT_OPTIONS)
                dialog.open = false;
            return;
        }
        if (add_console.is_open()) {
            handle_add_console_key(key);
            return;
        }
        if (key == RADIO_INPUT_OPTIONS && !consoles.details_open && !remove_confirm) {
            show_help();
            return;
        }
        if (remove_confirm) {
            if (key == RADIO_INPUT_CROSS) {
                remove_confirm = false;
                remove_console(consoles.selected);
            } else if (key == RADIO_INPUT_CIRCLE) {
                remove_confirm = false;
            }
            return;
        }
        if (key == RADIO_INPUT_OPTIONS && consoles.details_open &&
            consoles.selected < lan_hosts.hosts.size()) {
            remove_confirm = true;
            return;
        }
        lanplay::ConsoleKey console_key = lanplay::ConsoleKey::Circle;
        switch (key) {
        case RADIO_INPUT_LEFT: console_key = lanplay::ConsoleKey::Left; break;
        case RADIO_INPUT_RIGHT: console_key = lanplay::ConsoleKey::Right; break;
        case RADIO_INPUT_UP: console_key = lanplay::ConsoleKey::Up; break;
        case RADIO_INPUT_DOWN: console_key = lanplay::ConsoleKey::Down; break;
        case RADIO_INPUT_CROSS: console_key = lanplay::ConsoleKey::Cross; break;
        case RADIO_INPUT_SQUARE: console_key = lanplay::ConsoleKey::Square; break;
        case RADIO_INPUT_CIRCLE: console_key = lanplay::ConsoleKey::Circle; break;
        case RADIO_INPUT_TRIANGLE:
            if (consoles.details_open) edit_console_address(consoles.selected, false);
            else (void)wake_console(consoles.selected, false);
            return;
        default: return;
        }
        if (console_key == lanplay::ConsoleKey::Circle && !consoles.details_open &&
            wake_request.active) {
            wake_request.active = false;
            lan_status = "Wake and play canceled";
            return;
        }
        const lanplay::ConsoleInput result =
            lanplay::apply_consoles_page_key(consoles, lan_hosts.hosts.size(), console_key);
        consoles = result.focus;
        if (result.add) {
            wake_request.play = false;  // no stream may start under the sheet
            add_console.open(SDL_GetTicks64());
        }
        if (result.edit_remote) edit_console_address(consoles.selected, true);
        if (result.stream) (void)activate_console(consoles.selected);
    };
#endif
#if LANPLAY_ENABLE_CLOUD
    auto catalog_input_enabled = [&]() {
#if CLOUDPLAY_PS5
        return cloud_access_state(settings) != CloudAccessState::Missing &&
            !pending_catalog_refresh &&
            !online_catalog.busy() && !catalog.games.empty();
#else
        return !catalog.games.empty();
#endif
    };
    auto catalog_tab_enabled = [&]() {
        return cloud_access_state(settings) != CloudAccessState::Missing;
    };
#endif
    auto page_enabled = [&](View page) {
#if LANPLAY_ENABLE_CLOUD
        if (page == View::Catalog) return catalog_tab_enabled();
#endif
        return page != View::Stream;
    };
    auto consoles_modal = [&]() {
#if CLOUDPLAY_PS5
        if (view == View::Consoles && internet_play.dialog_open()) return true;
        if (view == View::Settings && psn_qr_open) return true;
#endif
        return view == View::Consoles && (consoles.details_open || remove_confirm || dialog.open ||
                                           add_console.is_open());
    };
    auto navigate_page = [&](int direction) {
        const auto count = static_cast<std::ptrdiff_t>(std::size(pages));
        std::ptrdiff_t index = std::find(std::begin(pages), std::end(pages), view) -
                               std::begin(pages);
        if (index >= count) return;
        for (index += direction; index >= 0 && index < count; index += direction) {
            if (page_enabled(pages[index])) {
                view = pages[index];
                return;
            }
        }
    };
#if CLOUDPLAY_PS5
    auto present = [&](CloudUiModel model) {
        model.app_title = lanplay::kAppName;
        model.footer = lanplay::kFooter;
        for (const View page : pages) {
            if (page == view) model.active_tab = static_cast<int>(model.tabs.size());
            model.tabs.push_back(CloudUiTab{page_label(page), page_enabled(page)});
        }
        cloud_ui.present(model);
    };
#endif
    while (running) {
        SDL_Event event{};
        while (
#if CLOUDPLAY_PS5
               view != View::Stream &&
#endif
               SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) running = false;
            if (event.type == SDL_KEYDOWN) {
                const auto key = event.key.keysym.sym;
                if (key == SDLK_ESCAPE) {
                    if (view == View::Stream) {
#if CLOUDPLAY_PS5
                        stop_native_stream();
#endif
                    }
                    else if (consoles_modal())
                        consoles.details_open = false;
#if LANPLAY_ENABLE_CLOUD
                    else if (view == View::Catalog && catalog.choosing_variant)
                        catalog.choosing_variant = false;
                    else if (view == View::Catalog && catalog.showing_purchase)
                        catalog.showing_purchase = false;
                    else if (view == View::Catalog && catalog.focus == 5)
                        catalog.focus = 0;
                    else if (view == View::Catalog)
                        reset_focused_catalog_filter(catalog);
#endif
                    else if (view != View::Consoles)
                        navigate_page(-1);
                }
                if (key == SDLK_PAGEUP && !consoles_modal())
                    navigate_page(-1);
                if (key == SDLK_PAGEDOWN && !consoles_modal())
                    navigate_page(1);
                if (view == View::Settings) {
                    if (key == SDLK_UP)
                        focused = (focused + settings_row_count - 1) % settings_row_count;
                    if (key == SDLK_DOWN)
                        focused = (focused + 1) % settings_row_count;
                    if (key == SDLK_LEFT || key == SDLK_RIGHT) {
                        const int direction = key == SDLK_LEFT ? -1 : 1;
                        const SettingRow row = setting_rows[focused];
#if CLOUDPLAY_PS5
                        if (row == SettingRow::PsnPlay || row == SettingRow::PsnSignin) {
                            psn_setting(row, false);
                        } else if (row == SettingRow::TriggerTest) {
                            apply_trigger_test(direction);
                        } else
#endif
                        {
                            change_setting(row, direction);
                        }
                    }
                }
#if CLOUDPLAY_PS5
                else if (view == View::Consoles) {
                    if (key == SDLK_LEFT) handle_consoles_key(RADIO_INPUT_LEFT);
                    else if (key == SDLK_RIGHT) handle_consoles_key(RADIO_INPUT_RIGHT);
                    else if (key == SDLK_UP) handle_consoles_key(RADIO_INPUT_UP);
                    else if (key == SDLK_DOWN) handle_consoles_key(RADIO_INPUT_DOWN);
                    else if (key == SDLK_RETURN) handle_consoles_key(RADIO_INPUT_CROSS);
                    else if (key == SDLK_TAB) handle_consoles_key(RADIO_INPUT_SQUARE);
                }
#endif
#if LANPLAY_ENABLE_CLOUD
#if CLOUDPLAY_PS5
                else if (view == View::Resolves) {
                    const size_t count = psn_resolve_rules().size();
                    if (key == SDLK_UP && resolve_scroll > 0) --resolve_scroll;
                    if (key == SDLK_DOWN && resolve_scroll + 5 < count) ++resolve_scroll;
                }
#endif
                else if (view == View::Catalog) {
                    const bool enabled = catalog_input_enabled();
                    if (enabled && key == SDLK_LEFT) move_catalog(catalog, -1);
                    if (enabled && key == SDLK_RIGHT) move_catalog(catalog, 1);
                    if (enabled && key == SDLK_UP)
                        move_catalog(catalog, -static_cast<int>(catalog_columns));
                    if (enabled && key == SDLK_DOWN)
                        move_catalog(catalog, static_cast<int>(catalog_columns));
                    if (enabled && key == SDLK_RETURN && !cloud_access_ready(settings)) {
                        catalog.status = server.status();
                        debug_event("stream_blocked_settings_missing");
                    } else if (enabled && key == SDLK_RETURN && activate_catalog(catalog
#if CLOUDPLAY_PS5
                            , server.credentials().npsso
#endif
                            )) {
#if CLOUDPLAY_PS5
                        (void)start_native_stream();
#endif
                    }
                    if (enabled && key == SDLK_BACKSPACE && catalog.focus == 0 &&
                        !catalog.search.empty()) {
                        catalog.search.pop_back();
                        filter_catalog(catalog);
                    }
                }
#endif
            }
#if LANPLAY_ENABLE_CLOUD
            if (view == View::Catalog && event.type == SDL_TEXTINPUT && catalog.focus == 0 &&
                catalog_input_enabled()) {
                catalog.search += event.text.text;
                filter_catalog(catalog);
            }
#endif
        }
#if CLOUDPLAY_PS5
        if (pad_ready) {
            radio_input_poll();
            if (ime_ready) radio_ime_poll();
            const bool handling_stream_input = view == View::Stream;
            if (handling_stream_input) {
                radio_input_pad_state_t pad{};
                if (exit_prompt) {
                    // Nothing reaches the console while it waits for the answer.
                    active_stream_send_pad(radio_input_pad_state_t{});
                } else if (radio_input_pad_state(&pad)) {
                    active_stream_send_pad(pad);
                }
                if (!exit_prompt && radio_input_pressed(RADIO_INPUT_OPTIONS) &&
                    radio_input_pressed(RADIO_INPUT_CIRCLE)) {
                    begin_stream_exit();
                    exit_prompt_armed = false;
                } else if (exit_prompt) {
                    exit_prompt_armed = true;
                }
            }
            radio_input_event_t input{};
            while (radio_input_next(&input)) {
                if (exit_prompt && exit_prompt_armed && view == View::Stream && input.pressed &&
                    (input.key == RADIO_INPUT_CROSS || input.key == RADIO_INPUT_CIRCLE)) {
                    finish_stream_exit(input.key == RADIO_INPUT_CROSS, "ask");
                    continue;
                }
                // Discard the whole input batch collected for the stream. This also
                // prevents OPTIONS from the OPTIONS + O stop chord from becoming a
                // catalog refresh after stop_native_stream() changes the view.
                if (handling_stream_input || view == View::Stream) continue;
                if (!input.pressed) continue;
#if LANPLAY_ENABLE_CLOUD
                if (input.key == RADIO_INPUT_CIRCLE) {
                    if (view == View::Catalog && catalog.choosing_variant)
                        catalog.choosing_variant = false;
                    else if (view == View::Catalog && catalog.showing_purchase)
                        catalog.showing_purchase = false;
                    else if (view == View::Catalog && catalog.focus == 5)
                        catalog.focus = 0;
                    else if (view == View::Catalog)
                        reset_focused_catalog_filter(catalog);
                }
                const bool modal = consoles_modal() || (view == View::Catalog &&
                    (catalog.choosing_variant || catalog.showing_purchase));
#else
                const bool modal = consoles_modal();
#endif
                if (view == View::Consoles) {
                    handle_consoles_key(input.key);
                    if (view == View::Stream) continue; // Cross started a stream
                }
                if (input.key == RADIO_INPUT_L1 && !modal)
                    navigate_page(-1);
                if (input.key == RADIO_INPUT_R1 && !modal)
                    navigate_page(1);
                if (view == View::Settings && psn_qr_open) {
                    if (input.key == RADIO_INPUT_CROSS || input.key == RADIO_INPUT_CIRCLE ||
                        input.key == RADIO_INPUT_OPTIONS)
                        psn_qr_open = false;
                } else if (view == View::Settings) {
                    if (input.key == RADIO_INPUT_UP)
                        focused = (focused + settings_row_count - 1) % settings_row_count;
                    if (input.key == RADIO_INPUT_DOWN)
                        focused = (focused + 1) % settings_row_count;
                    if (input.key == RADIO_INPUT_LEFT || input.key == RADIO_INPUT_RIGHT ||
                        input.key == RADIO_INPUT_CROSS) {
                        const int direction = input.key == RADIO_INPUT_LEFT ? -1 : 1;
                        const SettingRow row = setting_rows[focused];
                        if (row == SettingRow::PsnPlay || row == SettingRow::PsnSignin) {
                            psn_setting(row, input.key == RADIO_INPUT_CROSS);
                        } else if (row == SettingRow::TriggerTest) {
                            apply_trigger_test(direction);
                        } else {
                            change_setting(row, direction);
                        }
                    }
                }
#if LANPLAY_ENABLE_CLOUD
                else if (view == View::Resolves) {
                    const size_t count = psn_resolve_rules().size();
                    if (input.key == RADIO_INPUT_UP && resolve_scroll > 0) --resolve_scroll;
                    if (input.key == RADIO_INPUT_DOWN && resolve_scroll + 5 < count)
                        ++resolve_scroll;
                } else if (view == View::Catalog) {
                    const bool enabled = catalog_input_enabled();
                    if (enabled && input.key == RADIO_INPUT_LEFT) move_catalog(catalog, -1);
                    if (enabled && input.key == RADIO_INPUT_RIGHT) move_catalog(catalog, 1);
                    if (enabled && input.key == RADIO_INPUT_UP)
                        move_catalog(catalog, -static_cast<int>(catalog_columns));
                    if (enabled && input.key == RADIO_INPUT_DOWN)
                        move_catalog(catalog, static_cast<int>(catalog_columns));
                    if (enabled && input.key == RADIO_INPUT_CROSS) {
                        if (!cloud_access_ready(settings)) {
                            catalog.status = server.status();
                            debug_event("stream_blocked_settings_missing");
                        } else if (online_catalog.busy()) {
                            catalog.status = "Wait for catalog refresh to finish";
                            debug_event("stream_blocked_catalog_busy");
                        } else if (activate_catalog(catalog,
                                                    server.credentials().npsso)) {
                            (void)start_native_stream();
                        }
                    }
                    if (input.key == RADIO_INPUT_OPTIONS && !catalog.choosing_variant &&
                        !catalog.showing_purchase &&
                        !pending_catalog_refresh && !online_catalog.busy()) {
                        if (!cloud_access_ready(settings)) {
                            pending_catalog_refresh = false;
                            catalog.status = server.status();
                            debug_event("catalog_refresh_blocked_settings_missing");
                        } else {
                            pending_catalog_refresh = true;
                            debug_event("catalog_refresh_requested");
                            catalog.status = "Refreshing catalog via HTTPS";
                        }
                    }
                }
#endif
            }
#if LANPLAY_ENABLE_CLOUD
            const int held_catalog_direction =
                radio_input_pressed(RADIO_INPUT_DOWN) ? 1 :
                radio_input_pressed(RADIO_INPUT_UP) ? -1 : 0;
            const bool repeat_catalog_navigation = !handling_stream_input &&
                view == View::Catalog &&
                catalog.focus == 5 && !catalog.choosing_variant && !catalog.showing_purchase &&
                catalog_input_enabled() &&
                held_catalog_direction != 0;
            const uint64_t repeat_now = SDL_GetTicks64();
            if (!repeat_catalog_navigation) {
                catalog_repeat_direction = 0;
                catalog_repeat_at = 0;
            } else if (catalog_repeat_direction != held_catalog_direction) {
                catalog_repeat_direction = held_catalog_direction;
                catalog_repeat_at = repeat_now + catalog_repeat_delay_ms;
            } else if (repeat_now >= catalog_repeat_at) {
                move_catalog(catalog, catalog_repeat_direction *
                             static_cast<int>(catalog_columns));
                catalog_repeat_at = repeat_now + catalog_repeat_interval_ms;
            }
#endif
        }
#endif
#if CLOUDPLAY_PS5 && LANPLAY_ENABLE_CLOUD
        if (!catalog_opened_once) {
            catalog_opened_once = true;
            if (cloud_access_state(settings) == CloudAccessState::Missing) {
                pending_catalog_refresh = false;
                catalog.status = server.status();
                debug_event("catalog_auto_blocked_settings_missing");
            } else if (catalog.games.empty()) {
                pending_catalog_refresh = true;
                catalog.status = "Loading Cloud Play catalog via HTTPS";
                debug_event("catalog_auto_requested");
            } else {
                debug_event("catalog_cache_ready", static_cast<int>(catalog.games.size()));
            }
        }
#endif
#if LANPLAY_ENABLE_CLOUD
        server.poll();
#if CLOUDPLAY_PS5
        if (loaded_settings_generation != server.settings_generation()) {
            loaded_settings_generation = server.settings_generation();
            const CloudAccessState current_access_state = cloud_access_state(settings);
            const bool access_became_available =
                observed_access_state == CloudAccessState::Missing &&
                current_access_state != CloudAccessState::Missing;
            observed_access_state = current_access_state;
            psn_set_resolve_rules(settings.dns_resolves);
            resolve_scroll = 0;
            catalog.status.clear();
            debug_event("settings_post_applied",
                        static_cast<int>(settings.dns_resolves.size()));
            if (access_became_available && view != View::Stream) {
                view = View::Catalog;
                debug_event("catalog_opened_after_setup");
            }
            if (access_became_available || catalog.games.empty()) {
                pending_catalog_refresh = true;
                catalog.status = "Loading Cloud Play catalog via HTTPS";
                debug_event("catalog_auto_after_settings_post");
            }
        }
#endif
#endif
#if CLOUDPLAY_PS5
        if (lan_streaming) lan_stream->poll();
        if (view == View::Stream && !active_stream_running()) {
            stop_native_stream();
        }
#if LANPLAY_ENABLE_CLOUD
        std::string datacenter_service, datacenter_json;
        if (stream->take_datacenters(datacenter_service, datacenter_json)) {
            ServiceSettings &service = datacenter_service == "pscloud" ?
                settings.ps5_cloud : settings.ps_now;
            service.datacenters_json = datacenter_json;
            debug_event("datacenters_saved", settings_store.save(settings));
        }
        online_catalog.poll();
        cover_downloader->poll();
        if (pending_catalog_refresh && !online_catalog.busy()) {
            pending_catalog_refresh = false;
            if (!streaming_backend_ready) {
                catalog.status = "Streaming backend initialization failed";
                debug_event("catalog_refresh_skipped", 1);
            } else if (!cloud_access_ready(settings)) {
                catalog.status = server.status();
                debug_event("catalog_refresh_skipped", 2);
            } else {
                debug_event("catalog_refresh_launch");
                const bool started = online_catalog.refresh(server.credentials().npsso,
                    settings.selected().game_language.empty() ? "en-US" :
                        settings.selected().game_language);
                debug_event("catalog_refresh_started", started);
            }
        }
        if (last_online_status != online_catalog.status()) {
            last_online_status = online_catalog.status();
            if (!last_online_status.empty()) catalog.status = last_online_status;
            debug_event("catalog_status_changed", online_catalog.generation());
        }
        if (loaded_online_catalog_generation != online_catalog.generation()) {
            loaded_online_catalog_generation = online_catalog.generation();
            debug_event("catalog_reload", catalog_store.load(catalog.games, &catalog.context));
            if (default_catalog_mode_pending && !catalog.games.empty()) {
                catalog.category = has_recent_games(catalog) ? 0 : 1;
                default_catalog_mode_pending = false;
            }
            filter_catalog(catalog);
            cover_downloader->reset();
        }
        if (view == View::Catalog)
            cover_downloader->schedule(catalog.games, catalog.visible, catalog.selected);
#endif
#endif
        const uint64_t now = SDL_GetTicks64();
#if CLOUDPLAY_PS5
#if !LANPLAY_ENABLE_CLOUD
        server.poll();
#endif
        if (std::optional<lanplay::LanHost> added = regist.poll()) {
            const lanplay::MergeResult merge = lanplay::merge_hosts_by_mac(lan_hosts.hosts, {*added});
            const bool saved = merge.ok && lanplay::save_lan_hosts(merge.hosts);
            cloudplay::app_log("lan", "hosts_saved", saved ? 1 : 0);
            regist.report_saved(saved, merge.updated > 0);
            if (saved) {
                apply_hosts(merge.hosts);
                show_toast("Console added: " + lanplay::console_title(*added));
            }
            added->regist_key.fill(0);
            added->morning.fill(0);
        }
        if (std::optional<lanplay::InternetReady> ready = internet_play.poll()) {
            const auto entry = std::find_if(
                lan_hosts.hosts.begin(), lan_hosts.hosts.end(),
                [&](const lanplay::LanHost &host) { return host.mac == ready->mac; });
            if (view != View::Consoles || entry == lan_hosts.hosts.end() ||
                !start_lan_stream(static_cast<size_t>(entry - lan_hosts.hosts.begin()), false,
                                  ready->link))
                internet_play.discard(std::move(ready->link));
        }
        if (const bool psn_signed_in = psn_tokens->ready(); psn_signed_in != psn_was_signed_in) {
            psn_was_signed_in = psn_signed_in;
            if (psn_signed_in) {
                psn_qr_open = false;
                show_toast("Signed in to PSN");
            }
        }
        if (view != View::Settings) psn_qr_open = false;
        if (view != View::Consoles) add_console.close();
        add_console.poll(now);
        if (!toast.empty() && now >= toast_until) toast.clear();
        if (lan_settings_dirty && view != View::Settings) {
            lan_settings_dirty = false;
            cloudplay::app_log("lan", "lan_settings_saved",
                               lanplay::save_lan_settings(lan_settings) ? 1 : 0);
        }
        if (view != View::Consoles) remove_confirm = false;
        // Discovery follows the Consoles page; a pending wake ends with it.
        const bool discovery_wanted = view == View::Consoles;
        if (discovery_ready && discovery_wanted != discovery_active) {
            discovery_active = discovery_wanted;
            if (discovery_wanted) {
                discovery.resume();
            } else {
                discovery.pause();
                if (wake_request.active && wake_request.play) lan_status.clear();
                wake_request.active = false;
            }
        }
        if (discovery_wanted) {
            discovery_snapshot = discovery.snapshot();
            // IP healing: the engine rewrote lan_hosts.json; follow it in memory.
            if (discovery_snapshot.revision != synced_revision) {
                synced_revision = discovery_snapshot.revision;
                for (const lanplay::HostStatus &status : discovery_snapshot.hosts) {
                    if (status.index >= lan_hosts.hosts.size()) continue;
                    lanplay::LanHost &host = lan_hosts.hosts[status.index];
                    if (host.mac != status.mac || status.host.empty() || host.host == status.host)
                        continue;
                    host.host = status.host;
                    cloudplay::app_log("lan", "host_address_reloaded",
                                       static_cast<int>(status.index));
                }
            }
        }
        if (wake_request.active) {
            const lanplay::HostStatus *status = nullptr;
            for (const lanplay::HostStatus &candidate : discovery_snapshot.hosts)
                if (candidate.mac == wake_request.mac &&
                    candidate.index < lan_hosts.hosts.size() &&
                    lan_hosts.hosts[candidate.index].mac == candidate.mac)
                    status = &candidate;
            const bool ready = status && (status->wake == lanplay::WakeResult::Succeeded ||
                                          status->presence == lanplay::HostPresence::Ready);
            if (!status) {
                wake_request.active = false;
            } else if (ready) {
                wake_request.active = false;
                if (wake_request.play) {
                    // Streams the way it answered Ready: LAN or remote address.
                    const bool remote =
                        lanplay::choose_console_action(lan_hosts.hosts[status->index],
                                                       {status->presence, status->remote})
                            .route == lanplay::ConsoleRoute::Remote;
                    if (remote)
                        cloudplay::app_log_text("lan", "wake_and_play_ready", " remote=1");
                    else
                        cloudplay::app_log("lan", "wake_and_play_ready");
                    (void)start_lan_stream(status->index, remote);
                } else {
                    lan_status = wake_request.name + " is on. Press X to stream.";
                }
            } else if (status->wake == lanplay::WakeResult::TimedOut ||
                       status->wake == lanplay::WakeResult::Failed || now >= wake_request.deadline_ms) {
                wake_request.active = false;
                cloudplay::app_log("lan", "wake_and_play_failed",
                                   status->wake == lanplay::WakeResult::Failed ? 2 : 1);
                lan_status = status->wake == lanplay::WakeResult::Failed ?
                    "Could not wake " + wake_request.name + ". Check that it is still registered." :
                    wake_request.name + " did not wake up. Enable \"Turn on PS5 from network\" in its "
                                        "Rest Mode settings.";
            }
        }
        if (ip_edit.open && ip_edit.answered && ip_edit.remote) {
            ip_edit.open = false;
            // Blank clears it. Never logged: only whether one is set.
            const std::optional<std::string> remote =
                lanplay::parse_remote_address_input(ip_edit.text);
            ip_edit.text.clear();
            const auto entry = std::find_if(lan_hosts.hosts.begin(), lan_hosts.hosts.end(),
                                            [&](const lanplay::LanHost &host) {
                                                return host.mac == ip_edit.mac;
                                            });
            if (!remote) {
                lan_status = "That is not an IPv4 address or a host name like home.example.net";
            } else if (entry != lan_hosts.hosts.end()) {
                // Rewrites only "remote_host"; the keys keep their exact text.
                const lanplay::HostIpUpdate result = lanplay::update_host_remote(ip_edit.mac, *remote);
                cloudplay::app_log_text("lan", "host_remote_edited",
                                        std::string(" status=") + lanplay::host_ip_update_name(result) +
                                            " remote=" + (remote->empty() ? "0" : "1"));
                if (result == lanplay::HostIpUpdate::Updated ||
                    result == lanplay::HostIpUpdate::Unchanged) {
                    entry->remote_host = *remote;
                    discovery.set_hosts(lan_hosts.hosts);
                    lan_status = (remote->empty() ? "Remote address removed for "
                                                  : "Remote address saved for ") +
                                 lanplay::console_title(*entry);
                } else {
                    lan_status = "Could not save the remote address";
                }
            }
        } else if (ip_edit.open && ip_edit.answered) {
            ip_edit.open = false;
            const std::optional<std::string> address = lanplay::normalize_host_ipv4(ip_edit.text);
            const auto entry = std::find_if(lan_hosts.hosts.begin(), lan_hosts.hosts.end(),
                                            [&](const lanplay::LanHost &host) {
                                                return host.mac == ip_edit.mac;
                                            });
            if (!address) {
                lan_status = "That is not an IPv4 address like 192.168.1.50";
            } else if (entry != lan_hosts.hosts.end()) {
                // Rewrites only "host"; the keys keep their exact text.
                const lanplay::HostIpUpdate result = lanplay::update_host_ip(ip_edit.mac, *address);
                cloudplay::app_log_text("lan", "host_ip_edited",
                                        std::string(" status=") + lanplay::host_ip_update_name(result));
                if (result == lanplay::HostIpUpdate::Updated ||
                    result == lanplay::HostIpUpdate::Unchanged) {
                    entry->host = *address;
                    discovery.set_hosts(lan_hosts.hosts);
                    lan_status = "Address saved for " + lanplay::console_title(*entry);
                } else {
                    lan_status = "Could not save the address";
                }
            }
        } else if (ip_edit.open && !radio_ime_busy()) {
            ip_edit.open = false;  // keyboard closed without a value
        }
        // This PS5's address: for the empty-state URL and to refuse itself as a host.
        if (view != View::Stream &&
            now - local_ip_checked_at >= (local_ip.empty() ? local_ip_retry_ms : local_ip_recheck_ms)) {
            const std::string previous = local_ip;
            local_ip = lanplay::local_ipv4_address();
            local_ip_checked_at = now;
            if (local_ip != previous) {
                discovery.set_self_address(lanplay::parse_ipv4(local_ip).value_or(0));
                lanplay::psn_dns_resolver().set_self_address(
                    lanplay::parse_ipv4(local_ip).value_or(0));
            }
        }
#endif
        if (
#if CLOUDPLAY_PS5
            view != View::Stream && ui_video_active &&
#endif
            now - last_draw >= 33) {
#if CLOUDPLAY_PS5
            if (view == View::Consoles) {
                std::vector<lanplay::ConsoleLive> live;
                live.reserve(lan_hosts.hosts.size());
                for (size_t index = 0; index < lan_hosts.hosts.size(); ++index)
                    live.push_back(live_of(index));
                CloudUiModel model = consoles_ui_model(
                    lan_hosts.hosts, lan_state, consoles,
                    lanplay::consoles_empty_message(
                        local_ip, setup_http_port,
                        add_console_path[1] ? std::string(add_console_path) : std::string()),
                    live);
                model.status = lan_status;
                model.toast = toast;
                model.add_console = add_console.view();
                if (dialog.open) {
                    model.showing_dialog = true;
                    model.dialog_eyebrow = dialog.eyebrow;
                    model.dialog_title = dialog.title;
                    model.dialog_lines = dialog.lines;
                }
                if (const auto prompt = internet_play.dialog()) {
                    model.showing_dialog = true;
                    model.dialog_eyebrow = "PLAY OVER PSN (EXPERIMENTAL)";
                    model.dialog_title = prompt->title;
                    model.dialog_lines = prompt->lines;
                } else if (consoles.selected < lan_hosts.hosts.size() &&
                           !model.showing_console_details &&
                           lanplay::choose_console_action(lan_hosts.hosts[consoles.selected],
                                                          live_of(consoles.selected),
                                                          psn_tokens->ready())
                                   .route == lanplay::ConsoleRoute::Psn) {
                    model.console_stream_hint = "Play over PSN";
                    if (model.status.empty())
                        model.status = "Offline here. X plays it over PSN (experimental).";
                }
                if (remove_confirm && model.showing_console_details) {
                    model.showing_confirm = true;
                    model.confirm_title = "Remove " + model.details_title + "?";
                    model.confirm_message =
                        "Its registration keys are deleted from this PS5. Add it again with a new "
                        "PIN or a chiaki-ng import.";
                }
                present(std::move(model));
                if (!consoles_presented) {
                    consoles_presented = true;
                    cloudplay::app_log("lan", "consoles_view",
                                       static_cast<int>(lan_hosts.hosts.size()));
                }
            } else if (view == View::Settings) {
                CloudUiModel model = settings_ui_model(settings, build_defaults, lan_settings,
                                                       focused, account.status());
#if LANPLAY_ENABLE_CLOUD
                if (model.status.empty()) model.status = server.status();
#endif
                model.toast = toast;
                if (psn_qr_open) {
                    const std::string url = psn_page_url();
                    model.showing_dialog = true;
                    model.dialog_eyebrow = "PLAY OVER PSN";
                    model.dialog_title = "Sign in on your phone";
                    model.dialog_qr = url;
                    if (url.empty())
                        model.dialog_lines = {"This PS5 has no network address yet. Check its "
                                              "connection, then try again."};
                    else
                        model.dialog_lines = {
                            "On a phone on this network, scan the code or open " + url + ".",
                            "Tap Sign in with PSN, sign in on Sony's page, then paste the address "
                            "of its last page there."};
                }
                present(std::move(model));
            } else if (view == View::About) {
                present(about_ui_model());
            }
#if LANPLAY_ENABLE_CLOUD
            else if (view == View::Tokens)
                present(tokens_ui_model(server));
            else if (view == View::Resolves)
                present(resolves_ui_model(resolve_scroll));
            else if (view == View::Catalog)
                present(catalog_ui_model(
                    catalog, server, *cover_downloader,
                    pending_catalog_refresh || online_catalog.busy()));
#endif
#endif
            last_draw = now;
            if (first_frame) { debug_event("first_frame"); first_frame = false; }
        }
        SDL_Delay(2);
    }
#if LANPLAY_ENABLE_CLOUD
    server.stop();
#endif
    debug_event("shutdown");
#if CLOUDPLAY_PS5
    lan_stream->stop();
    lan_stream.reset();
    discovery.stop();
#if LANPLAY_ENABLE_CLOUD
    stream->stop();
    stream.reset();
    cover_downloader.reset();
#endif
    if (ime_ready) radio_ime_shutdown();
    if (pad_ready) radio_input_shutdown();
    cloud_ui.shutdown();
#endif
    SDL_Quit();
    return 0;
}
