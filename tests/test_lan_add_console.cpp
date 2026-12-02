// SPDX-License-Identifier: GPL-3.0-or-later
// The "Add a console" sheet with a fake keyboard and registration worker.
#include "lan_add_console.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

using namespace lanplay;

namespace {

const char *kAccountText = "AQIDBAUGBwg=";
const PsnAccountId kAccount{1, 2, 3, 4, 5, 6, 7, 8};
const PsnAccountId kSaved{8, 7, 6, 5, 4, 3, 2, 1};

bool contains(const std::string &text, const std::string &needle) {
    return text.find(needle) != std::string::npos;
}

ConsoleSummary summary(const char *name, const char *mac, const char *host, bool ps5 = true) {
    return {name, mac, host, ps5, "ready"};
}

struct Fake {
    std::string local_ip = "192.168.1.215";
    std::vector<ConsoleSummary> candidates{
        summary("PS5-STOCK", "ae:f1:0c:36:5b:ca", "192.168.1.223"),
        summary("PS5-DEN", "ae:f1:0c:36:5b:cb", "192.168.1.224")};
    std::optional<PsnAccountId> saved;
    RegistStart next_start = RegistStart::Started;
    RegistStatus status;
    std::vector<RegistRequest> started;
    int cancels = 0;
    bool keyboard_works = true;
    bool keyboard_busy = false;
    std::optional<AddField> asked;
    std::string initial;
    uint64_t now = 1000;

    AddConsoleHooks hooks() {
        AddConsoleHooks h;
        h.local_ip = [this] { return local_ip; };
        h.candidates = [this] { return candidates; };
        h.saved_account = [this] { return saved; };
        h.start_regist = [this](const RegistRequest &request) {
            started.push_back(request);
            if (next_start == RegistStart::Started) {
                ++status.attempt;
                status.state = RegistState::Running;
                status.message = "Registering...";
            } else {
                status.state = RegistState::Failed;
                status.message = "Refused for a reason";
            }
            return next_start;
        };
        h.cancel_regist = [this] { ++cancels; };
        h.regist_status = [this] { return status; };
        h.open_keyboard = [this](AddField field, const std::string &text, AddConsoleSheet &) {
            if (!keyboard_works) return false;
            asked = field;
            initial = text;
            keyboard_busy = true;
            return true;
        };
        h.keyboard_busy = [this] { return keyboard_busy; };
        return h;
    }

    void press(AddConsoleSheet &sheet, AddKey key) {
        now += 1000;
        sheet.handle(key, now);
    }
    void poll(AddConsoleSheet &sheet) {
        now += 1000;
        sheet.poll(now);
    }
    // Answers the open keyboard.
    void answer(AddConsoleSheet &sheet, const char *text) {
        assert(keyboard_busy);
        keyboard_busy = false;
        sheet.keyboard_text(text);
        poll(sheet);
    }
    void focus(AddConsoleSheet &sheet, AddField field) {
        for (int i = 0; i < 4; ++i) {
            if (sheet.view().rows[static_cast<size_t>(field)].focused) return;
            press(sheet, AddKey::Down);
        }
        assert(sheet.view().rows[static_cast<size_t>(field)].focused);
    }
    void type(AddConsoleSheet &sheet, AddField field, const char *text) {
        focus(sheet, field);
        press(sheet, AddKey::Cross);
        assert(asked == field);
        answer(sheet, text);
    }
};

std::string all_text(const AddConsoleView &view) {
    std::string text = view.message + view.cross_hint + view.square_hint + view.circle_hint;
    for (const AddConsoleRow &row : view.rows) text += "\n" + row.label + "=" + row.value;
    return text;
}

void lists_only_addable_consoles() {
    LanHost known;
    known.mac = {0xae, 0xf1, 0x0c, 0x36, 0x5b, 0xca};
    known.host = "192.168.1.9";
    LanHost same_address;
    same_address.mac = {1, 2, 3, 4, 5, 6};
    same_address.host = "192.168.1.60";
    const auto found = addable_consoles(
        {summary("known", "ae:f1:0c:36:5b:ca", "192.168.1.223"),
         summary("address", "aa:aa:aa:aa:aa:01", "192.168.1.60"),
         summary("ps4", "aa:aa:aa:aa:aa:02", "192.168.1.61", false),
         summary("self", "aa:aa:aa:aa:aa:03", "192.168.1.215"),
         summary("new", "aa:aa:aa:aa:aa:04", "192.168.1.62")},
        {known, same_address}, "192.168.1.215");
    assert(found.size() == 1 && found[0].nickname == "new");
}

void accepts_typed_account_ids() {
    assert(parse_account_text(" AQIDBAUGBwg= ") == kAccount);
    assert(parse_account_text("578437695752307201") == kAccount);
    assert(parse_account_text(" 000000000001 ") == (PsnAccountId{1, 0, 0, 0, 0, 0, 0, 0}));
    assert(parse_account_text("18446744073709551615") ==
           (PsnAccountId{255, 255, 255, 255, 255, 255, 255, 255}));
    for (const char *bad : {"", "12345", "18446744073709551616", "123456789012345678901",
                            "AQIDBAUG", "AQIDBAUGBwh="})
        assert(!parse_account_text(bad));
    // Eleven digits are base64 text, not a number.
    assert(parse_account_text("12345678904") == decode_psn_account_id("12345678904"));
}

void normalizes_pins() {
    assert(normalize_pin_text(" 1234 5678 ") == "12345678");
    assert(normalize_pin_text("0123-4567") == "01234567");
    assert(normalize_pin_text("1234567").empty() && normalize_pin_text("123456789").empty());
    assert(normalize_pin_text("1234567a").empty() && normalize_pin_text("").empty());
}

void registers_a_discovered_console() {
    Fake fake;
    AddConsoleSheet sheet(fake.hooks());
    assert(!sheet.is_open() && !sheet.view().open);
    sheet.open(fake.now);
    AddConsoleView view = sheet.view();
    assert(view.open && view.rows.size() == 4 && view.rows[0].focused && view.rows[0].cycles);
    assert(contains(view.rows[0].value, "PS5-STOCK") && contains(view.rows[0].value, "192.168.1.223"));
    assert(view.rows[1].value == "Not set" && view.rows[2].value == "Not set");

    fake.press(sheet, AddKey::Right);
    assert(contains(sheet.view().rows[0].value, "PS5-DEN"));
    fake.press(sheet, AddKey::Right);
    assert(contains(sheet.view().rows[0].value, "IP address"));
    fake.press(sheet, AddKey::Right);
    assert(contains(sheet.view().rows[0].value, "PS5-STOCK"));
    fake.press(sheet, AddKey::Left);
    fake.press(sheet, AddKey::Left);
    assert(contains(sheet.view().rows[0].value, "PS5-DEN"));

    fake.type(sheet, AddField::Account, "578437695752307201");
    assert(fake.initial.empty());
    fake.type(sheet, AddField::Pin, "0123 4567");
    view = sheet.view();
    assert(view.rows[1].value == "Entered" && contains(view.rows[2].value, "\xE2\x80\xA2"));
    assert(!contains(all_text(view), "0123") && !contains(all_text(view), "57843"));

    fake.focus(sheet, AddField::Register);
    fake.press(sheet, AddKey::Cross);
    assert(fake.started.size() == 1);
    assert(fake.started[0].host == "192.168.1.224" && fake.started[0].pin == 1234567);
    assert(fake.started[0].psn_account_id == kAccount);
    fake.poll(sheet);
    view = sheet.view();
    assert(view.kind == AddMessageKind::Busy && view.message == "Registering...");
    assert(!contains(all_text(view), kAccountText));
    // Keys do not edit anything while it runs; Circle cancels.
    fake.asked.reset();
    fake.press(sheet, AddKey::Up);
    fake.press(sheet, AddKey::Cross);
    assert(!fake.asked && fake.started.size() == 1);
    fake.status.state = RegistState::Saving;
    fake.poll(sheet);
    assert(sheet.is_open());
    fake.status.state = RegistState::Done;
    fake.poll(sheet);
    assert(!sheet.is_open());
    // Reopened: nothing is left over.
    sheet.open(fake.now);
    assert(sheet.view().rows[1].value == "Not set" && sheet.view().rows[2].value == "Not set");
}

void registers_a_typed_address() {
    Fake fake;
    fake.candidates.clear();
    fake.saved = kSaved;
    AddConsoleSheet sheet(fake.hooks());
    sheet.open(fake.now);
    assert(!sheet.view().rows[0].cycles);
    assert(sheet.view().rows[1].value == "Saved account");
    fake.type(sheet, AddField::Console, "not an address");
    assert(sheet.view().kind == AddMessageKind::Error);
    fake.type(sheet, AddField::Console, " 192.168.1.50 ");
    assert(contains(sheet.view().rows[0].value, "192.168.1.50"));
    assert(sheet.view().kind == AddMessageKind::None);
    fake.type(sheet, AddField::Pin, "12345678");
    fake.focus(sheet, AddField::Register);
    fake.press(sheet, AddKey::Cross);
    assert(fake.started.size() == 1 && fake.started[0].host == "192.168.1.50");
    assert(fake.started[0].psn_account_id == kSaved);
}

void typed_account_wins_until_square() {
    Fake fake;
    fake.saved = kSaved;
    AddConsoleSheet sheet(fake.hooks());
    sheet.open(fake.now);
    fake.focus(sheet, AddField::Account);
    assert(sheet.view().square_hint.empty());
    fake.type(sheet, AddField::Account, "bad");
    assert(sheet.view().kind == AddMessageKind::Error && sheet.view().rows[1].value == "Saved account");
    fake.type(sheet, AddField::Account, kAccountText);
    assert(sheet.view().rows[1].value == "Entered" && !sheet.view().square_hint.empty());
    fake.press(sheet, AddKey::Square);
    assert(sheet.view().rows[1].value == "Saved account" && sheet.view().square_hint.empty());
}

void refuses_incomplete_forms_and_itself() {
    Fake fake;
    AddConsoleSheet sheet(fake.hooks());
    sheet.open(fake.now);
    auto submit = [&] {
        fake.focus(sheet, AddField::Register);
        fake.press(sheet, AddKey::Cross);
        assert(fake.started.empty());
        assert(sheet.view().kind == AddMessageKind::Error);
    };
    submit();  // no account: the sheet moves there
    assert(sheet.view().rows[1].focused);
    fake.type(sheet, AddField::Account, kAccountText);
    submit();  // no PIN
    assert(sheet.view().rows[2].focused);
    fake.type(sheet, AddField::Pin, "1234");
    assert(sheet.view().kind == AddMessageKind::Error && sheet.view().rows[2].value == "Not set");
    fake.type(sheet, AddField::Pin, "12345678");

    fake.focus(sheet, AddField::Console);
    fake.press(sheet, AddKey::Left);  // back to "type an address"
    submit();
    assert(sheet.view().rows[0].focused);
    fake.type(sheet, AddField::Console, "192.168.1.215");
    assert(sheet.view().message == kSelfHostMessage);
    submit();
    fake.type(sheet, AddField::Console, "127.0.0.1");
    assert(sheet.view().kind == AddMessageKind::Error);
    // A discovered console that turns out to be this PS5 (address learned late).
    fake.local_ip.clear();
    fake.focus(sheet, AddField::Console);
    fake.press(sheet, AddKey::Right);
    fake.local_ip = "192.168.1.223";
    submit();
    assert(sheet.view().message == kSelfHostMessage);
}

// The default build has no PSN sign-in and no saved account: only a typed ID.
void typed_account_only_without_signin() {
    Fake fake;
    AddConsoleHooks hooks = fake.hooks();
    hooks.saved_account = nullptr;
    hooks.phone_signin = false;
    AddConsoleSheet sheet(std::move(hooks));
    sheet.open(fake.now);
    assert(sheet.view().rows[1].value == "Not set");
    fake.focus(sheet, AddField::Register);
    fake.press(sheet, AddKey::Cross);
    const std::string refused = all_text(sheet.view());
    assert(fake.started.empty() && sheet.view().rows[1].focused);
    assert(!contains(refused, "sign in") && !contains(refused, "Sign in") &&
           !contains(refused, "Saved") && !contains(refused, "saved"));
    fake.press(sheet, AddKey::Square);  // nothing to switch back to
    fake.type(sheet, AddField::Account, kAccountText);
    assert(sheet.view().rows[1].value == "Entered" && sheet.view().square_hint.empty());
    fake.type(sheet, AddField::Pin, "12345678");
    fake.press(sheet, AddKey::Cross);
    assert(fake.started.size() == 1 && fake.started[0].psn_account_id == kAccount);
}

void mentions_the_phone_signin_only_when_offered() {
    Fake fake;
    AddConsoleHooks hooks = fake.hooks();
    hooks.phone_signin = true;
    AddConsoleSheet sheet(std::move(hooks));
    sheet.open(fake.now);
    fake.focus(sheet, AddField::Register);
    fake.press(sheet, AddKey::Cross);
    assert(contains(sheet.view().message, "sign in on the phone page"));
}

void reports_refusals_and_failures() {
    Fake fake;
    fake.saved = kSaved;
    AddConsoleSheet sheet(fake.hooks());
    sheet.open(fake.now);
    const auto submit = [&] {
        fake.type(sheet, AddField::Pin, "12345678");
        fake.focus(sheet, AddField::Register);
        fake.press(sheet, AddKey::Cross);
    };
    for (const RegistStart refused :
         {RegistStart::AlreadyRegistered, RegistStart::Full, RegistStart::Failed}) {
        fake.next_start = refused;
        submit();
        assert(sheet.view().kind == AddMessageKind::Error &&
               sheet.view().message == "Refused for a reason");
    }
    fake.next_start = RegistStart::Busy;
    submit();
    assert(contains(sheet.view().message, "already running"));

    fake.next_start = RegistStart::Started;
    submit();
    fake.status.state = RegistState::Failed;
    fake.status.message = "Wrong or expired PIN.";
    fake.poll(sheet);
    AddConsoleView view = sheet.view();
    assert(view.open && view.kind == AddMessageKind::Error && view.message == "Wrong or expired PIN.");
    // The used PIN is gone, the rest of the form stays.
    assert(view.rows[2].value == "Not set" && view.rows[2].focused);
    assert(contains(view.rows[0].value, "PS5-STOCK"));

    submit();
    fake.press(sheet, AddKey::Circle);
    assert(fake.cancels == 1 && sheet.is_open());
    fake.status.state = RegistState::Canceled;
    fake.status.message = "Registration canceled.";
    fake.poll(sheet);
    assert(sheet.view().message == "Registration canceled." && sheet.is_open());

    // Someone else's attempt (the phone page) does not end this one.
    submit();
    ++fake.status.attempt;
    fake.status.state = RegistState::Done;
    fake.poll(sheet);
    assert(sheet.is_open() && sheet.view().kind == AddMessageKind::Error);
    fake.press(sheet, AddKey::Circle);
    assert(!sheet.is_open());
}

void ignores_keys_around_the_keyboard() {
    Fake fake;
    AddConsoleSheet sheet(fake.hooks());
    sheet.open(fake.now);
    fake.focus(sheet, AddField::Pin);
    fake.press(sheet, AddKey::Cross);
    fake.press(sheet, AddKey::Circle);  // meant for the keyboard
    fake.press(sheet, AddKey::Down);
    assert(sheet.is_open() && sheet.view().rows[2].focused);
    fake.keyboard_busy = false;  // closed without an answer
    fake.poll(sheet);
    sheet.handle(AddKey::Circle, fake.now + 10);  // the same press, seen late
    assert(sheet.is_open());
    fake.press(sheet, AddKey::Cross);
    assert(fake.keyboard_busy);  // can be opened again
    fake.answer(sheet, "12345678");
    assert(sheet.view().rows[2].focused || sheet.view().rows[3].focused);

    fake.keyboard_works = false;
    fake.focus(sheet, AddField::Account);
    fake.press(sheet, AddKey::Cross);
    assert(sheet.view().kind == AddMessageKind::Error && contains(sheet.view().message, "keyboard"));
    fake.press(sheet, AddKey::Circle);
    assert(!sheet.is_open());
    sheet.keyboard_text("87654321");  // late answer for a closed sheet
    sheet.open(fake.now);
    fake.poll(sheet);
    assert(sheet.view().rows[2].value == "Not set");
    assert(sheet.view().message.empty());
}

void follows_discovery() {
    Fake fake;
    fake.candidates.clear();
    AddConsoleSheet sheet(fake.hooks());
    sheet.open(fake.now);
    assert(contains(sheet.view().rows[0].value, "IP address"));
    // The first console found is offered while the user has not chosen yet.
    fake.candidates = {summary("PS5-LATE", "aa:aa:aa:aa:aa:05", "192.168.1.70")};
    fake.poll(sheet);
    assert(contains(sheet.view().rows[0].value, "PS5-LATE"));
    // A chosen console stays when it misses a few replies, or gets a new address.
    fake.press(sheet, AddKey::Right);
    fake.press(sheet, AddKey::Right);
    fake.candidates.clear();
    fake.poll(sheet);
    assert(contains(sheet.view().rows[0].value, "192.168.1.70"));
    // A user who chose to type an address is left alone.
    fake.press(sheet, AddKey::Right);
    fake.candidates = {summary("PS5-LATE", "aa:aa:aa:aa:aa:05", "192.168.1.70")};
    fake.poll(sheet);
    assert(contains(sheet.view().rows[0].value, "IP address"));
}

} // namespace

int main() {
    lists_only_addable_consoles();
    normalizes_pins();
    accepts_typed_account_ids();
    registers_a_discovered_console();
    registers_a_typed_address();
    typed_account_wins_until_square();
    refuses_incomplete_forms_and_itself();
    typed_account_only_without_signin();
    mentions_the_phone_signin_only_when_offered();
    reports_refusals_and_failures();
    ignores_keys_around_the_keyboard();
    follows_discovery();
    std::puts("test_lan_add_console: ok");
    return 0;
}
