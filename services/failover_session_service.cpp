#include "services/failover_session_service.h"

#include "base/any_executor.h"
#include "base/async_completion.h"
#include "scada/status.h"

#include <boost/asio/this_coro.hpp>

#include <algorithm>
#include <exception>
#include <map>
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

// How much a failure to connect tells the operator.
enum class FailureWeight {
  kNothing,
  // The server kept silent.
  kSilent,
  // It answered, or refused the connection, in the time given to it.
  kAnswered,
  // It said why it refuses the session.
  kReason,
};

FailureWeight WeighFailure(const scada::Status& status, bool answered_in_time) {
  switch (status.code()) {
    case scada::StatusCode::Bad:
    case scada::StatusCode::Bad_Disconnected:
    case scada::StatusCode::Bad_Timeout:
      break;
    default:
      // Another vendor's transport error arrives as a code that is none of
      // ours.
      if (StatusCodeFromName(ToString(status.code())))
        return FailureWeight::kReason;
  }
  return answered_in_time ? FailureWeight::kAnswered : FailureWeight::kSilent;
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
    std::chrono::milliseconds probe_timeout,
    std::chrono::milliseconds earlier_probe_timeout)
    : inner_{std::move(inner)},
      probe_{std::move(probe)},
      probe_timeout_{probe_timeout},
      earlier_probe_timeout_{earlier_probe_timeout},
      running_probes_{std::make_shared<RunningProbes>()} {}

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
    StartGeneration();
    params_.reset();
    addresses_.clear();
    current_.reset();
    last_attempted_.reset();
    co_return co_await inner_->ConnectStatus(std::move(params));
  }

  StartGeneration();
  params_ = std::move(params);
  // One listed twice would be probed and dialled at the same time.
  addresses_.clear();
  for (std::string& address : addresses) {
    if (std::ranges::find(addresses_, address) == addresses_.end())
      addresses_.push_back(std::move(address));
  }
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
  StartGeneration();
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
        silent(server_count),
        levels(server_count, scada::StatusCode::Bad_Timeout) {}

  // The probe of the server `index` has ended, and its session with it.
  void OnProbeEnded(std::size_t index) {
    const auto now = std::chrono::steady_clock::now();
    ended[index] = true;
    --pending;
    if (!first_end)
      first_end = now;
    if (!first_answer && levels[index].ok())
      first_answer = now;
    std::exchange(next_end, scada::base::AsyncCompletion{executor}).Complete();
  }

  AnyExecutor executor;
  // Completes when the next probe ends; every probe has one of its own.
  scada::base::AsyncCompletion next_end;
  // By server.
  std::vector<bool> ended;
  // Of those, the ones whose probe, of an earlier round, is still under way.
  std::vector<bool> silent;
  std::vector<scada::StatusOr<scada::UInt8>> levels;
  std::size_t pending = 0;
  // When the first probe ended, and when the first level came.
  std::optional<std::chrono::steady_clock::time_point> first_end;
  std::optional<std::chrono::steady_clock::time_point> first_answer;
};

struct FailoverSessionService::RunningProbes {
  struct Probe {
    // The sign-in it was started for.
    std::uint64_t generation;
    scada::base::AsyncCompletion end;
    scada::StatusOr<scada::UInt8> level{scada::StatusCode::Bad_Timeout};
  };

  // Reads the level of the server at `address`. Nothing if an earlier probe is
  // still under way there after `earlier_timeout`.
  static Awaitable<std::optional<scada::StatusOr<scada::UInt8>>> Run(
      std::shared_ptr<RunningProbes> running,
      ServiceLevelProbe probe,
      scada::SessionConnectParams params,
      std::string address,
      std::uint64_t generation,
      std::chrono::milliseconds earlier_timeout) {
    const auto deadline = std::chrono::steady_clock::now() + earlier_timeout;
    while (true) {
      const auto i = running->by_address.find(address);
      if (i == running->by_address.end())
        break;
      const std::shared_ptr<Probe> earlier = i->second;
      const bool ended = co_await earlier->end.WaitFor(
          std::max(deadline - std::chrono::steady_clock::now(),
                   std::chrono::steady_clock::duration::zero()));
      // No second probe beside a silent one: it may be signed in, or yet to be.
      if (!ended)
        co_return std::nullopt;
      if (earlier->generation == generation)
        co_return earlier->level;
      // Nobody waits for the answer of a sign-in given up.
      if (running->generation != generation)
        co_return scada::StatusOr<scada::UInt8>{
            scada::StatusCode::Bad_Disconnected};
    }

    const AnyExecutor executor = co_await boost::asio::this_coro::executor;
    const auto current = std::make_shared<Probe>(
        Probe{.generation = generation,
              .end = scada::base::AsyncCompletion{executor}});
    running->by_address.emplace(address, current);
    std::exception_ptr error;
    try {
      current->level = co_await probe(std::move(params));
    } catch (...) {
      error = std::current_exception();
    }
    // Whatever happened, or a later probe would wait for this one for good.
    running->by_address.erase(address);
    current->end.Complete();
    if (error)
      std::rethrow_exception(error);
    co_return current->level;
  }

  std::map<std::string, std::shared_ptr<Probe>> by_address;
  // The sign-in under way, as the service has it.
  std::uint64_t generation = 0;
};

void FailoverSessionService::StartGeneration() {
  running_probes_->generation = ++generation_;
}

Awaitable<std::shared_ptr<FailoverSessionService::ProbeRound>>
FailoverSessionService::StartProbes(scada::SessionConnectParams set_params,
                                    std::vector<std::string> addresses,
                                    std::optional<std::size_t> skip) {
  const AnyExecutor executor = co_await boost::asio::this_coro::executor;
  const auto round = std::make_shared<ProbeRound>(executor, addresses.size());
  round->pending = addresses.size() - (skip ? 1 : 0);
  for (std::size_t i = 0; i < addresses.size(); ++i) {
    if (i == skip)
      continue;
    CoSpawn(executor,
            [round, i, running = running_probes_, probe = probe_,
             params = CandidateParams(set_params, addresses[i]),
             address = addresses[i], generation = generation_,
             earlier_timeout =
                 earlier_probe_timeout_]() mutable -> Awaitable<void> {
              std::exception_ptr error;
              try {
                auto level = co_await RunningProbes::Run(
                    std::move(running), std::move(probe), std::move(params),
                    std::move(address), generation, earlier_timeout);
                if (level)
                  round->levels[i] = std::move(*level);
                else
                  round->silent[i] = true;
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

  co_return round;
}

Awaitable<std::size_t> FailoverSessionService::NextServer(
    std::shared_ptr<ProbeRound> round,
    std::vector<std::size_t> untried,
    bool by_level,
    std::chrono::milliseconds timeout) {
  while (true) {
    std::optional<std::size_t> best;
    std::optional<std::size_t> first;
    for (std::size_t i : untried) {
      if (!round->ended[i])
        continue;
      // A silent server may refuse this session, or keep it waiting for long,
      // so any other whose probe has ended goes first.
      if (!first || (round->silent[*first] && !round->silent[i]))
        first = i;
      // Strictly greater: a tie goes to the address listed first.
      const scada::StatusOr<scada::UInt8>& level = round->levels[i];
      if (by_level && level.ok() && (!best || *level > *round->levels[*best]))
        best = i;
    }

    // A copy: the round replaces the gate it completes.
    const scada::base::AsyncCompletion next_end = round->next_end;
    if (!first) {
      co_await next_end.Wait();
      continue;
    }
    const auto left = (best ? *round->first_answer : *round->first_end) +
                      timeout - std::chrono::steady_clock::now();
    if (round->pending == 0 || left <= left.zero())
      co_return best ? *best : *first;
    co_await next_end.WaitFor(left);
  }
}

scada::CoStatus FailoverSessionService::ConnectToSelected(
    std::optional<std::size_t> skip) {
  // The set as it is now: a Connect or Disconnect while this one is in
  // flight replaces or ends it, and this attempt then stops.
  const std::uint64_t generation = generation_;
  const scada::SessionConnectParams set_params = *params_;
  const std::vector<std::string> addresses = addresses_;

  std::vector<std::size_t> untried;
  for (std::size_t i = 0; i < addresses.size(); ++i) {
    if (i != skip)
      untried.push_back(i);
  }

  std::shared_ptr<ProbeRound> round;
  if (probe_) {
    round = co_await StartProbes(set_params, addresses, skip);
    if (generation != generation_)
      co_return scada::StatusCode::Bad_Disconnected;
  }

  // The one reported when nothing could be connected: what tells the most, and
  // among equals what the server with the highest ServiceLevel said (-1 for one
  // that gave none).
  scada::Status failure{scada::StatusCode::Bad};
  std::pair<FailureWeight, int> failure_weight{FailureWeight::kNothing, -1};
  std::vector<bool> answered_in_time(addresses.size(), !probe_);
  bool by_level = true;
  for (bool first_try = true; !untried.empty(); first_try = false) {
    std::size_t index = untried.front();
    if (round) {
      // A server keeps one session per user, so a probe still under way there
      // would refuse this session, or be the one it replaces.
      index = co_await NextServer(round, untried, by_level, probe_timeout_);
      if (generation != generation_)
        co_return scada::StatusCode::Bad_Disconnected;
      if (first_try) {
        for (std::size_t i = 0; i < addresses.size(); ++i)
          answered_in_time[i] = round->ended[i] && !round->silent[i];
      }
      const scada::StatusOr<scada::UInt8>& level = round->levels[index];
      if (level.ok()) {
        by_level = false;
        LOG_INFO(logger_) << "Selected redundant server"
                          << LOG_TAG("Endpoint", addresses[index])
                          << LOG_TAG("ServiceLevel", static_cast<int>(*level));
      } else {
        LOG_INFO(logger_) << "Redundant server did not answer the probe"
                          << LOG_TAG("Endpoint", addresses[index])
                          << LOG_TAG("Status", ToString(level.status()));
      }
    }
    std::erase(untried, index);

    last_attempted_ = index;
    const scada::Status status = co_await inner_->ConnectStatus(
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
    const std::pair weight{
        WeighFailure(status, answered_in_time[index]),
        round && round->levels[index].ok() ? int{*round->levels[index]} : -1};
    if (weight > failure_weight) {
      failure = status;
      failure_weight = weight;
    }
  }
  co_return failure;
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
