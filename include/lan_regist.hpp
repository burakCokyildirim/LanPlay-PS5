// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "lan_discovery_model.hpp"
#include "lan_host_import.hpp"
#include "lan_hosts.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace lanplay {

inline constexpr uint32_t kRegistTargetPs5 = 1000100;  // CHIAKI_TARGET_PS5_1

// idle -> running -> saving -> done | failed, or running -> failed | canceled.
// "saving" means the console accepted the PIN and the app is writing the host.
enum class RegistState { Idle, Running, Saving, Done, Failed, Canceled };

// What GET /regist/status reports: a state and a message for people. It never
// carries the PIN, the PSN account ID or keys.
struct RegistStatus {
    RegistState state = RegistState::Idle;
    std::string message;
    // Increases with every start() that uses a PIN, so the page can tell its
    // own attempt from the result of an earlier one.
    unsigned attempt = 0;
};

const char *regist_state_name(RegistState state);
// {"state":"...","message":"...","attempt":n}; also the 202 body of POST /regist.
std::string regist_status_json(const RegistStatus &status);

enum class RegistError {
    None,
    WrongPin,           // RP-Application-Reason 0x80108b09: wrong or expired PIN
    LinkScreenClosed,   // console refused the search: Link Device screen not open
    Unreachable,        // no answer to the search, or no route to the address
    NoResponse,         // connected, then the console stopped answering
    AccountRejected,    // 0x80108b02: PSN account ID not known to the console
    ConsoleBusy,        // 0x80108b10: Remote Play already in use
    Rejected,           // any other HTTP error from the console
    BadResponse,        // answer without MAC/keys or unparsable
    AlreadyRegistered,  // app-side: address already in lan_hosts.json
    Internal,           // could not format or start the request
};

struct RegistFailure {
    RegistError error = RegistError::None;
    int http_code = 0;
    uint32_t app_reason = 0;
};

// The bundled chiaki regist.c reports why a registration failed only through
// its log, so the worker feeds every chiaki line (INFO and above) through this
// scanner and classifies the failure from what it saw. Pure, host-testable.
class RegistLogScanner {
public:
    RegistLogScanner();
    void reset();
    void feed(std::string_view message);
    RegistFailure failure() const;

private:
    std::string refused_line_;  // "...search response: " + strerror(ECONNREFUSED)
    bool search_answered_ = false;
    bool search_refused_ = false;
    bool request_connected_ = false;
    bool no_response_ = false;
    bool bad_response_ = false;
    bool internal_ = false;
    int http_code_ = 0;
    uint32_t app_reason_ = 0;
};

// English message for the phone page; `host` is the address being registered.
std::string describe_regist_failure(const RegistFailure &failure, std::string_view host);
std::string already_registered_message(const LanHost &existing);

enum class RegistStart { Started, Busy, AlreadyRegistered, Full, Failed };

// Registers one console with its Link Device PIN (chiaki_regist_start, target
// from regist_targets()) on chiaki's regist thread. Every method is called from the UI thread
// except status(), which any thread may call. Implemented for PS5 builds only.
class LanRegistWorker {
public:
    LanRegistWorker();
    ~LanRegistWorker();  // cancels and joins a running attempt
    LanRegistWorker(const LanRegistWorker &) = delete;
    LanRegistWorker &operator=(const LanRegistWorker &) = delete;

    // `known` is the current host list: an address that is already in it is
    // refused with AlreadyRegistered, and a full list (kLanHostsMaxCount) with
    // Full, both before the PIN is used. Busy while an attempt is running or
    // its host has not been saved yet. `discovered` decides the console type;
    // an address that is not in it is tried as a PS5 first, then as a PS4.
    RegistStart start(const RegistRequest &request, const std::vector<LanHost> &known,
                      const std::vector<DiscoveredConsole> &discovered = {});
    void cancel();
    // Once per UI frame. Joins a finished attempt and, after a successful one,
    // returns the new host exactly once (state "saving"). The caller merges it
    // by MAC, writes lan_hosts.json and then calls report_saved(); it must do
    // so on every path, or the worker stays "saving" and refuses new attempts.
    std::optional<LanHost> poll();
    void report_saved(bool saved, bool replaced_existing);
    RegistStatus status() const;
    bool busy() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace lanplay
