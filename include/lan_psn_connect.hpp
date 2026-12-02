// SPDX-License-Identifier: GPL-3.0-or-later
// Connects to a registered PS5 over the internet: sign-in refresh, device
// list, PSN session, NAT hole for the control channel. Same order as
// chiaki-ng's StreamSession::ConnectPsnConnection. The network side is an
// interface, so the order, the failures and the teardown are host-testable.
#pragma once

#include "lan_psn_auth.hpp"
#include "lan_psn_tokens.hpp"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace lanplay {

inline constexpr size_t kPsnDeviceIdSize = 32;
inline constexpr size_t kPsnLinkAccountSize = 8;
inline constexpr size_t kPsnDeviceNameSize = 32;  // chiaki cuts device names to this

struct PsnDevice {
    std::string name;
    std::array<uint8_t, kPsnDeviceIdSize> uid{};
    bool remote_play_enabled = false;
};

enum class PsnStep { Ok, Canceled, NoAnswer, Unreachable, Refused, Network, Failed };

// One PSN session. Calls block, so they belong on a worker thread; cancel() is
// the only one that may come from another thread.
class PsnLink {
public:
    virtual ~PsnLink() = default;
    virtual PsnStep discover_gateway() = 0;
    virtual PsnStep create() = 0;
    virtual PsnStep create_offer() = 0;
    virtual PsnStep start(const std::array<uint8_t, kPsnDeviceIdSize> &device) = 0;
    virtual PsnStep punch_control() = 0;
    // Interrupts punch_control(), or the data channel punch of a running
    // stream. Must not be called during create() and start(): when chiaki is
    // canceled there it can return with the session's mutex held, and the
    // teardown then never finishes.
    virtual void cancel() = 0;
    // Ends the PSN session. Does nothing after release().
    virtual void close() = 0;
    // Hands the chiaki session (ChiakiHolepunchSession) to chiaki_session_init,
    // which owns it from then on, also when it fails. The link still has to
    // outlive that session: it owns the session's log.
    virtual void *release() = 0;

    std::array<uint8_t, kPsnLinkAccountSize> account_id{};
};

class PsnBackend {
public:
    virtual ~PsnBackend() = default;
    virtual PsnHttpResult http(const PsnHttpCall &call) = 0;
    // False when PSN's names resolve to no public address, neither through the
    // console's DNS nor over DNS-over-HTTPS (lan_psn_dns.hpp): DNS blockers
    // on jailbroken consoles answer them with 0.0.0.0 or the console itself.
    virtual bool psn_reachable_by_dns() = 0;
    virtual PsnStep list_devices(const std::string &access_token,
                                 std::vector<PsnDevice> &devices) = 0;
    virtual std::shared_ptr<PsnLink> open(const std::string &access_token) = 0;
};

enum class PsnConnectStage {
    Idle,
    SigningIn,
    FindingConsole,
    CheckingNetwork,
    CreatingSession,
    ContactingConsole,
    OpeningConnection,
    Ready,
    Failed,
    Canceled,
};

enum class PsnConnectError {
    None,
    NotSignedIn,
    SignInRejected,
    DnsBlocked,
    Network,
    ConsoleNotFound,
    ConsoleAmbiguous,
    RemotePlayDisabled,
    SessionFailed,
    ConsoleNoAnswer,
    Unreachable,
};

struct PsnMatch {
    PsnConnectError error = PsnConnectError::None;
    PsnDevice device;
};

// PSN lists consoles by name only, so the name must match exactly one device.
PsnMatch match_psn_device(const std::vector<PsnDevice> &devices, const std::string &nickname);

const char *psn_stage_text(PsnConnectStage stage);
std::string psn_error_text(PsnConnectError error, const std::string &console);
const char *psn_error_name(PsnConnectError error);  // for the log

struct PsnConnectSnapshot {
    PsnConnectStage stage = PsnConnectStage::Idle;
    PsnConnectError error = PsnConnectError::None;
};

// Runs one connect attempt at a time on its own thread.
class PsnConnector {
public:
    PsnConnector(std::shared_ptr<PsnTokenStore> store, std::shared_ptr<PsnBackend> backend);
    ~PsnConnector();
    PsnConnector(const PsnConnector &) = delete;
    PsnConnector &operator=(const PsnConnector &) = delete;

    // False while an earlier attempt is still running or being torn down.
    bool start(const std::string &nickname);
    // Returns at once; the attempt is torn down in the background. A step that
    // cannot be interrupted safely runs to its own timeout first.
    void cancel();
    bool busy() const;
    PsnConnectSnapshot snapshot() const;
    // The finished link, once, after the stage became Ready.
    std::shared_ptr<PsnLink> take_link();
    // Closes a link that was not used for a stream, without blocking.
    void discard(std::shared_ptr<PsnLink> link);

    struct State;

private:
    void join_finished();

    std::shared_ptr<State> state_;
};

} // namespace lanplay
