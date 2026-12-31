#include "services/failover_session_service.h"

#include "base/any_executor.h"
#include "base/async_completion.h"
#include "scada/status.h"

#include <boost/asio/this_coro.hpp>

#include <algorithm>
#include <exception>
#include <utility>

namespace {

constexpr std::string_view kOpcTcpScheme = "opc.tcp://";
constexpr std::string_view kWhitespace = " \t\r\n";

std::string_view Trim(std::string_view text) {
  const std::size_t first = text.find_first_not_of(kWhitespace);
  if (first == std::string_view::npos)
    return {};
  const std::size_t last = text.find_last_not_of(kWhitespace);
  return text.substr(first, last - first + 1);
}

// Clears a flag when the scope it guards ends, however it ends.
class ScopedFlag {
 public:
  explicit ScopedFlag(bool& flag) : flag_{flag} { flag_ = true; }
  ~ScopedFlag() { flag_ = false; }

  ScopedFlag(const ScopedFlag&) = delete;
  ScopedFlag& operator=(const ScopedFlag&) = delete;

 private:
  bool& flag_;
};

// The connect parameters of one `address` of the set `params` names.
scada::SessionConnectParams CandidateParams(
    const scada::SessionConnectParams& set_params,
    const std::string& address) {
  scada::SessionConnectParams params = set_params;
  // A set read from `connection_string` stays there.
  if (set_params.host.empty()) {
    params.host.clear();
    params.connection_string = address;
  } else {
    SetServerAddress(params, address);
  }
  return params;
}

}  // namespace

void SetServerAddress(scada::SessionConnectParams& params,
                      std::string address) {
  if (address.starts_with(kOpcTcpScheme)) {
    params.host.clear();
    params.connection_string = std::move(address);
  } else {
    params.host = std::move(address);
    params.connection_string.clear();
  }
}

std::vector<std::string> SplitServerAddresses(std::string_view text) {
  std::vector<std::string> addresses;
  while (true) {
    const std::size_t comma = text.find(',');
    const std::string_view item = Trim(text.substr(0, comma));
    if (!item.empty())
      addresses.emplace_back(item);
    if (comma == std::string_view::npos)
      break;
    text.remove_prefix(comma + 1);
  }
  return addresses;
}

FailoverSessionService::FailoverSessionService(
    std::shared_ptr<scada::SessionService> inner,
    ServiceLevelProbe probe,
    std::chrono::milliseconds probe_timeout)
    : inner_{std::move(inner)},
      probe_{std::move(probe)},
      probe_timeout_{probe_timeout} {}

Awaitable<void> FailoverSessionService::Connect(
    scada::SessionConnectParams params) {
  (void)co_await ConnectStatus(std::move(params));
}

scada::CoStatus FailoverSessionService::ConnectStatus(
    scada::SessionConnectParams params) {
  std::vector<std::string> addresses = SplitServerAddresses(
      params.host.empty() ? params.connection_string : params.host);
  if (addresses.size() < 2) {
    // One address: exactly the connect there was before redundant sets.
    ++generation_;
    params_.reset();
    addresses_.clear();
    current_.reset();
    last_attempted_.reset();
    co_return co_await inner_->ConnectStatus(std::move(params));
  }

  ++generation_;
  params_ = std::move(params);
  addresses_ = std::move(addresses);
  current_.reset();
  last_attempted_.reset();
  co_return co_await ConnectToSelected(std::nullopt);
}

Awaitable<void> FailoverSessionService::Reconnect() {
  if (!params_) {
    co_await inner_->Reconnect();
    co_return;
  }

  // As the wrapped sessions' own Reconnect: a session that is up needs no
  // reconnecting, and one attempt at a time.
  if (reconnecting_ || inner_->IsConnected())
    co_return;

  ScopedFlag reconnecting{reconnecting_};
  // The outcome of every attempt reaches the owner's reconnect loop through
  // the wrapped session's state-change signal, as it does without failover.
  if (!current_) {
    (void)co_await ConnectToSelected(std::nullopt);
    co_return;
  }

  // The server the session was on comes first, and is not probed. The server
  // allows one session per user and evicts the user's detached sessions when
  // that user activates again (scada-server-framework
  // server_session_manager.cpp), so a probe signing in as this user would
  // evict the very session a plain reconnect can resume -- and against a
  // server still holding it attached, fail with Bad_UserIsAlreadyLoggedOn.
  const std::uint64_t generation = generation_;
  const std::size_t current = *current_;
  bool reconnected = false;
  if (last_attempted_ == current) {
    // Exactly the reconnect there is without failover.
    co_await inner_->Reconnect();
    reconnected = inner_->IsConnected();
  } else {
    // The wrapped session last dialled another server of the set.
    last_attempted_ = current;
    const scada::Status status = co_await inner_->ConnectStatus(
        CandidateParams(*params_, addresses_[current]));
    reconnected = status.good();
  }
  if (generation != generation_ || reconnected)
    co_return;

  LOG_INFO(logger_) << "Cannot reconnect to redundant server"
                    << LOG_TAG("Endpoint", addresses_[current]);
  (void)co_await ConnectToSelected(current);
}

Awaitable<void> FailoverSessionService::Disconnect() {
  // A disconnect the operator asked for ends the set as well: a later
  // Reconnect() has nothing to repeat, as the wrapped session has nothing.
  ++generation_;
  params_.reset();
  addresses_.clear();
  current_.reset();
  last_attempted_.reset();
  co_await inner_->Disconnect();
}

struct FailoverSessionService::ProbeRound {
  ProbeRound(AnyExecutor executor, std::size_t server_count)
      : executor{executor},
        next_end{executor},
        ended(server_count),
        levels(server_count, scada::StatusCode::Bad_Timeout) {}

  // The probe of the server `index` has ended, and its session with it.
  void OnProbeEnded(std::size_t index) {
    ended[index] = true;
    --pending;
    std::exchange(next_end, scada::base::AsyncCompletion{executor}).Complete();
  }

  AnyExecutor executor;
  // Completes when the next probe ends; every probe has one of its own.
  scada::base::AsyncCompletion next_end;
  // By server.
  std::vector<bool> ended;
  std::vector<scada::StatusOr<scada::UInt8>> levels;
  std::size_t pending = 0;
};

Awaitable<std::shared_ptr<FailoverSessionService::ProbeRound>>
FailoverSessionService::ProbeServers(scada::SessionConnectParams set_params,
                                     std::vector<std::string> addresses,
                                     std::optional<std::size_t> skip) {
  const AnyExecutor executor = co_await boost::asio::this_coro::executor;
  const auto round = std::make_shared<ProbeRound>(executor, addresses.size());
  round->pending = addresses.size() - (skip ? 1 : 0);
  for (std::size_t i = 0; i < addresses.size(); ++i) {
    if (i == skip)
      continue;
    CoSpawn(executor,
            [round, i, probe = probe_,
             params = CandidateParams(
                 set_params, addresses[i])]() mutable -> Awaitable<void> {
              std::exception_ptr error;
              try {
                round->levels[i] = co_await probe(std::move(params));
              } catch (...) {
                error = std::current_exception();
              }
              // Whatever happened, or the sign-in would wait for this probe
              // for good.
              round->OnProbeEnded(i);
              if (error)
                std::rethrow_exception(error);
            });
  }

  if (round->pending == 0)
    co_return round;
  // A copy each time: the round replaces the gate it completes.
  co_await scada::base::AsyncCompletion{round->next_end}.Wait();
  const auto deadline = std::chrono::steady_clock::now() + probe_timeout_;
  while (round->pending != 0) {
    const auto left = deadline - std::chrono::steady_clock::now();
    if (left <= left.zero())
      break;
    co_await scada::base::AsyncCompletion{round->next_end}.WaitFor(left);
  }
  co_return round;
}

std::optional<std::size_t> FailoverSessionService::SelectByServiceLevel(
    const ProbeRound& round,
    const std::vector<std::string>& addresses,
    std::optional<std::size_t> skip) {
  std::optional<std::size_t> best;
  scada::UInt8 best_level = 0;
  for (std::size_t i = 0; i < addresses.size(); ++i) {
    if (i == skip)
      continue;
    const scada::StatusOr<scada::UInt8>& level = round.levels[i];
    if (!level.ok()) {
      LOG_INFO(logger_) << "Redundant server did not answer the probe"
                        << LOG_TAG("Endpoint", addresses[i])
                        << LOG_TAG("Status", ToString(level.status()));
      continue;
    }
    // Strictly greater: a tie goes to the address listed first.
    if (!best || *level > best_level) {
      best = i;
      best_level = *level;
    }
  }
  if (best) {
    LOG_INFO(logger_) << "Selected redundant server"
                      << LOG_TAG("Endpoint", addresses[*best])
                      << LOG_TAG("ServiceLevel", static_cast<int>(best_level));
  }
  return best;
}

scada::CoStatus FailoverSessionService::ConnectToSelected(
    std::optional<std::size_t> skip) {
  // The set as it is now: a Connect or Disconnect while this one is in
  // flight replaces or ends it, and this attempt then stops.
  const std::uint64_t generation = generation_;
  const scada::SessionConnectParams set_params = *params_;
  const std::vector<std::string> addresses = addresses_;

  std::shared_ptr<ProbeRound> round;
  std::optional<std::size_t> selected;
  if (probe_) {
    round = co_await ProbeServers(set_params, addresses, skip);
    if (generation != generation_)
      co_return scada::StatusCode::Bad_Disconnected;
    selected = SelectByServiceLevel(*round, addresses, skip);
  }

  // The selected address first, then -- if it cannot be connected, or nothing
  // was selected -- the rest in list order. The last failure is the one
  // reported, as with a single address.
  std::vector<std::size_t> order;
  if (selected)
    order.push_back(*selected);
  for (std::size_t i = 0; i < addresses.size(); ++i) {
    if (i != selected && i != skip)
      order.push_back(i);
  }

  scada::Status status{scada::StatusCode::Bad};
  while (!order.empty()) {
    // A server keeps one session per user, so a probe still under way there
    // would refuse this session, or be the one it replaces. The servers whose
    // probes have ended go first: one that is powered off holds up no other.
    const auto next = std::ranges::find_if(
        order, [&](std::size_t i) { return !round || round->ended[i]; });
    if (next == order.end()) {
      co_await scada::base::AsyncCompletion{round->next_end}.Wait();
      if (generation != generation_)
        co_return scada::StatusCode::Bad_Disconnected;
      continue;
    }
    const std::size_t index = *next;
    order.erase(next);
    last_attempted_ = index;
    status = co_await inner_->ConnectStatus(
        CandidateParams(set_params, addresses[index]));
    if (generation != generation_)
      co_return status;
    if (status) {
      if (current_ != index) {
        LOG_INFO(logger_) << "Connected to redundant server"
                          << LOG_TAG("Endpoint", addresses[index]);
      }
      current_ = index;
      co_return status;
    }
    LOG_INFO(logger_) << "Cannot connect to redundant server"
                      << LOG_TAG("Endpoint", addresses[index])
                      << LOG_TAG("Status", ToString(status));
  }
  co_return status;
}

bool FailoverSessionService::IsConnected(scada::Duration* ping_delay) const {
  return inner_->IsConnected(ping_delay);
}

scada::NodeId FailoverSessionService::GetUserId() const {
  return inner_->GetUserId();
}

std::uint32_t FailoverSessionService::GetAccessRights() const {
  return inner_->GetAccessRights();
}

bool FailoverSessionService::IsAnonymous() const {
  return inner_->IsAnonymous();
}

std::string FailoverSessionService::GetHostName() const {
  return inner_->GetHostName();
}

bool FailoverSessionService::IsScada() const {
  return inner_->IsScada();
}

boost::signals2::scoped_connection
FailoverSessionService::SubscribeSessionStateChanged(
    const SessionStateChangedCallback& callback) {
  return inner_->SubscribeSessionStateChanged(callback);
}

scada::SessionDebugger* FailoverSessionService::GetSessionDebugger() {
  return inner_->GetSessionDebugger();
}
