// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_stream_client.hpp"
#include "lan_hevc_colour.hpp"
#include "lan_quit_messages.hpp"
#include "lan_psn_log_filter.hpp"
#include "lan_remote_log.hpp"
#include "lan_touch.hpp"
#include "app_log.hpp"
#include "ps5_video_decoder.hpp"

#if CLOUDPLAY_PS5
#include <chiaki/controller.h>
#include <chiaki/ios_bridge_helpers.h>
#include <chiaki/opusdecoder.h>
#include <chiaki/session.h>
#include <chiaki/thread.h>

#include <SDL2/SDL.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>

namespace lanplay {
namespace {

using cloudplay::app_log;
using cloudplay::app_log_text;

constexpr double kPacketLossMax = 0.05;  // chiaki-ng default (GetPacketLossReportedMax)
constexpr uint64_t kStatsPollMs = 500;
constexpr int32_t kDpbFrames = 16;
// Diagnostics for DualSense feedback and touch forwarding (no key material).
constexpr unsigned kFeedbackLogLimit = 8;
constexpr unsigned kTouchLogLimit = 40;
// The console refuses a new session for about 10 s after one ends.
constexpr int kFallbackWaitSteps = 120;
constexpr unsigned kFallbackWaitStepMs = 100;
constexpr uint64_t kTouchMoveLogMs = 250;
// A TV takes a moment to enter HDR after the first HDR buffers are shown.
constexpr int kHdrDisplayWaitSteps = 30;
constexpr unsigned kHdrDisplayWaitStepMs = 100;
// Frames without a picture before HDR decoding counts as failed (3 s at 60 fps).
constexpr unsigned kHdrFramesWithoutPicture = 180;

constexpr uint64_t kHapticSummaryMs = 5000;
constexpr int kHapticLoudPeak = 2048;  // ~8 on the 0-255 motor scale (radio_input floor)

// Every 5 s, logs how many DualSense haptic frames arrived, how many were above
// the motor noise floor, and the peak sample, to tell "console sends silence"
// apart from "pad ignores the vibration".
void log_haptic_level(const int16_t *samples, size_t count) {
    static std::atomic<unsigned> frames{0};
    static std::atomic<unsigned> loud{0};
    static std::atomic<int> peak{0};
    static std::atomic<uint64_t> window_start{0};
    int frame_peak = 0;
    for (size_t i = 0; i < count; ++i)
        frame_peak = std::max(frame_peak, std::abs(static_cast<int>(samples[i])));
    frames.fetch_add(1);
    if (frame_peak >= kHapticLoudPeak) loud.fetch_add(1);
    int seen = peak.load();
    while (frame_peak > seen && !peak.compare_exchange_weak(seen, frame_peak)) {}
    const uint64_t now = SDL_GetTicks64();
    uint64_t start = window_start.load();
    if (start == 0) {
        window_start.store(now);
        return;
    }
    if (now - start < kHapticSummaryMs || !window_start.compare_exchange_strong(start, now))
        return;
    app_log_text("lan", "haptics",
                 " frames=" + std::to_string(frames.exchange(0)) +
                     " loud=" + std::to_string(loud.exchange(0)) +
                     " peak=" + std::to_string(peak.exchange(0)));
}

// Logs touch transitions (finger count or touchpad click changes) so touch
// coordinate/id handling can be checked against what the console expects.
void log_touch_sample(const radio_input_pad_state_t &pad) {
    static std::atomic<unsigned> logged{0};
    static uint8_t last_count = 0;
    static bool last_click = false;
    const bool click = (pad.buttons & RADIO_INPUT_PAD_BUTTON_TOUCHPAD) != 0;
    static uint64_t last_move_log = 0;
    const uint64_t now = SDL_GetTicks64();
    const bool moving_sample = pad.touch_count > 0 && now - last_move_log >= kTouchMoveLogMs;
    if (pad.touch_count == last_count && click == last_click && !moving_sample) return;
    last_move_log = now;
    last_count = pad.touch_count;
    last_click = click;
    if (logged.fetch_add(1) >= kTouchLogLimit) return;
    std::string detail = " fingers=" + std::to_string(pad.touch_count) +
                         " click=" + std::to_string(click ? 1 : 0);
    if (pad.touch_count > 0)
        detail += " id=" + std::to_string(pad.touches[0].id) +
                  " x=" + std::to_string(pad.touches[0].x) +
                  " y=" + std::to_string(pad.touches[0].y);
    app_log_text("lan", "touch", detail);
}

std::atomic<unsigned> repeated_video_warnings{0};

int16_t stick(uint8_t value) {
    const int centered = static_cast<int>(value) - 128;
    return static_cast<int16_t>(std::clamp(centered * 258, -32767, 32767));
}

// chiaki at INFO and above logs no key material. VERBOSE would hexdump the
// session request including its RP-Auth header, so run() never enables it.
void chiaki_log_event(ChiakiLogLevel level, const char *message, void *) {
    const char *event = level == CHIAKI_LOG_ERROR ? "error" :
                        level == CHIAKI_LOG_WARNING ? "warning" : "info";
    std::string safe = message ? message : "";
    if (safe.size() > 400) safe.resize(400);
    for (char &ch : safe)
        if (static_cast<unsigned char>(ch) < 0x20) ch = ' ';
    const bool repeated_video_warning =
        safe.find("Video callback did not process frame") != std::string::npos ||
        safe.find("Missing reference frame") != std::string::npos ||
        safe.find("waiting for IDR frame") != std::string::npos ||
        safe.find("Detected missing frame") != std::string::npos ||
        safe.find("reporting corrupt frame") != std::string::npos;
    if (repeated_video_warning) {
        const unsigned count = repeated_video_warnings.fetch_add(1) + 1;
        if (count > 16 && (count & (count - 1)) != 0) return;
        safe += " repeat=" + std::to_string(count);
    }
    app_log_text("chiaki", event, " message=" + safe);
}

// Internet sessions log addresses and IDs at INFO and above.
void chiaki_internet_log_event(ChiakiLogLevel level, const char *message, void *user) {
    const std::string safe = filter_psn_log(message ? message : "");
    if (!safe.empty()) chiaki_log_event(level, safe.c_str(), user);
}

void wipe(LanHost &host) {
    std::fill(host.regist_key.begin(), host.regist_key.end(), 0);
    std::fill(host.morning.begin(), host.morning.end(), 0);
}

} // namespace

struct LanStreamClient::Impl {
    LanHost host;  // `host.host` is the address connected to (the remote one for remote streams)
    bool remote = false;      // set in start(): host.host is the remote address
    LanVideoProfile profile;  // set in start(): what the console is asked for
    std::atomic<int> quit_reason{-1};
    std::atomic<bool> login_pin{false};
    std::atomic<bool> exit_prompt{false};  // video frames are dropped, prompt shown
    // HDR could not be shown: the running session is stopped and repeated in SDR.
    std::atomic<bool> hdr_failed{false};
    const char *hdr_failed_stage = "";    // valid while hdr_failed is set
    const char *decoder_stage = "";       // what prepare_decoder() failed at
    bool hdr_colour_checked = false;      // video callback only, reset between sessions
    unsigned hdr_frames_without_picture = 0;
    bool show_stream_stats = false;
    bool forward_touchpad_touch = false;  // set in start(), read by send_pad() on the UI thread
    std::string status_text;
    // Guards status_text only. Never held across chiaki calls, so event
    // callbacks (which may run under chiaki's state_mutex) can take it.
    mutable std::mutex status_mutex;
    // Guards session/session_live. Held across chiaki_session_stop, so it
    // must never be taken from a chiaki callback.
    mutable std::mutex mutex;
    std::mutex decoder_mutex;
    std::atomic<bool> cancelled{false};
    std::atomic<bool> running{false};
    std::atomic<bool> first_video_logged{false};
    std::atomic<bool> first_audio_logged{false};
    std::atomic<bool> first_haptics_logged{false};
    // Set from the event callback, acted on from the UI thread: the callback
    // runs with the session's state_mutex held, so stopping there deadlocks.
    std::atomic<bool> stop_pending{false};
    std::atomic<uint8_t> haptic_intensity{Strong};
    std::atomic<uint8_t> trigger_intensity{Strong};
    ChiakiThread worker{};
    bool worker_started = false;
    // Internet stream: outlives the chiaki session, which uses its log.
    std::shared_ptr<PsnLink> internet;
    std::atomic<bool> internet_stopping{false};
    ChiakiThread internet_stopper{};
    bool internet_stopper_started = false;
    // Allocated by libchiaki (chiaki_session_new_ex) so the layout matches the
    // library build; see CLAUDE.md "Chiaki ABI".
    ChiakiSession *session = nullptr;
    bool session_live = false;
    ChiakiLog log{};
    ChiakiOpusDecoder opus{};
    SDL_AudioDeviceID audio_device = 0;
    unsigned audio_channels = 0;
    unsigned audio_rate = 0;
    uint64_t last_stats_poll_ms = 0;
    cloudplay::Ps5VideoDecoder video_decoder;

    void set_status(std::string value) {
        video_decoder.set_loading_status(value);
        std::lock_guard<std::mutex> lock(status_mutex);
        status_text = std::move(value);
    }

    // Remote streams: chiaki logs the address it connects to at INFO level.
    // `host` does not change while a session runs.
    static void remote_log_event(ChiakiLogLevel level, const char *message, void *user) {
        const auto *self = static_cast<const Impl *>(user);
        const std::string safe = redact_remote_log(message ? message : "", self->host.host);
        chiaki_log_event(level, safe.c_str(), nullptr);
    }

    static void event(ChiakiEvent *value, void *user) {
        auto *self = static_cast<Impl *>(user);
        switch (value->type) {
        case CHIAKI_EVENT_CONNECTED:
            app_log("lan", "connected");
            self->set_status("Connected - waiting for first video frame");
            break;
        case CHIAKI_EVENT_QUIT: {
            (void)radio_input_set_vibration(0, 0);
            (void)radio_input_clear_trigger_effects();
            radio_input_end_haptics();
            self->quit_reason.store(static_cast<int>(value->quit.reason));
            // chiaki reports a refused PSN registration as "stopped".
            if (self->internet && value->quit.reason == CHIAKI_QUIT_REASON_STOPPED &&
                !self->cancelled.load() && !self->login_pin.load() &&
                !self->first_video_logged.load())
                self->quit_reason.store(CHIAKI_QUIT_REASON_PSN_REGIST_FAILED);
            const char *reason = chiaki_quit_reason_string(value->quit.reason);
            app_log_text("lan", "quit",
                         " code=" + std::to_string(static_cast<int>(value->quit.reason)) +
                             " reason=" + (reason ? reason : "unknown"));
            self->set_status(std::string("Stream ended: ") + (reason ? reason : "unknown"));
            break;
        }
        case CHIAKI_EVENT_LOGIN_PIN_REQUEST:
            // The console user has a login passcode. PIN entry UI is backlog;
            // end the session cleanly instead of hanging on the prompt.
            app_log("lan", "login_pin_request", value->login_pin_request.pin_incorrect ? 1 : 0);
            self->login_pin.store(true);
            self->set_status("Console user requires a login passcode (not supported yet)");
            self->stop_pending.store(true, std::memory_order_release);
            break;
        case CHIAKI_EVENT_HOLEPUNCH:
            app_log("lan", "internet_data_punch", value->data_holepunch.finished ? 1 : 0);
            self->set_status(value->data_holepunch.finished ? "Connected over the internet"
                                                            : "Opening the stream connection");
            break;
        case CHIAKI_EVENT_NICKNAME_RECEIVED:
            app_log("lan", "nickname_received");
            break;
        case CHIAKI_EVENT_RUMBLE: {
            const bool applied =
                radio_input_set_vibration(value->rumble.left, value->rumble.right);
            static std::atomic<unsigned> rumble_logs{0};
            if ((value->rumble.left || value->rumble.right || !applied) &&
                rumble_logs.fetch_add(1) < kFeedbackLogLimit)
                app_log_text("lan", "rumble",
                             " left=" + std::to_string(value->rumble.left) +
                                 " right=" + std::to_string(value->rumble.right) +
                                 " applied=" + std::to_string(applied ? 1 : 0));
            break;
        }
        case CHIAKI_EVENT_TRIGGER_EFFECTS: {
            static std::atomic<unsigned> trigger_logs{0};
            if (trigger_logs.fetch_add(1) < kFeedbackLogLimit)
                app_log("lan", "trigger_types",
                        (static_cast<int>(value->trigger_effects.type_left) << 16) |
                            value->trigger_effects.type_right);
            if (!radio_input_set_trigger_effects(
                    value->trigger_effects.type_left, value->trigger_effects.left,
                    value->trigger_effects.type_right, value->trigger_effects.right,
                    self->trigger_intensity.load(std::memory_order_relaxed)))
                app_log("lan", "trigger_effect_failed",
                        (static_cast<int>(value->trigger_effects.type_left) << 16) |
                            value->trigger_effects.type_right);
            break;
        }
        case CHIAKI_EVENT_HAPTIC_INTENSITY:
            app_log("lan", "haptic_intensity", static_cast<int>(value->intensity));
            self->haptic_intensity.store(static_cast<uint8_t>(value->intensity),
                                         std::memory_order_relaxed);
            if (value->intensity == Off) (void)radio_input_clear_haptic_audio();
            break;
        case CHIAKI_EVENT_TRIGGER_INTENSITY:
            app_log("lan", "trigger_intensity", static_cast<int>(value->intensity));
            self->trigger_intensity.store(static_cast<uint8_t>(value->intensity),
                                          std::memory_order_relaxed);
            if (value->intensity == Off) (void)radio_input_clear_trigger_effects();
            break;
        case CHIAKI_EVENT_MOTION_RESET:
            (void)radio_input_reset_orientation();
            break;
        default:
            break;
        }
    }

    static void audio_settings(uint32_t channels, uint32_t rate, void *user) {
        auto *self = static_cast<Impl *>(user);
        self->audio_channels = channels;
        self->audio_rate = rate;
        app_log("lan", "audio_channels", static_cast<int>(channels));
        app_log("lan", "audio_rate", static_cast<int>(rate));
    }

    static void audio_frame(int16_t *samples, size_t count, void *user) {
        auto *self = static_cast<Impl *>(user);
        if (!self->audio_device || !samples || self->audio_channels != 2 ||
            self->audio_rate != 48000 || count > 48000) return;
        if (!self->first_audio_logged.exchange(true)) app_log("lan", "first_audio");
        if (SDL_GetQueuedAudioSize(self->audio_device) > 48000 * 2 * 2)
            SDL_ClearQueuedAudio(self->audio_device);
        SDL_QueueAudio(self->audio_device, samples,
                       static_cast<Uint32>(count * self->audio_channels * sizeof(int16_t)));
    }

    static void haptics_frame(uint8_t *data, size_t size, void *user) {
        auto *self = static_cast<Impl *>(user);
        if (!data || size == 0 || (size % (2U * sizeof(int16_t))) != 0) return;
        if (!self->first_haptics_logged.exchange(true))
            app_log("lan", "first_dualsense_haptics", static_cast<int>(size));
        log_haptic_level(reinterpret_cast<const int16_t *>(data), size / sizeof(int16_t));
        const bool applied = radio_input_set_haptic_audio(
            reinterpret_cast<const int16_t *>(data), size / (2U * sizeof(int16_t)),
            self->haptic_intensity.load(std::memory_order_relaxed));
        static std::atomic<unsigned> haptic_failures{0};
        if (!applied && haptic_failures.fetch_add(1) < kFeedbackLogLimit)
            app_log("lan", "haptic_audio_failed", static_cast<int>(size));
    }

    // ChiakiCtrl calls the display sink without checking it, so one must be set
    // before the session starts. The console sends it while it shows something
    // that cannot be streamed.
    static void cant_display(void *, bool cant) {
        app_log("lan", "cant_display", cant ? 1 : 0);
    }

    // Ends the session from a chiaki callback (the UI thread does the stop).
    void request_hdr_fallback(const char *stage) {
        if (hdr_failed.load()) return;
        hdr_failed_stage = stage;
        hdr_failed.store(true, std::memory_order_release);
        stop_pending.store(true, std::memory_order_release);
    }

    // False when an HDR stream turns out not to be showable as HDR.
    bool check_hdr_colour(const uint8_t *data, size_t size) {
        if (hdr_colour_checked) return true;
        const auto colour = hevc_colour(data, size);
        if (!colour) return true;  // parameter sets not seen yet
        hdr_colour_checked = true;
        app_log_text("lan", "stream_colour", hevc_colour_log_detail(*colour));
        return hdr_stream_supported(*colour);
    }

    static bool video_sample(uint8_t *data, size_t size, int32_t lost, bool recovered,
                             void *user) {
        auto *self = static_cast<Impl *>(user);
        if (!self->video_decoder.initialized() || !data || !size || size > 16 * 1024 * 1024)
            return false;
        std::lock_guard<std::mutex> decode_lock(self->decoder_mutex);
        // The exit prompt owns the screen; the stream ends right after it.
        if (self->exit_prompt.load()) return true;
        if (self->profile.hdr) {
            if (self->hdr_failed.load()) return true;
            if (!self->check_hdr_colour(data, size)) {
                self->request_hdr_fallback("colour");
                return true;
            }
        }
        const uint32_t before = self->video_decoder.presented_frames();
        const bool success = self->video_decoder.submit(data, size, lost, recovered);
        if (success && self->video_decoder.presented_frames() > before &&
            !self->first_video_logged.exchange(true)) {
            app_log("lan", "first_video_frame");
            self->set_status("Remote Play stream playing");
        }
        if (self->profile.hdr && !self->first_video_logged.load() &&
            ++self->hdr_frames_without_picture >= kHdrFramesWithoutPicture)
            self->request_hdr_fallback("decode");
        return success;
    }

    bool prepare_decoder() {
        const bool hevc = profile.hevc;
        app_log_text("lan", "decoder_codec",
                     hevc ? " name=hevc backend=sceVideodec2" : " name=h264 backend=sceVideodec2");
        video_decoder.set_stream_stats_enabled(show_stream_stats);
        // Local Remote Play HEVC is rejected with OVERSIZE_DECODE (0x811d0302)
        // at the cloud default of 4; use the full AVC-sized DPB like PS4 cloud.
        video_decoder.set_max_dpb_frames(kDpbFrames);
        video_decoder.set_hdr(profile.hdr);
        decoder_stage = "decoder";
        if (!video_decoder.initialize(hevc, profile.width, profile.height, profile.max_fps)) {
            set_status(std::string("PS5 hardware decoder failed: ") + video_decoder.error());
            app_log("lan", "decoder_init_failed");
            return false;
        }
        decoder_stage = "presenter";
        const bool loading =
            video_decoder.start_loading(host.ps5 ? "Connecting to PS5" : "Connecting to PS4");
        return !profile.hdr || (loading && hdr_display_ready());
    }

    // The loading screen is already HDR, so whether the TV follows is known
    // before the console is asked for an HDR stream.
    bool hdr_display_ready() {
        decoder_stage = "display";
        for (int i = 0; i < kHdrDisplayWaitSteps && !cancelled.load(); ++i) {
            if (video_decoder.display_hdr() == 1) return true;
            SDL_Delay(kHdrDisplayWaitStepMs);
        }
        return false;
    }

    // prepare_decoder(), giving up HDR and then the resolution as needed.
    bool prepare_decoder_with_fallback() {
        while (!prepare_decoder()) {
            release_decoder();
            if (cancelled.load() || !fall_back(decoder_stage)) return false;
        }
        return true;
    }

    void release_decoder() {
        std::lock_guard<std::mutex> lock(decoder_mutex);
        video_decoder.shutdown();
    }

    void fill_connect_info(ChiakiConnectInfo &connect) const {
        connect.ps5 = host.ps5;
        connect.enable_dualsense = host.ps5;
        connect.host = host.host.c_str();
        connect.service_type = CHIAKI_SERVICE_TYPE_REMOTE_PLAY;
        static_assert(sizeof(connect.regist_key) == kLanKeySize, "regist_key size");
        static_assert(sizeof(connect.morning) == kLanKeySize, "morning size");
        std::memcpy(connect.regist_key, host.regist_key.data(), kLanKeySize);
        std::memcpy(connect.morning, host.morning.data(), kLanKeySize);
        connect.video_profile.width = profile.width;
        connect.video_profile.height = profile.height;
        connect.video_profile.max_fps = profile.max_fps;
        connect.video_profile.bitrate = profile.bitrate_kbps;
        connect.video_profile.codec = profile.hdr    ? CHIAKI_CODEC_H265_HDR
                                      : profile.hevc ? CHIAKI_CODEC_H265
                                                     : CHIAKI_CODEC_H264;
        connect.video_profile_auto_downgrade = true;
        connect.video_recovery_mode = CHIAKI_VIDEO_RECOVERY_MODE_IDR;
        connect.packet_loss_max = kPacketLossMax;
    }

    // Runs one session to completion on the worker thread.
    void run_session() {
        session = chiaki_session_new_ex();
        if (!session) {
            set_status("Could not allocate streaming session");
            app_log("lan", "session_alloc_failed");
            return;
        }
        ChiakiConnectInfo connect{};
        fill_connect_info(connect);
        if (internet) {
            // Owned by the chiaki session from here on, also when its init fails.
            connect.holepunch_session = static_cast<ChiakiHolepunchSession>(internet->release());
            static_assert(sizeof(connect.psn_account_id) == kPsnLinkAccountSize);
            std::memcpy(connect.psn_account_id, internet->account_id.data(), kPsnLinkAccountSize);
        }
        const ChiakiErrorCode init_error = chiaki_session_init(session, &connect, &log);
        std::memset(connect.regist_key, 0, sizeof(connect.regist_key));
        std::memset(connect.morning, 0, sizeof(connect.morning));
        app_log("lan", "session_init", static_cast<int>(init_error));
        if (init_error != CHIAKI_ERR_SUCCESS) {
            set_status(std::string("Session init failed: ") + chiaki_error_string(init_error));
            chiaki_session_delete_ex(session);
            session = nullptr;
            return;
        }
        chiaki_session_set_video_sample_cb_ex(session, video_sample, this);
        chiaki_session_set_event_cb_ex(session, event, this);
        ChiakiAudioSink sink{};
        chiaki_opus_decoder_get_sink(&opus, &sink);
        chiaki_session_set_audio_sink_ex(session, &sink);
        ChiakiAudioSink haptics_sink{};
        haptics_sink.user = this;
        haptics_sink.frame_cb = haptics_frame;
        chiaki_session_set_haptics_sink_ex(session, &haptics_sink);
        ChiakiCtrlDisplaySink display_sink{};
        display_sink.user = this;
        display_sink.cantdisplay_cb = cant_display;
        chiaki_session_ctrl_set_display_sink_ex(session, &display_sink);
        {
            std::lock_guard<std::mutex> lock(mutex);
            session_live = true;
        }
        // A remote stream's host.host is the public address: never on screen.
        const std::string target = !host.nickname.empty() ? host.nickname
                                   : remote               ? std::string("the console")
                                                          : host.host;
        set_status("Connecting to " + target + (remote ? " (remote)" : ""));
        radio_input_begin_haptics();
        const ChiakiErrorCode start_error = chiaki_session_start(session);
        app_log("lan", "session_start", static_cast<int>(start_error));
        if (start_error == CHIAKI_ERR_SUCCESS) {
            if (cancelled.load()) {
                if (internet) internet->cancel();
                chiaki_session_stop(session);
            }
            chiaki_session_join(session);
            app_log("lan", "session_joined");
        } else {
            set_status(std::string("Stream start failed: ") + chiaki_error_string(start_error));
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            session_live = false;
        }
        chiaki_session_fini(session);
        chiaki_session_delete_ex(session);
        session = nullptr;
    }

    void run_session_with_audio() {
        chiaki_opus_decoder_init(&opus, &log);
        chiaki_opus_decoder_set_cb(&opus, audio_settings, audio_frame, this);
        run_session();
        chiaki_opus_decoder_fini(&opus);
    }

    // True when the session ended before any picture, for a reason a lower
    // profile could change (not "in use", asleep or a passcode).
    bool session_refused_before_video() const {
        if (cancelled.load() || first_video_logged.load() || login_pin.load()) return false;
        if (internet) return false;  // its PSN session is spent; connect again
        if (hdr_failed.load(std::memory_order_acquire)) return true;
        const LanQuitKind kind = lan_quit_kind(quit_reason.load(), false);
        return kind == LanQuitKind::SessionFailed || kind == LanQuitKind::RemoteDisconnected ||
               kind == LanQuitKind::ConnectionLost || kind == LanQuitKind::RemotePlayCrashed ||
               kind == LanQuitKind::Generic;
    }

    // HDR, 1440p and 2160p are experimental: each is given up once per stream.
    bool fall_back(const char *stage) {
        const auto next = lan_video_fallback(profile);
        if (!next) return false;
        if (profile.hdr)
            app_log_text("lan", "hdr_fallback", std::string(" after=") + stage);
        else
            app_log_text("lan", "video_fallback", std::string(" height=1080 after=") + stage);
        profile = *next;
        return true;
    }

    void reset_session_flags() {
        quit_reason.store(-1);
        hdr_failed.store(false);
        stop_pending.store(false);
        hdr_colour_checked = false;
        hdr_frames_without_picture = 0;
    }

    // Prepares the next lower profile after a refused session; false if there
    // is none, it cannot be decoded, or the user left meanwhile.
    bool prepare_retry() {
        const bool hdr = profile.hdr;
        const char *stage =
            hdr_failed.load(std::memory_order_acquire) ? hdr_failed_stage : "session";
        if (!fall_back(stage)) return false;
        release_decoder();
        if (!prepare_decoder_with_fallback()) return false;
        set_status(hdr ? "HDR failed - retrying without HDR"
                       : "High resolution failed - retrying at 1080p");
        for (int i = 0; i < kFallbackWaitSteps && !cancelled.load(); ++i)
            SDL_Delay(kFallbackWaitStepMs);
        return !cancelled.load();
    }

    void run() {
        app_log("lan", "worker_started");
        if (!prepare_decoder_with_fallback()) {
            wipe(host);
            if (internet) internet->close();
            running.store(false, std::memory_order_release);
            return;
        }
        // INFO and above only: VERBOSE would hexdump the session request.
        chiaki_log_init(&log, CHIAKI_LOG_INFO | CHIAKI_LOG_WARNING | CHIAKI_LOG_ERROR,
                        internet ? chiaki_internet_log_event
                        : remote ? remote_log_event
                                 : chiaki_log_event,
                        this);
        run_session_with_audio();
        while (session_refused_before_video() && prepare_retry()) {
            reset_session_flags();
            run_session_with_audio();
        }
        wipe(host);
        release_decoder();
        // Closes the PSN session if no chiaki session took it over.
        if (internet) internet->close();
        running.store(false, std::memory_order_release);
        app_log("lan", "worker_finished");
    }

    // The data channel punch and chiaki_session_stop can take seconds.
    static void *run_internet_stop(void *user) {
        auto *self = static_cast<Impl *>(user);
        std::lock_guard<std::mutex> lock(self->mutex);
        if (self->session_live && self->session) {
            if (self->internet) self->internet->cancel();
            chiaki_session_stop(self->session);
        }
        return nullptr;
    }

    static void *run_thread(void *user) {
        static_cast<Impl *>(user)->run();
        return nullptr;
    }
};

LanStreamClient::LanStreamClient() : impl_(new Impl) {}

LanStreamClient::~LanStreamClient() {
    stop();
    impl_->release_decoder();
    if (impl_->audio_device) SDL_CloseAudioDevice(impl_->audio_device);
}

bool LanStreamClient::start(const LanHost &host, const LanStreamOptions &options) {
    const bool remote = options.remote && !options.internet;
    if (impl_->running.load() || (remote ? host.remote_host : host.host).empty()) return false;
    if (remote)
        app_log_text("lan", "start_requested", " remote=1");
    else
        app_log("lan", "start_requested");
    app_log("lan", "touchpad_touch", options.forward_touchpad_touch ? 1 : 0);
    repeated_video_warnings.store(0);
    if (impl_->worker_started) {
        chiaki_thread_join(&impl_->worker, nullptr);
        impl_->worker_started = false;
    }
    impl_->host = host;
    // Same session code either way: only the address chiaki connects to differs.
    if (remote) impl_->host.host = host.remote_host;
    impl_->remote = remote;
    impl_->internet = options.internet;
    impl_->internet_stopping.store(false);
    impl_->profile = options.video.width ? options.video
                                         : lan_video_profile(LanStreamSettings{}, host.ps5);
    app_log_text("lan", "video_profile", lan_video_profile_log_detail(impl_->profile));
    impl_->quit_reason.store(-1);
    impl_->login_pin.store(false);
    impl_->show_stream_stats = options.show_stream_stats;
    impl_->forward_touchpad_touch = options.forward_touchpad_touch;
    impl_->cancelled.store(false);
    impl_->first_video_logged.store(false);
    impl_->first_audio_logged.store(false);
    impl_->first_haptics_logged.store(false);
    impl_->reset_session_flags();
    impl_->exit_prompt.store(false);
    impl_->haptic_intensity.store(Strong);
    impl_->trigger_intensity.store(Strong);
    impl_->last_stats_poll_ms = 0;
    impl_->set_status("Starting Remote Play");
    if (!impl_->audio_device) {
        SDL_AudioSpec requested{};
        requested.freq = 48000;
        requested.format = AUDIO_S16SYS;
        requested.channels = 2;
        requested.samples = 1024;
        impl_->audio_device = SDL_OpenAudioDevice(nullptr, 0, &requested, nullptr, 0);
        if (impl_->audio_device) SDL_PauseAudioDevice(impl_->audio_device, 0);
    }
    impl_->running.store(true);
    if (chiaki_thread_create(&impl_->worker, Impl::run_thread, impl_.get()) != CHIAKI_ERR_SUCCESS) {
        app_log("lan", "worker_start_failed");
        wipe(impl_->host);
        impl_->internet.reset();  // still the caller's
        impl_->running.store(false);
        impl_->set_status("Could not start stream worker");
        return false;
    }
    impl_->worker_started = true;
    return true;
}

void LanStreamClient::stop() {
    if (impl_->worker_started) app_log("lan", "stop_requested");
    impl_->cancelled.store(true);
    if (impl_->internet) (void)Impl::run_internet_stop(impl_.get());
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (impl_->session_live && impl_->session) chiaki_session_stop(impl_->session);
    }
    if (impl_->worker_started) {
        chiaki_thread_join(&impl_->worker, nullptr);
        impl_->worker_started = false;
    }
    if (impl_->internet_stopper_started) {
        chiaki_thread_join(&impl_->internet_stopper, nullptr);
        impl_->internet_stopper_started = false;
    }
    impl_->internet.reset();
    impl_->running.store(false);
    (void)radio_input_set_vibration(0, 0);
    (void)radio_input_clear_trigger_effects();
    if (impl_->audio_device) SDL_ClearQueuedAudio(impl_->audio_device);
}

bool LanStreamClient::request_internet_stop() {
    if (!impl_->internet || !impl_->running.load()) return false;
    if (impl_->internet_stopping.exchange(true)) return true;
    app_log("lan", "internet_stop_requested");
    impl_->cancelled.store(true);
    impl_->internet_stopper_started =
        chiaki_thread_create(&impl_->internet_stopper, Impl::run_internet_stop, impl_.get()) ==
        CHIAKI_ERR_SUCCESS;
    if (!impl_->internet_stopper_started) impl_->internet_stopping.store(false);
    return impl_->internet_stopper_started;
}

bool LanStreamClient::internet_stop_pending() const { return impl_->internet_stopping.load(); }

bool LanStreamClient::request_rest_mode() {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->session_live || !impl_->session) return false;
    const bool sent = chiaki_session_goto_bed(impl_->session) == CHIAKI_ERR_SUCCESS;
    app_log("lan", "rest_mode_requested", sent ? 1 : 0);
    return sent;
}

bool LanStreamClient::show_exit_prompt(const std::string &text) {
    if (!impl_->running.load()) return false;
    std::lock_guard<std::mutex> lock(impl_->decoder_mutex);
    impl_->exit_prompt.store(true);
    const bool shown = impl_->video_decoder.start_loading(text);
    app_log("lan", "exit_prompt_shown", shown ? 1 : 0);
    if (!shown) impl_->exit_prompt.store(false);
    return shown;
}

bool LanStreamClient::active() const { return impl_->running.load(); }

void LanStreamClient::poll() {
    if (impl_->internet_stopping.load()) return;
    if (!impl_->stop_pending.exchange(false, std::memory_order_acq_rel)) return;
    if (request_internet_stop()) return;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->session_live && impl_->session) chiaki_session_stop(impl_->session);
}

int LanStreamClient::last_quit_reason() const { return impl_->quit_reason.load(); }

bool LanStreamClient::login_pin_requested() const { return impl_->login_pin.load(); }

std::string LanStreamClient::status() const {
    std::lock_guard<std::mutex> lock(impl_->status_mutex);
    return impl_->status_text;
}

void LanStreamClient::send_pad(const radio_input_pad_state_t &pad) {
    ChiakiControllerState state{};
    chiaki_controller_state_set_idle(&state);
    if (pad.connected) {
        const uint32_t map[][2] = {
            {0x4000, CHIAKI_CONTROLLER_BUTTON_CROSS},
            {0x2000, CHIAKI_CONTROLLER_BUTTON_MOON},
            {0x8000, CHIAKI_CONTROLLER_BUTTON_BOX},
            {0x1000, CHIAKI_CONTROLLER_BUTTON_PYRAMID},
            {0x10, CHIAKI_CONTROLLER_BUTTON_DPAD_UP},
            {0x40, CHIAKI_CONTROLLER_BUTTON_DPAD_DOWN},
            {0x80, CHIAKI_CONTROLLER_BUTTON_DPAD_LEFT},
            {0x20, CHIAKI_CONTROLLER_BUTTON_DPAD_RIGHT},
            {0x400, CHIAKI_CONTROLLER_BUTTON_L1},
            {0x800, CHIAKI_CONTROLLER_BUTTON_R1},
            {0x2, CHIAKI_CONTROLLER_BUTTON_L3},
            {0x4, CHIAKI_CONTROLLER_BUTTON_R3},
            {0x8, CHIAKI_CONTROLLER_BUTTON_OPTIONS},
            {0x1, CHIAKI_CONTROLLER_BUTTON_SHARE},
            {0x100000, CHIAKI_CONTROLLER_BUTTON_TOUCHPAD},
        };
        uint32_t buttons = pad.buttons;
        const bool ps_chord = radio_input_take_ps_chord(&buttons);
        for (const auto &entry : map)
            if (buttons & entry[0]) state.buttons |= entry[1];
        if (ps_chord) state.buttons |= CHIAKI_CONTROLLER_BUTTON_PS;
        state.l2_state = pad.left_trigger;
        state.r2_state = pad.right_trigger;
        state.left_x = stick(pad.left_x);
        state.left_y = stick(pad.left_y);
        state.right_x = stick(pad.right_x);
        state.right_y = stick(pad.right_y);
        log_touch_sample(pad);
        const uint8_t touch_count =
            radio_input_forwarded_touch_count(&pad, impl_->forward_touchpad_touch);
        for (uint8_t i = 0; i < touch_count && i < CHIAKI_CONTROLLER_TOUCHES_MAX; ++i) {
            state.touches[i].id = pad.touches[i].id;
            state.touches[i].x = console_touch_x(pad.touches[i].x, impl_->host.ps5);
            state.touches[i].y = console_touch_y(pad.touches[i].y, impl_->host.ps5);
        }
        state.gyro_x = pad.angular_velocity_x;
        state.gyro_y = pad.angular_velocity_y;
        state.gyro_z = pad.angular_velocity_z;
        state.accel_x = pad.acceleration_x;
        state.accel_y = pad.acceleration_y;
        state.accel_z = pad.acceleration_z;
        state.orient_x = pad.orientation_x;
        state.orient_y = pad.orientation_y;
        state.orient_z = pad.orientation_z;
        state.orient_w = pad.orientation_w;
    }
    if (impl_->internet_stopping.load()) return;  // the stopper may hold the mutex for long
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (!impl_->session_live || !impl_->session) return;
    chiaki_session_set_controller_state(impl_->session, &state);
    const uint64_t now_ms = SDL_GetTicks64();
    if (impl_->show_stream_stats &&
        (!impl_->last_stats_poll_ms || now_ms - impl_->last_stats_poll_ms >= kStatsPollMs)) {
        uint64_t rtt_us = 0, feedback_send_delay_us = 0, packets_received = 0, packets_lost = 0;
        chiaki_session_get_stream_stats_ex(impl_->session, &rtt_us, &feedback_send_delay_us,
                                           &packets_received, &packets_lost);
        impl_->video_decoder.update_stream_stats(rtt_us, feedback_send_delay_us,
                                                 packets_received, packets_lost);
        impl_->last_stats_poll_ms = now_ms;
    }
}

} // namespace lanplay
#endif
