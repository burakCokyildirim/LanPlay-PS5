// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_settings.hpp"
#include "storage_io.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <iterator>

namespace lanplay {
namespace {

struct ResolutionChoice {
    LanResolution value;
    const char *name;  // JSON value and display text
    unsigned width;
    unsigned height;
    bool experimental;
};

// 720p/1080p match chiaki_connect_video_profile_preset(); 1440p/2160p match
// the sizes cloud_stream_client.cpp requests.
constexpr ResolutionChoice kResolutions[] = {
    {LanResolution::Res720, "720p", 1280, 720, false},
    {LanResolution::Res1080, "1080p", 1920, 1080, false},
    {LanResolution::Res1440, "1440p", 2560, 1440, true},
    {LanResolution::Res2160, "2160p", 3840, 2160, true},
};

struct FpsChoice {
    LanFps value;
    unsigned fps;
};

constexpr FpsChoice kFpsChoices[] = {{LanFps::Fps30, 30}, {LanFps::Fps60, 60}};

struct CodecChoice {
    LanCodec value;
    const char *name;   // JSON value, as chiaki-ng stores it
    const char *label;  // display text
};

constexpr CodecChoice kCodecs[] = {
    {LanCodec::H265, "h265", "H.265"},
    {LanCodec::H264, "h264", "H.264"},
};

struct ExitChoice {
    LanExitAction value;
    const char *name;
    const char *label;
};

constexpr ExitChoice kExitChoices[] = {
    {LanExitAction::Ask, "ask", "Ask every time"},
    {LanExitAction::RestMode, "rest_mode", "Put console in Rest Mode"},
    {LanExitAction::KeepOn, "keep_on", "Keep console on"},
};

// PS4 Pro streams 1080p at most; a base PS4 gets chiaki's 720p fallback.
constexpr unsigned kPs4MaxHeight = 1080;
// Where an experimental resolution falls back to.
constexpr unsigned kFallbackWidth = 1920;
constexpr unsigned kFallbackHeight = 1080;

constexpr const char *kKeyVersion = "version";
constexpr const char *kKeyResolution = "resolution";
constexpr const char *kKeyFps = "fps";
constexpr const char *kKeyBitrate = "bitrate_kbps";
constexpr const char *kKeyCodec = "codec";
constexpr const char *kKeyHdr = "hdr";
constexpr const char *kKeyStatsOverlay = "stats_overlay";
constexpr const char *kKeyTouchpadTouch = "touchpad_touch";
constexpr const char *kKeyOnExit = "on_exit";

const LanStreamSettings kDefaults{};

// Position of `value` in `choices`; N when it is not one of them.
template <typename Choice, size_t N, typename Value>
size_t index_of(const Choice (&choices)[N], Value value) {
    for (size_t i = 0; i < N; ++i)
        if (choices[i].value == value) return i;
    return N;
}

template <typename Choice, size_t N, typename Value>
const Choice &choice_or_default(const Choice (&choices)[N], Value value, Value fallback) {
    size_t index = index_of(choices, value);
    if (index == N) index = index_of(choices, fallback);
    return choices[index < N ? index : 0];
}

const ResolutionChoice &resolution_choice(LanResolution value) {
    return choice_or_default(kResolutions, value, kDefaults.resolution);
}

const FpsChoice &fps_choice(LanFps value) {
    return choice_or_default(kFpsChoices, value, kDefaults.fps);
}

const CodecChoice &codec_choice(LanCodec value) {
    return choice_or_default(kCodecs, value, kDefaults.codec);
}

const ExitChoice &exit_choice(LanExitAction value) {
    return choice_or_default(kExitChoices, value, kDefaults.exit_action);
}

bool read_exit(const nlohmann::json &value, LanExitAction &out) {
    if (!value.is_string()) return false;
    const auto &name = value.get_ref<const std::string &>();
    for (const ExitChoice &choice : kExitChoices) {
        if (name != choice.name) continue;
        out = choice.value;
        return true;
    }
    return false;
}

size_t bitrate_index(uint32_t kbps) {
    const auto at = std::find(kLanBitratePresetsKbps.begin(), kLanBitratePresetsKbps.end(), kbps);
    return static_cast<size_t>(at - kLanBitratePresetsKbps.begin());
}

bool is_bitrate_preset(uint32_t kbps) {
    return bitrate_index(kbps) < kLanBitratePresetsKbps.size();
}

uint32_t bitrate_or_default(uint32_t kbps) {
    return is_bitrate_preset(kbps) ? kbps : kDefaults.bitrate_kbps;
}

// One position forward (direction > 0) or back, wrapping; count must be > 0.
size_t step_index(size_t index, size_t count, int direction) {
    const size_t delta = direction > 0 ? 1 : count - 1;
    return (index + delta) % count;
}

// An unknown current value restarts from the default's position.
template <typename Choice, size_t N, typename Value>
Value step_choice(const Choice (&choices)[N], Value value, Value fallback, int direction) {
    size_t index = index_of(choices, value);
    if (index == N) index = index_of(choices, fallback);
    return choices[step_index(index < N ? index : 0, N, direction)].value;
}

uint32_t step_bitrate(uint32_t kbps, int direction) {
    size_t index = bitrate_index(kbps);
    if (index >= kLanBitratePresetsKbps.size()) index = bitrate_index(kDefaults.bitrate_kbps);
    return kLanBitratePresetsKbps[step_index(index, kLanBitratePresetsKbps.size(), direction)];
}

// JSON readers: assign `out` and return true only for a valid value.
bool read_resolution(const nlohmann::json &value, LanResolution &out) {
    if (!value.is_string()) return false;
    const auto &name = value.get_ref<const std::string &>();
    for (const ResolutionChoice &choice : kResolutions) {
        if (name != choice.name) continue;
        out = choice.value;
        return true;
    }
    return false;
}

bool read_fps(const nlohmann::json &value, LanFps &out) {
    if (!value.is_number_integer()) return false;
    const int64_t fps = value.get<int64_t>();
    for (const FpsChoice &choice : kFpsChoices) {
        if (fps != static_cast<int64_t>(choice.fps)) continue;
        out = choice.value;
        return true;
    }
    return false;
}

bool read_bitrate(const nlohmann::json &value, uint32_t &out) {
    if (!value.is_number_integer()) return false;
    const int64_t kbps = value.get<int64_t>();
    if (kbps <= 0 || kbps > static_cast<int64_t>(UINT32_MAX) ||
        !is_bitrate_preset(static_cast<uint32_t>(kbps)))
        return false;
    out = static_cast<uint32_t>(kbps);
    return true;
}

bool read_codec(const nlohmann::json &value, LanCodec &out) {
    if (!value.is_string()) return false;
    const auto &name = value.get_ref<const std::string &>();
    for (const CodecChoice &choice : kCodecs) {
        if (name != choice.name) continue;
        out = choice.value;
        return true;
    }
    return false;
}

bool read_bool(const nlohmann::json &value, bool &out) {
    if (!value.is_boolean()) return false;
    out = value.get<bool>();
    return true;
}

// A missing key keeps the default; a present but invalid one counts as a fallback.
template <typename T, typename Reader>
void read_key(const nlohmann::json &document, const char *key, T &out, Reader reader,
              size_t &fallbacks) {
    const auto it = document.find(key);
    if (it != document.end() && !reader(*it, out)) ++fallbacks;
}

bool supported_version(const nlohmann::json &document) {
    const auto version = document.find(kKeyVersion);
    return version == document.end() ||
           (version->is_number_integer() && version->get<int64_t>() == kLanSettingsVersion);
}

} // namespace

LanVideoProfile lan_video_profile(const LanStreamSettings &settings, bool ps5) {
    const ResolutionChoice *resolution = &resolution_choice(settings.resolution);
    if (!ps5 && resolution->height > kPs4MaxHeight)
        resolution = &resolution_choice(LanResolution::Res1080);
    LanVideoProfile profile;
    profile.width = resolution->width;
    profile.height = resolution->height;
    profile.max_fps = fps_choice(settings.fps).fps;
    profile.bitrate_kbps = bitrate_or_default(settings.bitrate_kbps);
    profile.hevc = ps5 && codec_choice(settings.codec).value == LanCodec::H265;
    profile.hdr = profile.hevc && settings.hdr;
    return profile;
}

std::optional<LanVideoProfile> lan_video_fallback(const LanVideoProfile &profile) {
    LanVideoProfile next = profile;
    if (profile.hdr) {
        next.hdr = false;
        return next;
    }
    if (profile.height <= kFallbackHeight) return std::nullopt;
    next.width = kFallbackWidth;
    next.height = kFallbackHeight;
    return next;
}

std::string lan_video_profile_log_detail(const LanVideoProfile &profile) {
    return " width=" + std::to_string(profile.width) + " height=" +
           std::to_string(profile.height) + " fps=" + std::to_string(profile.max_fps) +
           " kbps=" + std::to_string(profile.bitrate_kbps) +
           " codec=" + (profile.hevc ? "hevc" : "h264") + (profile.hdr ? " hdr=1" : "");
}

LanStreamSettings lan_settings_step(const LanStreamSettings &settings, LanSettingField field,
                                    int direction) {
    LanStreamSettings next = settings;
    if (direction == 0) return next;
    switch (field) {
    case LanSettingField::Resolution:
        next.resolution =
            step_choice(kResolutions, settings.resolution, kDefaults.resolution, direction);
        break;
    case LanSettingField::Fps:
        next.fps = step_choice(kFpsChoices, settings.fps, kDefaults.fps, direction);
        break;
    case LanSettingField::Bitrate:
        next.bitrate_kbps = step_bitrate(settings.bitrate_kbps, direction);
        break;
    case LanSettingField::Codec:
        next.codec = step_choice(kCodecs, settings.codec, kDefaults.codec, direction);
        break;
    case LanSettingField::Hdr:
        next.hdr = !settings.hdr;
        break;
    case LanSettingField::StatsOverlay:
        next.stats_overlay = !settings.stats_overlay;
        break;
    case LanSettingField::TouchpadTouch:
        next.touchpad_touch = !settings.touchpad_touch;
        break;
    case LanSettingField::OnExit:
        next.exit_action =
            step_choice(kExitChoices, settings.exit_action, kDefaults.exit_action, direction);
        break;
    }
    return next;
}

const char *lan_setting_label(LanSettingField field) {
    switch (field) {
    case LanSettingField::Resolution: return "Resolution";
    case LanSettingField::Fps: return "Frame rate";
    case LanSettingField::Bitrate: return "Bitrate";
    case LanSettingField::Codec: return "Video codec";
    case LanSettingField::Hdr: return "HDR (experimental)";
    case LanSettingField::StatsOverlay: return "Show stream statistics";
    case LanSettingField::TouchpadTouch: return "Touchpad touch";
    case LanSettingField::OnExit: return "On exit (Options + Circle)";
    }
    return "";
}

std::string lan_setting_value_text(const LanStreamSettings &settings, LanSettingField field) {
    switch (field) {
    case LanSettingField::Resolution: {
        const ResolutionChoice &choice = resolution_choice(settings.resolution);
        return std::string(choice.name) + (choice.experimental ? " · experimental" : "");
    }
    case LanSettingField::Fps:
        return std::to_string(fps_choice(settings.fps).fps) + " fps";
    case LanSettingField::Bitrate:
        return std::to_string(bitrate_or_default(settings.bitrate_kbps) / 1000) + " Mbps";
    case LanSettingField::Codec:
        return codec_choice(settings.codec).label;
    case LanSettingField::Hdr:
        if (!settings.hdr) return "Off";
        return codec_choice(settings.codec).value == LanCodec::H265 ? "On · needs an HDR TV"
                                                                    : "On · needs H.265";
    case LanSettingField::StatsOverlay:
        return settings.stats_overlay ? "On" : "Off";
    case LanSettingField::TouchpadTouch:
        return settings.touchpad_touch ? "On · touch and click" : "Off · only while pressed";
    case LanSettingField::OnExit:
        return exit_choice(settings.exit_action).label;
    }
    return "";
}

bool lan_resolution_experimental(LanResolution resolution) {
    return resolution_choice(resolution).experimental;
}

bool lan_settings_valid(const LanStreamSettings &settings) {
    return index_of(kResolutions, settings.resolution) < std::size(kResolutions) &&
           index_of(kFpsChoices, settings.fps) < std::size(kFpsChoices) &&
           index_of(kCodecs, settings.codec) < std::size(kCodecs) &&
           index_of(kExitChoices, settings.exit_action) < std::size(kExitChoices) &&
           is_bitrate_preset(settings.bitrate_kbps);
}

LanSettingsResult parse_lan_settings(std::string_view json_text) {
    LanSettingsResult result;
    const nlohmann::json document = nlohmann::json::parse(json_text, nullptr, false);
    if (document.is_discarded() || !document.is_object()) {
        result.error = "invalid_json";
        return result;
    }
    if (!supported_version(document)) {
        result.error = "unsupported_version";
        return result;
    }
    LanStreamSettings &settings = result.settings;
    size_t &fallbacks = result.fallbacks;
    read_key(document, kKeyResolution, settings.resolution, read_resolution, fallbacks);
    read_key(document, kKeyFps, settings.fps, read_fps, fallbacks);
    read_key(document, kKeyBitrate, settings.bitrate_kbps, read_bitrate, fallbacks);
    read_key(document, kKeyCodec, settings.codec, read_codec, fallbacks);
    read_key(document, kKeyHdr, settings.hdr, read_bool, fallbacks);
    read_key(document, kKeyStatsOverlay, settings.stats_overlay, read_bool, fallbacks);
    read_key(document, kKeyTouchpadTouch, settings.touchpad_touch, read_bool, fallbacks);
    read_key(document, kKeyOnExit, settings.exit_action, read_exit, fallbacks);
    return result;
}

LanSettingsResult load_lan_settings(const std::string &path) {
    std::string text;
    if (!cloudplay::storage_read_file(path, kLanSettingsMaxBytes, text)) {
        LanSettingsResult result;
        result.error = "missing";
        return result;
    }
    return parse_lan_settings(text);
}

std::string serialize_lan_settings(const LanStreamSettings &settings) {
    nlohmann::ordered_json document;
    document[kKeyVersion] = kLanSettingsVersion;
    document[kKeyResolution] = resolution_choice(settings.resolution).name;
    document[kKeyFps] = fps_choice(settings.fps).fps;
    document[kKeyBitrate] = bitrate_or_default(settings.bitrate_kbps);
    document[kKeyCodec] = codec_choice(settings.codec).name;
    document[kKeyHdr] = settings.hdr;
    document[kKeyStatsOverlay] = settings.stats_overlay;
    document[kKeyTouchpadTouch] = settings.touchpad_touch;
    document[kKeyOnExit] = exit_choice(settings.exit_action).name;
    return document.dump(2) + "\n";
}

bool save_lan_settings(const LanStreamSettings &settings, const std::string &path) {
    if (!lan_settings_valid(settings)) return false;
    return cloudplay::storage_write_atomic(path, serialize_lan_settings(settings));
}

} // namespace lanplay
