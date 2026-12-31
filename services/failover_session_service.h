#pragma once

#include "base/awaitable.h"
#include "base/boost_log.h"
#include "scada/basic_types.h"
#include "scada/co_result.h"
#include "scada/session_service.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Splits a server-address field into the addresses of a redundant server set:
// the items are separated by commas, whitespace around each is trimmed, and
// empty items are dropped. One address with no comma comes back as itself,
// trimmed.
std::vector<std::string> SplitServerAddresses(std::string_view text);

// Points `params` at one server `address`. ClientSession prefixes `opc.tcp://`
// to a `host`, so an address that is already a full `opc.tcp://` URL goes in
// as the `connection_string` (with `host` cleared) — written into `host` it
// would be dialled as `opc.tcp://opc.tcp://...` and rejected. Any other
// address (a gRPC `host:port`, or a bare OPC UA `host:port`) goes into `host`.
void SetServerAddress(scada::SessionConnectParams& params, std::string address);

// Reads one candidate server's Server_ServiceLevel. `params` are the session's
// own connect parameters -- user, password, security -- with `host` /
// `connection_string` naming that one candidate. A failure means the
// candidate did not answer and is skipped.
using ServiceLevelProbe = std::function<scada::CoStatusOr<scada::UInt8>(
    scada::SessionConnectParams params)>;

// The client side of OPC UA Non-Transparent Redundancy: a session service that
// knows several addresses of one redundant server set and connects the
// session it wraps to the one that should be serving.
//
// OPC UA Part 4 §6.6.2.4.5.3 Warm,
// https://reference.opcfoundation.org/Core/Part4/v105/docs/6.6.2.4.5.3: the
// Client monitors ServiceLevel, and the Active Server is the one with the
// highest ServiceLevel.
//
// The address field of the sign-in dialog may name several addresses
// separated by commas (`SplitServerAddresses`). With two or more, the sign-in
// probes each address with `probe`, connects the wrapped session to the
// highest ServiceLevel that answered (ties go to the earlier address), and,
// when none answered, tries the addresses in list order with a normal connect
// and returns the last failure.
//
// An automatic reconnect first retries the server the session was on,
// unprobed, so the session can resume there; only when that fails does it
// probe the OTHER addresses and connect to the best, falling back to the
// others in list order. A probe signs in as the session's user, and the
// server keeps one session per user: probing the server the session was on
// would evict that session, or be refused while it is still attached.
//
// A null `probe` (a backend with no ServiceLevel, such as the gRPC one) means
// list order wherever a probe would choose.
//
// With one address this is a pure pass-through: no probe, the parameters
// reach the wrapped session unchanged, and `Reconnect()` is the wrapped
// session's own. That is the behaviour before redundant sets existed.
//
// An address beginning `opc.tcp://` is handed to the wrapped session as its
// `connection_string`, any other as its `host`, so a redundant set may be
// written as full OPC UA URLs.
class FailoverSessionService final : public scada::SessionService {
 public:
  // How long the first server whose probe has ended waits for the others. One
  // that is powered off would otherwise hold the sign-in for the system's TCP
  // connect timeout.
  static constexpr std::chrono::seconds kProbeTimeout{3};
  // How long a probe waits for an earlier one of the same server. One sent to a
  // server that was off then may wait for an answer long after it is back.
  static constexpr std::chrono::seconds kEarlierProbeTimeout{3};

  FailoverSessionService(
      std::shared_ptr<scada::SessionService> inner,
      ServiceLevelProbe probe,
      std::chrono::milliseconds probe_timeout = kProbeTimeout,
      std::chrono::milliseconds earlier_probe_timeout = kEarlierProbeTimeout);

  // scada::SessionService
  Awaitable<void> Connect(scada::SessionConnectParams params) override;
  scada::CoStatus ConnectStatus(scada::SessionConnectParams params) override;
  Awaitable<void> Reconnect() override;
  Awaitable<void> Disconnect() override;
  bool IsConnected(scada::Duration* ping_delay = nullptr) const override;
  scada::NodeId GetUserId() const override;
  std::uint32_t GetAccessRights() const override;
  bool IsAnonymous() const override;
  std::string GetHostName() const override;
  bool IsScada() const override;
  boost::signals2::scoped_connection SubscribeSessionStateChanged(
      const SessionStateChangedCallback& callback) override;
  scada::SessionDebugger* GetSessionDebugger() override;

 private:
  // The probes of a set's servers, asked at once.
  struct ProbeRound;

  // The probes still under way, those of earlier sign-ins among them. Shared
  // with the probes, which may outlive the service.
  struct RunningProbes;

  // Makes the attempts in flight stale.
  void StartGeneration();

  // Starts probing every one of `addresses` but `skip`. An address that an
  // earlier round is still probing is not asked twice, since the server keeps
  // one session per user: that probe's answer counts, or, if it was for another
  // sign-in, its end is waited for. After `earlier_probe_timeout_` the server
  // counts as one that gave no level, and is dialled unprobed.
  Awaitable<std::shared_ptr<ProbeRound>> StartProbes(
      scada::SessionConnectParams set_params,
      std::vector<std::string> addresses,
      std::optional<std::size_t> skip);

  // Which of `untried`, not empty, to dial next: with `by_level`, the one with
  // the highest ServiceLevel, for which the others are waited `timeout` after
  // the first level came. Without a level, the first in the list whose probe
  // has ended, `timeout` after the first did. Never one whose probe is under
  // way, unless the round gave up waiting for an earlier round's.
  static Awaitable<std::size_t> NextServer(std::shared_ptr<ProbeRound> round,
                                           std::vector<std::size_t> untried,
                                           bool by_level,
                                           std::chrono::milliseconds timeout);

  // Connects the wrapped session to the address the selection picks, never
  // trying `skip`: the probe first, then the rest in list order.
  scada::CoStatus ConnectToSelected(std::optional<std::size_t> skip);

  const std::shared_ptr<scada::SessionService> inner_;
  const ServiceLevelProbe probe_;
  const std::chrono::milliseconds probe_timeout_;
  const std::chrono::milliseconds earlier_probe_timeout_;
  const std::shared_ptr<RunningProbes> running_probes_;

  // The parameters of the last connect, with every address of the set; unset
  // before the first connect and after a disconnect.
  std::optional<scada::SessionConnectParams> params_;
  std::vector<std::string> addresses_;
  // The address the wrapped session was last connected to.
  std::optional<std::size_t> current_;
  // The address the wrapped session last dialled, connected or not: its own
  // Reconnect() repeats that one.
  std::optional<std::size_t> last_attempted_;
  bool reconnecting_ = false;
  // Renewed by every Connect and Disconnect, so an attempt still in flight
  // notices that the set it was connecting is gone.
  std::uint64_t generation_ = 0;

  BoostLogger logger_{LOG_NAME("FailoverSessionService")};
};
