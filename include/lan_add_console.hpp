// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// "Add a console" on the PS5: a sheet over the Consoles page where the user
// picks a discovered console (or types an address), the PSN account ID and the
// Link Device PIN. Pure logic; the keyboard, the worker and the drawing are
// injected, so all of it is host-tested.

#include "lan_host_import.hpp"
#include "lan_regist.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lanplay {

enum class AddField { Console, Account, Pin, Register };
enum class AddKey { Up, Down, Left, Right, Cross, Square, Circle };
enum class AddMessageKind { None, Busy, Error };

struct AddConsoleRow {
    std::string label;
    std::string value;
    bool focused = false;
    bool cycles = false;  // Left/Right choose another console
};

// What the sheet shows. Never holds the PIN or the account ID.
struct AddConsoleView {
    bool open = false;
    std::vector<AddConsoleRow> rows;
    std::string message;
    AddMessageKind kind = AddMessageKind::None;
    std::string cross_hint;
    std::string square_hint;  // empty: Square does nothing here
    std::string circle_hint;
};

// Discovered PS5 consoles that can be added: not registered (by MAC or
// address), not a PS4 and not this PS5.
std::vector<ConsoleSummary> addable_consoles(const std::vector<ConsoleSummary> &discovered,
                                             const std::vector<LanHost> &registered,
                                             std::string_view local_ip);

// "1234 5678" -> "12345678"; empty unless exactly eight digits are left.
std::string normalize_pin_text(std::string_view text);

class AddConsoleSheet;

struct AddConsoleHooks {
    std::function<std::string()> local_ip;
    std::function<std::vector<ConsoleSummary>()> candidates;  // addable_consoles()
    // The account of the PSN sign-in ("Play over PSN"); nullopt when there is
    // none, and then the account ID is typed.
    std::function<std::optional<PsnAccountId>()> saved_account;
    std::function<RegistStart(const RegistRequest &)> start_regist;
    std::function<void()> cancel_regist;
    std::function<RegistStatus()> regist_status;
    // Opens the on-screen keyboard; the answer goes to sheet.keyboard_text().
    std::function<bool(AddField field, const std::string &initial, AddConsoleSheet &sheet)>
        open_keyboard;
    std::function<bool()> keyboard_busy;
    // True while the phone page offers the PSN sign-in ("Play over PSN" is on).
    std::function<bool()> phone_signin;
};

class AddConsoleSheet {
public:
    explicit AddConsoleSheet(AddConsoleHooks hooks);
    ~AddConsoleSheet();
    AddConsoleSheet(const AddConsoleSheet &) = delete;
    AddConsoleSheet &operator=(const AddConsoleSheet &) = delete;

    bool is_open() const { return open_; }
    void open(uint64_t now_ms);
    // Closes the sheet and wipes the PIN and the typed account ID.
    void close();
    void handle(AddKey key, uint64_t now_ms);
    void keyboard_text(const char *text);
    // Once per frame while the app runs.
    void poll(uint64_t now_ms);
    AddConsoleView view() const;

private:
    void refresh_candidates(uint64_t now_ms);
    void cycle_console(int direction);
    void edit(AddField field);
    void submit();
    void apply_text();
    void set_message(AddMessageKind kind, std::string message);
    bool manual() const { return choice_.empty(); }
    std::string address() const { return manual() ? typed_address_ : choice_; }
    std::string console_text() const;
    std::string account_text() const;
    std::optional<PsnAccountId> saved() const;
    void wipe();

    AddConsoleHooks hooks_;
    bool open_ = false;
    AddField focus_ = AddField::Console;
    std::vector<ConsoleSummary> candidates_;
    std::string choice_;  // address of the chosen candidate; empty = typed address
    std::string typed_address_;
    bool console_touched_ = false;
    std::optional<PsnAccountId> typed_account_;
    std::string pin_;
    std::string message_;
    AddMessageKind kind_ = AddMessageKind::None;
    bool registering_ = false;
    unsigned attempt_ = 0;
    bool keyboard_open_ = false;
    AddField keyboard_field_ = AddField::Console;
    std::optional<std::string> keyboard_answer_;
    uint64_t ignore_keys_until_ms_ = 0;
    uint64_t candidates_at_ms_ = 0;
};

#if CLOUDPLAY_PS5
// Fills in open_keyboard and keyboard_busy with the native on-screen keyboard.
void use_ps5_keyboard(AddConsoleHooks &hooks, bool available);
#endif

} // namespace lanplay
