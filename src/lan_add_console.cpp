// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_add_console.hpp"

#include "app_log.hpp"

#include <algorithm>
#include <utility>

namespace lanplay {
namespace {

constexpr uint64_t kCandidatesRefreshMs = 500;
// A press that closes the system keyboard may reach the app a little later.
constexpr uint64_t kKeyboardGuardMs = 250;
constexpr int kFieldCount = 4;
constexpr int kSelfHostRefusedOnSheet = 4;  // app_log self_host_refused: where it was refused

constexpr const char *kHiddenPin =
    "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2 "
    "\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2";

AddField step(AddField field, int direction) {
    // Wraps, like the Settings rows.
    return static_cast<AddField>((static_cast<int>(field) + direction + kFieldCount) % kFieldCount);
}

// Overwrites the characters (also past size(): a moved-from string may keep
// them), then empties the string. For the PIN and typed account IDs.
void wipe_text(std::string &text) {
    text.resize(text.capacity());
    volatile char *bytes = text.data();
    for (size_t i = 0; i < text.size(); ++i) bytes[i] = 0;
    text.clear();
}

bool is_separator(char ch) {
    return ch == ' ' || ch == '-' || ch == '\t' || ch == '\n' || ch == '\r';
}

} // namespace

std::vector<ConsoleSummary> addable_consoles(const std::vector<ConsoleSummary> &discovered,
                                             const std::vector<LanHost> &registered,
                                             std::string_view local_ip) {
    std::vector<ConsoleSummary> out;
    for (const ConsoleSummary &console : discovered) {
        const bool known = std::any_of(
            registered.begin(), registered.end(), [&](const LanHost &host) {
                return host.host == console.host || format_mac(host.mac) == console.mac;
            });
        if (known || !console.ps5 || is_self_address(console.host, local_ip)) continue;
        out.push_back(console);
    }
    return out;
}

std::string normalize_pin_text(std::string_view text) {
    std::string digits;
    for (const char ch : text)
        if (!is_separator(ch)) digits += ch;
    return parse_regist_pin(digits) ? digits : std::string();
}

AddConsoleSheet::AddConsoleSheet(AddConsoleHooks hooks) : hooks_(std::move(hooks)) {}

AddConsoleSheet::~AddConsoleSheet() { wipe(); }

void AddConsoleSheet::wipe() {
    wipe_text(pin_);
    if (typed_account_) typed_account_->fill(0);
    typed_account_.reset();
    if (keyboard_answer_) wipe_text(*keyboard_answer_);
    keyboard_answer_.reset();
}

void AddConsoleSheet::set_message(AddMessageKind kind, std::string message) {
    kind_ = kind;
    message_ = std::move(message);
}

void AddConsoleSheet::open(uint64_t now_ms) {
    close();
    open_ = true;
    focus_ = AddField::Console;
    candidates_.clear();
    choice_.clear();
    typed_address_.clear();
    console_touched_ = false;
    ignore_keys_until_ms_ = 0;
    set_message(AddMessageKind::None, {});
    refresh_candidates(now_ms);
}

void AddConsoleSheet::close() {
    open_ = false;
    registering_ = false;
    keyboard_open_ = false;
    wipe();
}

void AddConsoleSheet::refresh_candidates(uint64_t now_ms) {
    candidates_at_ms_ = now_ms;
    std::vector<ConsoleSummary> fresh = hooks_.candidates();
    const auto by_address = [&](const ConsoleSummary &console) { return console.host == choice_; };
    const auto chosen = std::find_if(candidates_.begin(), candidates_.end(), by_address);
    // A chosen console stays while it misses a few discovery replies.
    if (chosen != candidates_.end() && std::none_of(fresh.begin(), fresh.end(), by_address))
        fresh.push_back(*chosen);
    candidates_ = std::move(fresh);
    if (!console_touched_ && choice_.empty() && typed_address_.empty() && !candidates_.empty())
        choice_ = candidates_.front().host;
}

// Left/Right: the discovered consoles, then "type an address".
void AddConsoleSheet::cycle_console(int direction) {
    const int count = static_cast<int>(candidates_.size()) + 1;
    int at = count - 1;
    for (int i = 0; i + 1 < count; ++i)
        if (!choice_.empty() && candidates_[static_cast<size_t>(i)].host == choice_) at = i;
    at = (at + direction + count) % count;
    console_touched_ = true;
    choice_ = at + 1 == count ? std::string() : candidates_[static_cast<size_t>(at)].host;
    set_message(AddMessageKind::None, {});
}

void AddConsoleSheet::edit(AddField field) {
    if (field == AddField::Console && !manual()) {
        cycle_console(1);
        return;
    }
    set_message(AddMessageKind::None, {});
    keyboard_field_ = field;
    // Only the address is offered for editing; secrets are typed afresh.
    const std::string initial = field == AddField::Console ? typed_address_ : std::string();
    keyboard_open_ = hooks_.open_keyboard && hooks_.open_keyboard(field, initial, *this);
    if (!keyboard_open_)
        set_message(AddMessageKind::Error, "The on-screen keyboard is not available.");
}

void AddConsoleSheet::submit() {
    RegistRequest request;
    request.host = address();
    if (!is_lan_ipv4(request.host)) {
        focus_ = AddField::Console;
        set_message(AddMessageKind::Error, "Choose a console or enter its IPv4 address.");
        return;
    }
    if (is_self_address(request.host, hooks_.local_ip())) {
        focus_ = AddField::Console;
        set_message(AddMessageKind::Error, kSelfHostMessage);
        cloudplay::app_log("lan", "self_host_refused", kSelfHostRefusedOnSheet);
        return;
    }
    const std::optional<PsnAccountId> account =
        typed_account_ ? typed_account_ : saved();
    if (!account) {
        focus_ = AddField::Account;
        set_message(AddMessageKind::Error,
                    hooks_.phone_signin && hooks_.phone_signin()
                        ? "Enter the PSN account ID, or sign in on the phone page to fill it in."
                        : "Enter the PSN account ID of the user signed in on that console.");
        return;
    }
    request.psn_account_id = *account;
    const std::optional<uint32_t> pin = parse_regist_pin(pin_);
    if (!pin) {
        focus_ = AddField::Pin;
        set_message(AddMessageKind::Error, "Enter the 8-digit PIN of the Link Device screen.");
        return;
    }
    request.pin = *pin;
    const RegistStart result = hooks_.start_regist(request);
    request.pin = 0;
    request.psn_account_id.fill(0);
    if (result == RegistStart::Started) {
        registering_ = true;
        attempt_ = hooks_.regist_status().attempt;
        set_message(AddMessageKind::Busy, hooks_.regist_status().message);
    } else if (result == RegistStart::Busy) {
        set_message(AddMessageKind::Error,
                    "A registration is already running. Wait for it to finish.");
    } else {
        set_message(AddMessageKind::Error, hooks_.regist_status().message);
    }
}

void AddConsoleSheet::handle(AddKey key, uint64_t now_ms) {
    if (!open_ || keyboard_open_ || now_ms < ignore_keys_until_ms_) return;
    if (registering_) {
        if (key == AddKey::Circle) hooks_.cancel_regist();
        return;
    }
    switch (key) {
    case AddKey::Up: focus_ = step(focus_, -1); break;
    case AddKey::Down: focus_ = step(focus_, 1); break;
    case AddKey::Left:
    case AddKey::Right:
        if (focus_ == AddField::Console) cycle_console(key == AddKey::Left ? -1 : 1);
        break;
    case AddKey::Cross:
        if (focus_ == AddField::Register) submit();
        else edit(focus_);
        break;
    case AddKey::Square:
        if (focus_ == AddField::Account && typed_account_ && saved()) {
            typed_account_->fill(0);
            typed_account_.reset();
        }
        break;
    case AddKey::Circle: close(); break;
    }
}

void AddConsoleSheet::keyboard_text(const char *text) {
    if (!open_ || !keyboard_open_ || !text) return;
    if (keyboard_answer_) wipe_text(*keyboard_answer_);
    keyboard_answer_ = text;
}

void AddConsoleSheet::apply_text() {
    std::string text = std::move(*keyboard_answer_);
    wipe_text(*keyboard_answer_);
    keyboard_answer_.reset();
    switch (keyboard_field_) {
    case AddField::Console: {
        const std::optional<std::string> address = normalize_host_ipv4(text);
        if (!address || !is_lan_ipv4(*address)) {
            set_message(AddMessageKind::Error, "That is not an IPv4 address like 192.168.1.50.");
        } else if (is_self_address(*address, hooks_.local_ip())) {
            set_message(AddMessageKind::Error, kSelfHostMessage);
            cloudplay::app_log("lan", "self_host_refused", kSelfHostRefusedOnSheet);
        } else {
            typed_address_ = *address;
            console_touched_ = true;
        }
        break;
    }
    case AddField::Account:
        if (const auto account = parse_account_text(text)) {
            typed_account_ = account;
        } else {
            set_message(AddMessageKind::Error,
                        "The PSN account ID is 12 base64 characters ending in =, or the numeric "
                        "account ID.");
        }
        break;
    case AddField::Pin: {
        std::string pin = normalize_pin_text(text);
        if (pin.empty()) {
            set_message(AddMessageKind::Error, "The PIN is the 8 digits on the Link Device screen.");
        } else {
            wipe_text(pin_);
            pin_ = pin;
            focus_ = AddField::Register;
        }
        wipe_text(pin);
        break;
    }
    case AddField::Register: break;
    }
    wipe_text(text);
}

void AddConsoleSheet::poll(uint64_t now_ms) {
    if (!open_) return;
    if (keyboard_open_ && (keyboard_answer_ || !hooks_.keyboard_busy())) {
        keyboard_open_ = false;
        ignore_keys_until_ms_ = now_ms + kKeyboardGuardMs;
        if (keyboard_answer_) apply_text();
    }
    if (registering_) {
        const RegistStatus status = hooks_.regist_status();
        const bool mine = status.attempt == attempt_;
        if (mine && (status.state == RegistState::Running || status.state == RegistState::Saving)) {
            set_message(AddMessageKind::Busy, status.message);
            return;
        }
        if (mine && status.state == RegistState::Done) {
            close();  // the "Console added" toast says the rest
            return;
        }
        registering_ = false;
        // A PIN is good for one attempt at most: ask for a fresh one.
        wipe_text(pin_);
        focus_ = AddField::Pin;
        set_message(AddMessageKind::Error, mine && !status.message.empty()
                                               ? status.message
                                               : "Registration did not finish. Try again.");
    }
    if (now_ms - candidates_at_ms_ >= kCandidatesRefreshMs) refresh_candidates(now_ms);
}

std::string AddConsoleSheet::console_text() const {
    for (const ConsoleSummary &console : candidates_)
        if (!choice_.empty() && console.host == choice_)
            return (console.nickname.empty() ? std::string("PS5 console") : console.nickname) +
                   " \xC2\xB7 " + console.host;
    if (!choice_.empty()) return choice_;
    return typed_address_.empty() ? "Enter an IP address" : typed_address_;
}

std::string AddConsoleSheet::account_text() const {
    if (typed_account_) return "Entered";
    return saved() ? "PSN sign-in" : "Not set";
}

std::optional<PsnAccountId> AddConsoleSheet::saved() const {
    return hooks_.saved_account ? hooks_.saved_account() : std::nullopt;
}

AddConsoleView AddConsoleSheet::view() const {
    AddConsoleView view;
    if (!open_) return view;
    view.open = true;
    view.message = message_;
    view.kind = kind_;
    const auto row = [&](AddField field, const char *label, std::string value) {
        view.rows.push_back(AddConsoleRow{label, std::move(value), focus_ == field, false});
    };
    row(AddField::Console, "Console", console_text());
    view.rows.back().cycles = !candidates_.empty();
    row(AddField::Account, "PSN account ID", account_text());
    row(AddField::Pin, "PIN", pin_.empty() ? "Not set" : kHiddenPin);
    row(AddField::Register, "Register console", {});
    if (registering_) {
        view.circle_hint = "Cancel";
        return view;
    }
    view.circle_hint = "Close";
    view.cross_hint = focus_ == AddField::Register             ? "Register"
                      : focus_ == AddField::Console && !manual() ? "Next"
                                                                 : "Enter";
    if (focus_ == AddField::Account && typed_account_ && saved())
        view.square_hint = "Use the PSN sign-in";
    return view;
}

} // namespace lanplay

#if CLOUDPLAY_PS5
#include "radio_ime.hpp"

namespace lanplay {
namespace {

void sheet_text_entered(const char *text, void *user) {
    if (user) static_cast<AddConsoleSheet *>(user)->keyboard_text(text);
}

} // namespace

void use_ps5_keyboard(AddConsoleHooks &hooks, bool available) {
    hooks.keyboard_busy = [] { return radio_ime_busy(); };
    hooks.open_keyboard = [available](AddField field, const std::string &initial,
                                      AddConsoleSheet &sheet) {
        if (!available) return false;
        switch (field) {
        case AddField::Console:
            return radio_ime_request(initial.c_str(), "Console IP address", "192.168.1.50",
                                     sheet_text_entered, &sheet);
        case AddField::Account:
            return radio_ime_request_code("PSN account ID", "AbCdEfGhIjk= or the numeric ID",
                                          sheet_text_entered, &sheet);
        case AddField::Pin:
            return radio_ime_request_code("PIN from the Link Device screen", "12345678",
                                          sheet_text_entered, &sheet);
        case AddField::Register: break;
        }
        return false;
    };
}

} // namespace lanplay
#endif
