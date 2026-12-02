// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace lanplay {

inline constexpr const char *kLanSettingsPath = "/download0/lan_settings.json";
inline constexpr size_t kLanSettingsMaxBytes = 16 * 1024;
inline constexpr int kLanSettingsVersion = 1;

// 1440p and 2160p are experimental: chiaki-ng offers at most 1080p for local
// Remote Play, and LanPlay has only validated 1080p on device.
enum class LanResolution : uint8_t { Res720, Res1080, Res1440, Res2160 };
enum class LanFps : uint8_t { Fps30, Fps60 };
enum class LanCodec : uint8_t { H265, H264 };
// What Options + Circle does to the console besides ending the stream.
enum class LanExitAction : uint8_t { Ask, RestMode, KeepOn };

// Bitrate choices of the settings view, in kbps (chiaki-ng's slider spans 2-100 Mbps).
inline constexpr std::array<uint32_t, 9> kLanBitratePresetsKbps = {
    5000, 10000, 15000, 20000, 30000, 40000, 50000, 75000, 100000};

// Stream preferences stored in /download0/lan_settings.json. The defaults are
// the fixed phase 01 LAN profile: 1080p, 60 fps, 15 Mbps, H.265 on PS5 hosts.
struct LanStreamSettings {
    LanResolution resolution = LanResolution::Res1080;
    LanFps fps = LanFps::Fps60;
    uint32_t bitrate_kbps = 15000;    // one of kLanBitratePresetsKbps
    LanCodec codec = LanCodec::H265;  // PS5 hosts only; PS4 hosts always get H.264
    bool hdr = false;                 // opt-in, experimental: PS5 hosts with H.265 only
    // Both still live in CloudSettings (settings.json) today. When
    // lan_settings.json is missing, seed them from there once so a user's
    // phase 01 choice is kept, and keep a single settings row for each.
    bool stats_overlay = false;       // -> LanStreamOptions::show_stream_stats
    bool touchpad_touch = false;      // -> LanStreamOptions::forward_touchpad_touch
    LanExitAction exit_action = LanExitAction::Ask;  // "on_exit": ask / rest_mode / keep_on

    bool operator==(const LanStreamSettings &) const = default;
};

// Everything ChiakiConnectInfo.video_profile needs. The same values go to
// Ps5VideoDecoder::initialize(hevc, width, height, max_fps), which must match
// the codec and size the console is asked for.
struct LanVideoProfile {
    unsigned width = 0;
    unsigned height = 0;
    unsigned max_fps = 0;
    unsigned bitrate_kbps = 0;  // -> video_profile.bitrate
    bool hevc = false;          // true: CHIAKI_CODEC_H265, false: CHIAKI_CODEC_H264
    bool hdr = false;           // with hevc: CHIAKI_CODEC_H265_HDR (Main10, PQ)

    bool operator==(const LanVideoProfile &) const = default;
};

// Pure mapping for a host with LanHost::ps5 == `ps5`. PS4 hosts get H.264 and
// at most 1080p: chiaki switches a PS4 session to H.264 only after the decoder
// is set up, and its 720p fallback for a base PS4 triggers only at 1080p.
// Invalid enum or bitrate values map to their defaults. A base PS4 asked for
// 1080p is moved by chiaki to its 720p preset (10 Mbps) during ctrl setup, so
// the logged profile is then the request, not what the console streams.
LanVideoProfile lan_video_profile(const LanStreamSettings &settings, bool ps5);

// The profile to try after the decoder, the display or the console refused
// `profile`: first without HDR at the same size, then at 1080p. nullopt when
// nothing is left to give up.
std::optional<LanVideoProfile> lan_video_fallback(const LanVideoProfile &profile);

// " width=1920 height=1080 fps=60 kbps=15000 codec=hevc" for app_log_text;
// " hdr=1" follows only when HDR is requested.
std::string lan_video_profile_log_detail(const LanVideoProfile &profile);

// Rows of the stream settings view, in display order.
enum class LanSettingField : uint8_t {
    Resolution,
    Fps,
    Bitrate,
    Codec,
    Hdr,
    StatsOverlay,
    TouchpadTouch,
    OnExit,
};
inline constexpr std::array<LanSettingField, 8> kLanSettingFields = {
    LanSettingField::Resolution,   LanSettingField::Fps,           LanSettingField::Bitrate,
    LanSettingField::Codec,        LanSettingField::Hdr,           LanSettingField::StatsOverlay,
    LanSettingField::TouchpadTouch, LanSettingField::OnExit};

// Returns a copy of `settings` with `field` moved one choice forward
// (direction > 0) or back (direction < 0), wrapping around. Booleans toggle.
// direction == 0 returns an unchanged copy.
LanStreamSettings lan_settings_step(const LanStreamSettings &settings, LanSettingField field,
                                    int direction);

// Display text: "Resolution", and "1440p · experimental", "60 fps", "15 Mbps",
// "H.265", "Off", "Off · only while pressed".
const char *lan_setting_label(LanSettingField field);
std::string lan_setting_value_text(const LanStreamSettings &settings, LanSettingField field);
bool lan_resolution_experimental(LanResolution resolution);

// True if every field holds a defined choice (bitrate: one of the presets).
bool lan_settings_valid(const LanStreamSettings &settings);

struct LanSettingsResult {
    LanStreamSettings settings;  // always usable: defaults for anything missing or invalid
    // "" on success, else "missing" (no file, unreadable, or larger than
    // kLanSettingsMaxBytes), "invalid_json" or "unsupported_version"; all of
    // them leave `settings` at the defaults. The next save then rewrites the
    // file as version 1, so a newer file is lost after a downgrade.
    std::string error;
    size_t fallbacks = 0;  // keys present with an invalid value, reset to their default
};

// Unknown keys are ignored. A missing "version" is read as version 1.
LanSettingsResult parse_lan_settings(std::string_view json_text);
LanSettingsResult load_lan_settings(const std::string &path = kLanSettingsPath);
// Invalid values are written as their defaults.
std::string serialize_lan_settings(const LanStreamSettings &settings);
// Synchronous atomic write through storage_write_atomic (a few hundred
// bytes), like CloudSettingsStore::save. Save when the user leaves the view
// or confirms, not on every D-pad step. Returns false without touching the
// file when `settings` is not valid.
bool save_lan_settings(const LanStreamSettings &settings,
                       const std::string &path = kLanSettingsPath);

} // namespace lanplay
