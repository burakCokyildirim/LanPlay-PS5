// SPDX-License-Identifier: GPL-3.0-or-later
#include "lan_internet_play.hpp"
#include "storage_io.hpp"

#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>

using namespace lanplay;

namespace {

constexpr const char *kActive = "2999-01-01 00:00:00 GMT+0";
constexpr const char *kAccount = "AQIDBAUGBwg=";

// Lets a test hold a step of the attempt.
class Gate {
public:
    void hold() {
        std::unique_lock<std::mutex> lock(mutex_);
        reached_ = true;
        changed_.notify_all();
        changed_.wait(lock, [this] { return open_; });
    }
    void wait_reached() {
        std::unique_lock<std::mutex> lock(mutex_);
        changed_.wait(lock, [this] { return reached_; });
    }
    void open() {
        std::lock_guard<std::mutex> lock(mutex_);
        open_ = true;
        changed_.notify_all();
    }

private:
    std::mutex mutex_;
    std::condition_variable changed_;
    bool reached_ = false;
    bool open_ = false;
};

struct Record {
    std::mutex mutex;
    std::vector<std::string> calls;
    std::atomic<int> closed{0};
    std::atomic<int> cancels{0};
    void add(const char *name) {
        std::lock_guard<std::mutex> lock(mutex);
        calls.emplace_back(name);
    }
    std::string text() {
        std::lock_guard<std::mutex> lock(mutex);
        std::string result;
        for (const std::string &call : calls) result += (result.empty() ? "" : " ") + call;
        return result;
    }
};

struct Script {
    bool dns = true;
    PsnStep list = PsnStep::Ok;
    PsnStep gateway = PsnStep::Ok;
    PsnStep create = PsnStep::Ok;
    PsnStep offer = PsnStep::Ok;
    PsnStep start = PsnStep::Ok;
    PsnStep punch = PsnStep::Ok;
    bool can_open = true;
    std::vector<PsnDevice> devices;
    std::function<void()> on_create;
    std::function<void()> on_punch;
    std::function<void()> on_cancel;
};

class FakeLink final : public PsnLink {
public:
    FakeLink(Record &record, const Script &script) : record_(record), script_(script) {}
    ~FakeLink() override { close(); }
    PsnStep discover_gateway() override { record_.add("gateway"); return script_.gateway; }
    PsnStep create() override {
        record_.add("create");
        if (script_.on_create) script_.on_create();
        return script_.create;
    }
    PsnStep create_offer() override { record_.add("offer"); return script_.offer; }
    PsnStep start(const std::array<uint8_t, kPsnDeviceIdSize> &device) override {
        record_.add(device[0] == 7 ? "start" : "start_wrong_device");
        return script_.start;
    }
    PsnStep punch_control() override {
        record_.add("punch");
        if (script_.on_punch) script_.on_punch();
        return script_.punch;
    }
    void cancel() override {
        ++record_.cancels;
        if (script_.on_cancel) script_.on_cancel();
    }
    void close() override {
        if (closed_ || released_) return;
        closed_ = true;
        ++record_.closed;
    }
    void *release() override {
        released_ = true;
        return this;
    }

private:
    Record &record_;
    const Script &script_;
    bool closed_ = false;
    bool released_ = false;
};

class FakeBackend final : public PsnBackend {
public:
    PsnHttpResult http(const PsnHttpCall &) override {
        record.add("http");
        return {true, 400, "{}"};
    }
    bool psn_reachable_by_dns() override { return script.dns; }
    PsnStep list_devices(const std::string &, std::vector<PsnDevice> &devices) override {
        record.add("list");
        devices = script.devices;
        return script.list;
    }
    std::shared_ptr<PsnLink> open(const std::string &) override {
        record.add("open");
        if (!script.can_open) return nullptr;
        return std::make_shared<FakeLink>(record, script);
    }
    Record record;
    Script script;
};

PsnDevice device(const char *name, bool enabled = true) {
    PsnDevice result;
    result.name = name;
    result.uid[0] = 7;
    result.remote_play_enabled = enabled;
    return result;
}

std::shared_ptr<PsnTokenStore> signed_in_store() {
    static int number = 0;
    char name[] = "/tmp/lanplay-internet-XXXXXX";
    assert(mkdtemp(name));
    auto store = std::make_shared<PsnTokenStore>(std::string(name) + "/" +
                                                 std::to_string(number++) + ".json");
    assert(store->set_opt_in(true) && store->set_tokens("r", "a", kActive, kAccount));
    return store;
}

struct Fixture {
    std::shared_ptr<FakeBackend> backend = std::make_shared<FakeBackend>();
    std::shared_ptr<PsnTokenStore> store = signed_in_store();
    Fixture() { backend->script.devices = {device("Other"), device("Den")}; }
};

void wait_idle(const PsnConnector &connector) {
    for (int tries = 0; connector.busy(); ++tries) {
        assert(tries < 5000);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

PsnConnectSnapshot run_to_end(PsnConnector &connector) {
    assert(connector.start("Den"));
    wait_idle(connector);
    return connector.snapshot();
}

void matches_exactly_one_console_by_name() {
    assert(match_psn_device({device("A"), device("Den")}, "Den").error == PsnConnectError::None);
    assert(match_psn_device({device("den")}, "Den").error == PsnConnectError::ConsoleNotFound);
    assert(match_psn_device({}, "Den").error == PsnConnectError::ConsoleNotFound);
    assert(match_psn_device({device("")}, "").error == PsnConnectError::ConsoleNotFound);
    assert(match_psn_device({device("Den"), device("Den")}, "Den").error ==
           PsnConnectError::ConsoleAmbiguous);
    assert(match_psn_device({device("Den", false)}, "Den").error ==
           PsnConnectError::RemotePlayDisabled);
    const std::string name(40, 'x');
    assert(match_psn_device({device(name.substr(0, 32).c_str())}, name).error ==
           PsnConnectError::None);
}

void connects_in_the_order_of_chiaki_ng() {
    Fixture f;
    PsnConnector connector(f.store, f.backend);
    assert(run_to_end(connector).stage == PsnConnectStage::Ready);
    assert(f.backend->record.text() == "list open gateway create offer start punch");
    std::shared_ptr<PsnLink> link = connector.take_link();
    assert(link && link->account_id[0] == 1 && link->account_id[7] == 8);
    assert(!connector.take_link());
    assert(f.backend->record.closed == 0);
    link.reset();
    assert(f.backend->record.closed == 1);
}

void every_failure_closes_the_session_once() {
    const struct {
        std::function<void(Script &)> arrange;
        PsnConnectError error;
        int closed;
    } cases[] = {
        {[](Script &s) { s.dns = false; }, PsnConnectError::DnsBlocked, 0},
        {[](Script &s) { s.list = PsnStep::Network; }, PsnConnectError::Network, 0},
        {[](Script &s) { s.list = PsnStep::Refused; }, PsnConnectError::SessionFailed, 0},
        {[](Script &s) { s.devices.clear(); }, PsnConnectError::ConsoleNotFound, 0},
        {[](Script &s) { s.can_open = false; }, PsnConnectError::SessionFailed, 0},
        {[](Script &s) { s.gateway = PsnStep::Failed; }, PsnConnectError::SessionFailed, 1},
        {[](Script &s) { s.create = PsnStep::NoAnswer; }, PsnConnectError::Network, 1},
        {[](Script &s) { s.create = PsnStep::Refused; }, PsnConnectError::SessionFailed, 1},
        {[](Script &s) { s.offer = PsnStep::Failed; }, PsnConnectError::Network, 1},
        {[](Script &s) { s.start = PsnStep::NoAnswer; }, PsnConnectError::ConsoleNoAnswer, 1},
        {[](Script &s) { s.punch = PsnStep::Unreachable; }, PsnConnectError::Unreachable, 1},
        {[](Script &s) { s.punch = PsnStep::Network; }, PsnConnectError::Unreachable, 1},
    };
    for (const auto &item : cases) {
        Fixture f;
        item.arrange(f.backend->script);
        PsnConnector connector(f.store, f.backend);
        const PsnConnectSnapshot end = run_to_end(connector);
        assert(end.stage == PsnConnectStage::Failed && end.error == item.error);
        assert(f.backend->record.closed == item.closed);
        assert(!connector.take_link());
        assert(!psn_error_text(end.error, "Den").empty());
    }
    // A DNS block is reported only when the lookup over HTTPS failed as well.
    const std::string blocked = psn_error_text(PsnConnectError::DnsBlocked, "Den");
    assert(blocked.find("DNS-over-HTTPS") != std::string::npos);
    assert(psn_error_text(PsnConnectError::NotSignedIn, "Den").find("phone") != std::string::npos);
}

void needs_a_sign_in() {
    Fixture f;
    assert(f.store->set_opt_in(false));
    PsnConnector connector(f.store, f.backend);
    assert(run_to_end(connector).error == PsnConnectError::NotSignedIn);
    assert(f.backend->record.text().empty());

    Fixture expired;
    assert(expired.store->set_tokens("r", "a", "2001-01-01 00:00:00 GMT+0", kAccount));
    PsnConnector rejected(expired.store, expired.backend);
    assert(run_to_end(rejected).error == PsnConnectError::SignInRejected);
    assert(expired.backend->record.text() == "http");
}

void cancel_while_creating_waits_for_the_step_and_closes() {
    Fixture f;
    Gate gate;
    f.backend->script.on_create = [&] { gate.hold(); };
    PsnConnector connector(f.store, f.backend);
    assert(connector.start("Den"));
    gate.wait_reached();
    connector.cancel();
    assert(f.backend->record.cancels == 0);  // unsafe there, see PsnLink::cancel
    assert(connector.busy() && !connector.start("Den"));
    gate.open();
    wait_idle(connector);
    assert(connector.snapshot().stage == PsnConnectStage::Canceled);
    assert(f.backend->record.text() == "list open gateway create");
    assert(f.backend->record.closed == 1);
    f.backend->script.on_create = nullptr;
    assert(run_to_end(connector).stage == PsnConnectStage::Ready);
}

void cancel_while_punching_interrupts_and_closes() {
    Fixture f;
    Gate gate;
    f.backend->script.on_punch = [&] { gate.hold(); };
    f.backend->script.on_cancel = [&] { gate.open(); };
    f.backend->script.punch = PsnStep::Canceled;
    PsnConnector connector(f.store, f.backend);
    assert(connector.start("Den"));
    gate.wait_reached();
    connector.cancel();
    wait_idle(connector);
    assert(connector.snapshot().stage == PsnConnectStage::Canceled);
    assert(f.backend->record.cancels == 1 && f.backend->record.closed == 1);
}

void cancel_beats_a_punch_that_succeeds_anyway() {
    Fixture f;
    Gate gate;
    f.backend->script.on_punch = [&] { gate.hold(); };
    f.backend->script.on_cancel = [&] { gate.open(); };
    PsnConnector connector(f.store, f.backend);
    assert(connector.start("Den"));
    gate.wait_reached();
    connector.cancel();
    wait_idle(connector);
    assert(connector.snapshot().stage == PsnConnectStage::Canceled);
    assert(!connector.take_link() && f.backend->record.closed == 1);
}

void destroying_the_connector_closes_an_unused_link() {
    Fixture f;
    {
        PsnConnector connector(f.store, f.backend);
        assert(run_to_end(connector).stage == PsnConnectStage::Ready);
    }
    assert(f.backend->record.closed == 1);
}

LanHost console(bool ps5 = true) {
    LanHost host;
    host.nickname = "Den";
    host.ps5 = ps5;
    host.mac = {1, 2, 3, 4, 5, 6};
    host.host = "192.168.1.50";
    return host;
}

std::optional<InternetReady> poll_until(LanInternetPlay &play,
                                        const std::function<bool()> &done = {}) {
    for (int tries = 0; tries < 5000; ++tries) {
        if (std::optional<InternetReady> ready = play.poll()) return ready;
        if (done && done()) return std::nullopt;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    assert(false);
    return std::nullopt;
}

void offered_only_for_offline_ps5_with_sign_in() {
    Fixture f;
    LanInternetPlay play(f.store, f.backend);
    assert(play.available(console(), HostPresence::Offline));
    for (const HostPresence presence : {HostPresence::Unknown, HostPresence::Ready,
                                        HostPresence::Standby, HostPresence::Waking})
        assert(!play.offer(console(), presence));
    assert(!play.offer(console(false), HostPresence::Offline));
    LanHost unnamed = console();
    unnamed.nickname.clear();
    assert(!play.offer(unnamed, HostPresence::Offline));
    assert(f.store->set_opt_in(false));
    assert(!play.offer(console(), HostPresence::Offline));
    assert(!play.dialog_open() && !play.dialog());
}

void nothing_starts_before_the_confirmation() {
    Fixture f;
    LanInternetPlay play(f.store, f.backend);
    assert(play.offer(console(), HostPresence::Offline));
    assert(play.dialog_open() && play.dialog()->title == "Play Den over PSN?");
    assert(!play.poll() && f.backend->record.text().empty());
    play.press(false);
    assert(!play.dialog_open() && f.backend->record.text().empty());
}

void hands_over_the_link_after_confirming() {
    Fixture f;
    LanInternetPlay play(f.store, f.backend);
    assert(play.offer(console(), HostPresence::Offline));
    play.press(true);
    const std::optional<InternetReady> ready = poll_until(play);
    assert(ready && ready->link && ready->mac == console().mac);
    assert(!play.dialog_open() && !play.poll());
    play.discard(ready->link);
}

void shows_a_failure_until_it_is_dismissed() {
    Fixture f;
    f.backend->script.start = PsnStep::NoAnswer;
    LanInternetPlay play(f.store, f.backend);
    assert(play.offer(console(), HostPresence::Offline));
    play.press(true);
    assert(!poll_until(play, [&] {
        const auto dialog = play.dialog();
        return dialog && dialog->title.find("Could not") == 0;
    }));
    assert(play.dialog()->lines.front().find("did not answer") != std::string::npos);
    play.press(true);
    assert(!play.dialog_open());
}

void circle_cancels_and_a_late_success_is_closed() {
    Fixture f;
    Gate gate;
    f.backend->script.on_create = [&] { gate.hold(); };
    LanInternetPlay play(f.store, f.backend);
    assert(play.offer(console(), HostPresence::Offline));
    play.press(true);
    gate.wait_reached();
    play.press(true);  // X does nothing here
    assert(play.dialog_open());
    play.press(false);
    assert(!play.dialog_open());
    // A new attempt waits for the old one's teardown.
    assert(play.offer(console(), HostPresence::Offline));
    play.press(true);
    assert(play.dialog()->lines.front().find("still closing") != std::string::npos);
    play.press(false);
    gate.open();
    assert(!poll_until(play, [&] { return f.backend->record.closed == 1; }));
}

} // namespace

int main() {
    matches_exactly_one_console_by_name();
    connects_in_the_order_of_chiaki_ng();
    every_failure_closes_the_session_once();
    needs_a_sign_in();
    cancel_while_creating_waits_for_the_step_and_closes();
    cancel_while_punching_interrupts_and_closes();
    cancel_beats_a_punch_that_succeeds_anyway();
    destroying_the_connector_closes_an_unused_link();
    offered_only_for_offline_ps5_with_sign_in();
    nothing_starts_before_the_confirmation();
    hands_over_the_link_after_confirming();
    shows_a_failure_until_it_is_dismissed();
    circle_cancels_and_a_late_success_is_closed();
    std::puts("lan internet play tests passed");
    return 0;
}
