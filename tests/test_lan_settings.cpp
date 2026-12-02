// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_settings.hpp"

#include <unistd.h>

#include <cassert>
#include <string>

using namespace lanplay;

namespace {

LanStreamSettings custom_settings() {
    LanStreamSettings settings;
    settings.resolution = LanResolution::Res720;
    settings.fps = LanFps::Fps30;
    settings.bitrate_kbps = 5000;
    settings.codec = LanCodec::H264;
    settings.stats_overlay = true;
    settings.touchpad_touch = true;
    return settings;
}

std::string temp_path(const char *name) {
    return "/tmp/lanplay_test_" + std::to_string(getpid()) + "_" + name;
}

void defaults_match_phase01_profile() {
    const LanStreamSettings defaults;
    assert(defaults.resolution == LanResolution::Res1080);
    assert(defaults.fps == LanFps::Fps60);
    assert(defaults.bitrate_kbps == 15000);
    assert(defaults.codec == LanCodec::H265);
    assert(!defaults.stats_overlay);
    assert(!defaults.touchpad_touch);
    assert(lan_settings_valid(defaults));
    // src/lan_stream_client.cpp: kWidth/kHeight/kFps/kBitrateKbps, codec by host.ps5.
    assert((lan_video_profile(defaults, true) == LanVideoProfile{1920, 1080, 60, 15000, true}));
    assert((lan_video_profile(defaults, false) == LanVideoProfile{1920, 1080, 60, 15000, false}));
}

void video_profile_mapping() {
    assert((lan_video_profile(custom_settings(), true) == LanVideoProfile{1280, 720, 30, 5000, false}));
    LanStreamSettings settings;
    settings.resolution = LanResolution::Res1440;
    assert((lan_video_profile(settings, true) == LanVideoProfile{2560, 1440, 60, 15000, true}));
    settings.resolution = LanResolution::Res2160;
    settings.bitrate_kbps = 100000;
    assert((lan_video_profile(settings, true) == LanVideoProfile{3840, 2160, 60, 100000, true}));
    // PS4: H.264 only and at most 1080p.
    assert((lan_video_profile(settings, false) == LanVideoProfile{1920, 1080, 60, 100000, false}));
    settings.resolution = LanResolution::Res720;
    assert((lan_video_profile(settings, false) == LanVideoProfile{1280, 720, 60, 100000, false}));
    // Out-of-range values map to the defaults instead of an empty profile.
    LanStreamSettings broken;
    broken.resolution = static_cast<LanResolution>(9);
    broken.fps = static_cast<LanFps>(7);
    broken.bitrate_kbps = 12345;
    broken.codec = static_cast<LanCodec>(5);
    assert(!lan_settings_valid(broken));
    assert((lan_video_profile(broken, true) == LanVideoProfile{1920, 1080, 60, 15000, true}));
}

void hdr_setting() {
    const LanStreamSettings defaults;
    assert(!defaults.hdr);  // opt-in
    assert(std::string(lan_setting_label(LanSettingField::Hdr)) == "HDR (experimental)");
    assert(lan_setting_value_text(defaults, LanSettingField::Hdr) == "Off");
    const LanStreamSettings on = lan_settings_step(defaults, LanSettingField::Hdr, 1);
    assert(on.hdr && lan_settings_valid(on));
    assert(!lan_settings_step(on, LanSettingField::Hdr, -1).hdr);
    assert(lan_setting_value_text(on, LanSettingField::Hdr) == "On · needs an HDR TV");
    // PS5 hosts with H.265 only.
    assert((lan_video_profile(on, true) == LanVideoProfile{1920, 1080, 60, 15000, true, true}));
    assert((lan_video_profile(on, false) == LanVideoProfile{1920, 1080, 60, 15000, false, false}));
    LanStreamSettings h264 = on;
    h264.codec = LanCodec::H264;
    assert(!lan_video_profile(h264, true).hdr);
    assert(lan_setting_value_text(h264, LanSettingField::Hdr) == "On · needs H.265");
    // Saved and read back.
    const std::string text = serialize_lan_settings(on);
    assert(text.find(R"("hdr": true)") != std::string::npos);
    assert(parse_lan_settings(text).settings == on);
    assert(!parse_lan_settings(R"({"version":1})").settings.hdr);
    const auto bad = parse_lan_settings(R"({"version":1,"hdr":"on"})");
    assert(!bad.settings.hdr && bad.fallbacks == 1);
    assert(lan_video_profile_log_detail(lan_video_profile(on, true)) ==
           " width=1920 height=1080 fps=60 kbps=15000 codec=hevc hdr=1");
}

void video_fallback_chain() {
    // HDR goes first, at the same size; then the resolution; then nothing.
    const LanVideoProfile hdr4k{3840, 2160, 60, 50000, true, true};
    const auto sdr4k = lan_video_fallback(hdr4k);
    assert(sdr4k && (*sdr4k == LanVideoProfile{3840, 2160, 60, 50000, true, false}));
    const auto sdr1080 = lan_video_fallback(*sdr4k);
    assert(sdr1080 && (*sdr1080 == LanVideoProfile{1920, 1080, 60, 50000, true, false}));
    assert(!lan_video_fallback(*sdr1080));
    const auto from1080 = lan_video_fallback(LanVideoProfile{1920, 1080, 60, 15000, true, true});
    assert(from1080 && !from1080->hdr && from1080->hevc && !lan_video_fallback(*from1080));
    assert(!lan_video_fallback(LanVideoProfile{1280, 720, 30, 5000, false}));
}

void log_detail() {
    assert(lan_video_profile_log_detail(LanVideoProfile{1920, 1080, 60, 15000, true}) ==
           " width=1920 height=1080 fps=60 kbps=15000 codec=hevc");
    assert(lan_video_profile_log_detail(LanVideoProfile{1280, 720, 30, 5000, false}) ==
           " width=1280 height=720 fps=30 kbps=5000 codec=h264");
}

void json_round_trip() {
    const LanStreamSettings settings = custom_settings();
    const std::string text = serialize_lan_settings(settings);
    assert(text.find("\"version\": 1") != std::string::npos);
    const LanSettingsResult parsed = parse_lan_settings(text);
    assert(parsed.error.empty() && parsed.fallbacks == 0);
    assert(parsed.settings == settings);
    const LanSettingsResult defaults = parse_lan_settings(serialize_lan_settings({}));
    assert(defaults.error.empty() && defaults.settings == LanStreamSettings{});
}

void missing_keys_use_defaults() {
    const LanSettingsResult empty = parse_lan_settings("{}");
    assert(empty.error.empty() && empty.fallbacks == 0 && empty.settings == LanStreamSettings{});
    const LanSettingsResult partial = parse_lan_settings(
        R"({"version":1,"resolution":"720p","touchpad_touch":true,"future_key":[1,2]})");
    assert(partial.error.empty() && partial.fallbacks == 0);
    assert(partial.settings.resolution == LanResolution::Res720);
    assert(partial.settings.touchpad_touch);
    assert(partial.settings.fps == LanFps::Fps60 && partial.settings.bitrate_kbps == 15000);
}

void invalid_keys_fall_back() {
    const LanSettingsResult all_bad = parse_lan_settings(
        R"({"version":1,"resolution":"4k","fps":45,"bitrate_kbps":12345,"codec":"av1",)"
        R"("stats_overlay":"yes","touchpad_touch":1})");
    assert(all_bad.error.empty() && all_bad.fallbacks == 6);
    assert(all_bad.settings == LanStreamSettings{});
    const LanSettingsResult wrong_types = parse_lan_settings(
        R"({"resolution":1080,"fps":"60","bitrate_kbps":15000.5,"codec":null})");
    assert(wrong_types.fallbacks == 4 && wrong_types.settings == LanStreamSettings{});
    const LanSettingsResult mixed =
        parse_lan_settings(R"({"resolution":"2160p","fps":-60,"bitrate_kbps":40000})");
    assert(mixed.fallbacks == 1);
    assert(mixed.settings.resolution == LanResolution::Res2160);
    assert(mixed.settings.fps == LanFps::Fps60);
    assert(mixed.settings.bitrate_kbps == 40000);
}

void bad_documents_use_defaults() {
    const char *invalid[] = {"not json", "[]", "\"text\"", "", R"({"resolution":"720p")"};
    for (const char *text : invalid) {
        const LanSettingsResult result = parse_lan_settings(text);
        assert(result.error == "invalid_json" && result.settings == LanStreamSettings{});
    }
    const char *versions[] = {R"({"version":2,"resolution":"720p"})",
                              R"({"version":"1","resolution":"720p"})", R"({"version":1.0})"};
    for (const char *text : versions) {
        const LanSettingsResult result = parse_lan_settings(text);
        assert(result.error == "unsupported_version" && result.settings == LanStreamSettings{});
    }
}

void file_round_trip() {
    const std::string path = temp_path("lan_settings.json");
    const LanStreamSettings settings = custom_settings();
    assert(save_lan_settings(settings, path));
    assert(access((path + ".tmp").c_str(), F_OK) != 0);
    const LanSettingsResult loaded = load_lan_settings(path);
    assert(loaded.error.empty() && loaded.settings == settings);
    LanStreamSettings invalid = settings;
    invalid.bitrate_kbps = 12000;
    assert(!save_lan_settings(invalid, path));
    assert(load_lan_settings(path).settings == settings);
    assert(unlink(path.c_str()) == 0);
    const LanSettingsResult missing = load_lan_settings(path);
    assert(missing.error == "missing" && missing.settings == LanStreamSettings{});
    const std::string never_written = temp_path("never.json");
    assert(!save_lan_settings(invalid, never_written));
    assert(access(never_written.c_str(), F_OK) != 0);
}

void step_wraps_and_keeps_input() {
    const LanStreamSettings defaults;
    const LanStreamSettings next = lan_settings_step(defaults, LanSettingField::Resolution, 1);
    assert(next.resolution == LanResolution::Res1440);
    assert(defaults.resolution == LanResolution::Res1080);  // input untouched
    LanStreamSettings top = defaults;
    top.resolution = LanResolution::Res2160;
    assert(lan_settings_step(top, LanSettingField::Resolution, 1).resolution == LanResolution::Res720);
    assert(lan_settings_step(top, LanSettingField::Resolution, -1).resolution ==
           LanResolution::Res1440);
    assert(lan_settings_step(defaults, LanSettingField::Fps, -1).fps == LanFps::Fps30);
    assert(lan_settings_step(defaults, LanSettingField::Bitrate, 1).bitrate_kbps == 20000);
    assert(lan_settings_step(defaults, LanSettingField::Bitrate, -1).bitrate_kbps == 10000);
    LanStreamSettings low = defaults;
    low.bitrate_kbps = 5000;
    assert(lan_settings_step(low, LanSettingField::Bitrate, -1).bitrate_kbps == 100000);
    assert(lan_settings_step(defaults, LanSettingField::Codec, 1).codec == LanCodec::H264);
    assert(lan_settings_step(defaults, LanSettingField::StatsOverlay, -1).stats_overlay);
    assert(lan_settings_step(defaults, LanSettingField::TouchpadTouch, 1).touchpad_touch);
    // One choice per call, whatever the magnitude; zero changes nothing.
    assert(lan_settings_step(defaults, LanSettingField::Bitrate, 5).bitrate_kbps == 20000);
    for (const LanSettingField field : kLanSettingFields)
        assert(lan_settings_step(defaults, field, 0) == defaults);
    // An invalid bitrate restarts from the default preset.
    LanStreamSettings odd = defaults;
    odd.bitrate_kbps = 12345;
    assert(lan_settings_step(odd, LanSettingField::Bitrate, 1).bitrate_kbps == 20000);
    // Stepping through every choice stays valid and returns to the start.
    for (const LanSettingField field : kLanSettingFields) {
        LanStreamSettings walk = defaults;
        for (size_t i = 0; i < kLanBitratePresetsKbps.size(); ++i) {
            walk = lan_settings_step(walk, field, 1);
            assert(lan_settings_valid(walk));
        }
        if (field == LanSettingField::Bitrate) assert(walk == defaults);
    }
}

void exit_action_setting() {
    const LanStreamSettings defaults;
    assert(defaults.exit_action == LanExitAction::Ask);
    assert(lan_setting_value_text(defaults, LanSettingField::OnExit) == "Ask every time");
    LanStreamSettings rest = lan_settings_step(defaults, LanSettingField::OnExit, 1);
    assert(rest.exit_action == LanExitAction::RestMode);
    assert(lan_settings_step(defaults, LanSettingField::OnExit, -1).exit_action ==
           LanExitAction::KeepOn);
    // Saved and read back.
    const std::string text = serialize_lan_settings(rest);
    assert(text.find(R"("on_exit": "rest_mode")") != std::string::npos);
    assert(parse_lan_settings(text).settings == rest);
    const auto keep = parse_lan_settings(R"({"version":1,"on_exit":"keep_on"})");
    assert(keep.error.empty() && keep.settings.exit_action == LanExitAction::KeepOn);
    // Missing key: default; bad value: default plus a fallback.
    assert(parse_lan_settings(R"({"version":1})").settings.exit_action == LanExitAction::Ask);
    const auto bad = parse_lan_settings(R"({"version":1,"on_exit":"sleep"})");
    assert(bad.settings.exit_action == LanExitAction::Ask && bad.fallbacks == 1);
    LanStreamSettings invalid = defaults;
    invalid.exit_action = static_cast<LanExitAction>(9);
    assert(!lan_settings_valid(invalid));
}

void display_text() {
    for (const LanSettingField field : kLanSettingFields) {
        assert(std::string(lan_setting_label(field)).size() > 0);
        assert(!lan_setting_value_text(LanStreamSettings{}, field).empty());
    }
    assert(std::string(lan_setting_label(LanSettingField::Resolution)) == "Resolution");
    const LanStreamSettings defaults;
    assert(lan_setting_value_text(defaults, LanSettingField::Resolution) == "1080p");
    assert(lan_setting_value_text(defaults, LanSettingField::Fps) == "60 fps");
    assert(lan_setting_value_text(defaults, LanSettingField::Bitrate) == "15 Mbps");
    assert(lan_setting_value_text(defaults, LanSettingField::Codec) == "H.265");
    assert(lan_setting_value_text(defaults, LanSettingField::StatsOverlay) == "Off");
    assert(lan_setting_value_text(defaults, LanSettingField::TouchpadTouch) ==
           "Off · only while pressed");
    LanStreamSettings high = defaults;
    high.resolution = LanResolution::Res2160;
    assert(lan_setting_value_text(high, LanSettingField::Resolution) == "2160p · experimental");
    assert(lan_resolution_experimental(LanResolution::Res1440));
    assert(lan_resolution_experimental(LanResolution::Res2160));
    assert(!lan_resolution_experimental(LanResolution::Res720));
    assert(!lan_resolution_experimental(LanResolution::Res1080));
}

} // namespace

int main() {
    defaults_match_phase01_profile();
    video_profile_mapping();
    hdr_setting();
    video_fallback_chain();
    log_detail();
    json_round_trip();
    missing_keys_use_defaults();
    invalid_keys_fall_back();
    bad_documents_use_defaults();
    file_round_trip();
    step_wraps_and_keeps_input();
    display_text();
    exit_action_setting();
    return 0;
}
