#include "services/failover_session_service.h"

#include "base/async_completion.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "scada/session_service_mock.h"
#include "scada/status.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using ::testing::_;
using ::testing::Contains;
using ::testing::ElementsAre;
using ::testing::IsEmpty;
using ::testing::NiceMock;
using ::testing::Not;
using ::testing::Return;

scada::CoStatus MakeStatus(scada::Status status) {
  co_return status;
}

Awaitable<void> MakeDone() {
  co_return;
}

scada::CoStatusOr<scada::UInt8> MakeLevel(scada::StatusOr<scada::UInt8> level) {
  co_return level;
}

// Which server one set of connect parameters names.
std::string Endpoint(const scada::SessionConnectParams& params) {
  return params.host.empty() ? params.connection_string : params.host;
}

class FailoverSessionServiceTest : public ::testing::Test {
 protected:
  FailoverSessionServiceTest() {
    // A server not listed in `reachable_` refuses the connect.
    ON_CALL(*inner_, ConnectStatus(_))
        .WillByDefault([this](scada::SessionConnectParams params) {
          connected_.push_back(params);
          const bool up = reachable_.contains(Endpoint(params));
          connected_now_ = up;
          return MakeStatus(up ? scada::Status{scada::StatusCode::Good}
                               : scada::Status{scada::StatusCode::Bad_Timeout});
        });
    ON_CALL(*inner_, IsConnected(_)).WillByDefault([this](scada::Duration*) {
      return connected_now_;
    });
    // The wrapped session's own reconnect repeats the server it last dialled.
    ON_CALL(*inner_, Reconnect()).WillByDefault([this] {
      ++reconnects_;
      if (!connected_.empty())
        connected_now_ = reachable_.contains(Endpoint(connected_.back()));
      return MakeDone();
    });
  }

  // A probe that answers each server's level from `levels_`, and records
  // whom it asked.
  ServiceLevelProbe MakeProbe() {
    return [this](scada::SessionConnectParams params) {
      probed_.push_back(params);
      auto i = levels_.find(Endpoint(params));
      return MakeLevel(
          i == levels_.end()
              ? scada::StatusOr<scada::UInt8>{scada::StatusCode::Bad_Timeout}
              : scada::StatusOr<scada::UInt8>{i->second});
    };
  }

  scada::Status Connect(FailoverSessionService& service, std::string host) {
    return WaitAwaitable(executor_,
                         service.ConnectStatus(scada::SessionConnectParams{
                             .host = std::move(host),
                             .user_name = scada::LocalizedText{u"operator"},
                             .password = scada::LocalizedText{u"secret"}}));
  }

  // The timers of the service run in real time.
  void PollUntilDialled() {
    const auto end =
        std::chrono::steady_clock::now() + std::chrono::seconds{10};
    while (connected_.empty() && std::chrono::steady_clock::now() < end)
      executor_.Poll();
  }

  std::vector<std::string> ConnectedEndpoints() const {
    std::vector<std::string> endpoints;
    for (const auto& params : connected_)
      endpoints.push_back(Endpoint(params));
    return endpoints;
  }

  TestExecutor executor_;
  std::shared_ptr<NiceMock<scada::MockSessionService>> inner_ =
      std::make_shared<NiceMock<scada::MockSessionService>>();
  std::map<std::string, scada::UInt8> levels_;
  std::set<std::string> reachable_;
  bool connected_now_ = false;
  std::vector<scada::SessionConnectParams> probed_;
  std::vector<scada::SessionConnectParams> connected_;
  int reconnects_ = 0;

  std::vector<std::string> ProbedEndpoints() const {
    std::vector<std::string> endpoints;
    for (const auto& params : probed_)
      endpoints.push_back(Endpoint(params));
    return endpoints;
  }
};

// ClientSession prefixes `opc.tcp://` to a `host`; a full URL in `host` was
// dialled as `opc.tcp://opc.tcp://...` and rejected.
TEST(SetServerAddressTest, AFullOpcUaUrlIsTheConnectionString) {
  scada::SessionConnectParams params{.host = "stale"};

  SetServerAddress(params, "opc.tcp://ua-host:4840");

  EXPECT_EQ(params.host, "");
  EXPECT_EQ(params.connection_string, "opc.tcp://ua-host:4840");
}

TEST(SetServerAddressTest, AHostAndPortIsTheHost) {
  scada::SessionConnectParams params{.connection_string = "stale"};

  SetServerAddress(params, "scada-host:2000");

  EXPECT_EQ(params.host, "scada-host:2000");
  EXPECT_EQ(params.connection_string, "");
}

TEST(SplitServerAddressesTest, TrimsAndDropsEmptyItems) {
  EXPECT_THAT(SplitServerAddresses(" opc.tcp://a:4840 ,, opc.tcp://b:4840 ,"),
              ElementsAre("opc.tcp://a:4840", "opc.tcp://b:4840"));
  EXPECT_THAT(SplitServerAddresses("localhost"), ElementsAre("localhost"));
  EXPECT_THAT(SplitServerAddresses(" , "), IsEmpty());
  EXPECT_THAT(SplitServerAddresses(""), IsEmpty());
}

// The regression to guard: one address is exactly the connect there was
// before redundant sets -- no probe, the parameters untouched.
TEST_F(FailoverSessionServiceTest, OneAddressIsAPassThrough) {
  FailoverSessionService service{inner_, MakeProbe()};
  reachable_ = {"opc.tcp://a:4840 "};

  EXPECT_TRUE(Connect(service, "opc.tcp://a:4840 "));

  EXPECT_THAT(probed_, IsEmpty());
  ASSERT_EQ(connected_.size(), 1u);
  EXPECT_EQ(connected_[0].host, "opc.tcp://a:4840 ");
  EXPECT_EQ(connected_[0].connection_string, "");
  EXPECT_EQ(connected_[0].user_name, scada::LocalizedText{u"operator"});

  EXPECT_CALL(*inner_, Reconnect());
  WaitAwaitable(executor_, service.Reconnect());
}

TEST_F(FailoverSessionServiceTest, ConnectsToTheHighestServiceLevel) {
  FailoverSessionService service{inner_, MakeProbe()};
  levels_ = {{"opc.tcp://a:4840", 100}, {"opc.tcp://b:4840", 200}};
  reachable_ = {"opc.tcp://a:4840", "opc.tcp://b:4840"};

  EXPECT_TRUE(Connect(service, "opc.tcp://a:4840, opc.tcp://b:4840"));

  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("opc.tcp://b:4840"));
  // A full URL goes in as the connection string, so ClientSession does not
  // prefix a second scheme; and the probe signs in as the login does.
  EXPECT_EQ(connected_[0].host, "");
  ASSERT_EQ(probed_.size(), 2u);
  EXPECT_EQ(probed_[0].user_name, scada::LocalizedText{u"operator"});
  EXPECT_EQ(probed_[0].password, scada::LocalizedText{u"secret"});
}

TEST_F(FailoverSessionServiceTest, ATieGoesToTheFirstListed) {
  FailoverSessionService service{inner_, MakeProbe()};
  levels_ = {{"a:4840", 200}, {"b:4840", 200}};
  reachable_ = {"a:4840", "b:4840"};

  EXPECT_TRUE(Connect(service, "a:4840,b:4840"));

  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a:4840"));
  // A bare host[:port] stays a host, as with one address.
  EXPECT_EQ(connected_[0].host, "a:4840");
}

TEST_F(FailoverSessionServiceTest, SkipsAServerThatDoesNotAnswerTheProbe) {
  FailoverSessionService service{inner_, MakeProbe()};
  levels_ = {{"b", 1}};
  reachable_ = {"a", "b"};

  EXPECT_TRUE(Connect(service, "a, b"));

  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b"));
}

// A powered-off server answers nothing at all.
TEST_F(FailoverSessionServiceTest, DoesNotWaitForAServerThatStaysSilent) {
  reachable_ = {"b"};
  levels_ = {{"b", 200}};
  FailoverSessionService service{
      inner_,
      [this, answer = MakeProbe()](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        if (Endpoint(params) == "a") {
          probed_.push_back(params);
          scada::base::AsyncCompletion never{executor_};
          co_await never.Wait();
        }
        co_return co_await answer(std::move(params));
      },
      /*probe_timeout=*/std::chrono::milliseconds{100}};

  auto result = StartAwaitable(
      executor_,
      service.ConnectStatus(scada::SessionConnectParams{.host = "a,b"}));
  EXPECT_TRUE(WaitResult(executor_, std::move(result)).good());
  // Both were asked at once: the one asked first has not answered yet.
  EXPECT_THAT(ProbedEndpoints(), ElementsAre("a", "b"));
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b"));
}

// A server keeps one session per user, so the sign-in must not run into a probe
// still under way on the same server.
TEST_F(FailoverSessionServiceTest, OverASlowLinkTheProbeEndsBeforeTheSignIn) {
  reachable_ = {"a", "b"};
  levels_ = {{"a", 100}, {"b", 200}};
  scada::base::AsyncCompletion link{executor_};
  FailoverSessionService service{
      inner_,
      [link, answer = MakeProbe()](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        co_await link.Wait();
        co_return co_await answer(std::move(params));
      },
      /*probe_timeout=*/std::chrono::milliseconds{1}};

  auto result = StartAwaitable(
      executor_,
      service.ConnectStatus(scada::SessionConnectParams{.host = "a,b"}));
  // Long after the time given to the probes; nothing may happen in it.
  const auto end =
      std::chrono::steady_clock::now() + std::chrono::milliseconds{50};
  while (std::chrono::steady_clock::now() < end)
    executor_.Poll();
  EXPECT_THAT(ConnectedEndpoints(), IsEmpty());

  link.Complete();
  EXPECT_TRUE(WaitResult(executor_, std::move(result)).good());
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b"));
}

// A server that cannot be probed, such as one that refuses the password, is
// still dialled without waiting for one that is powered off.
TEST_F(FailoverSessionServiceTest, AFailedProbeDoesNotWaitForASilentServer) {
  reachable_ = {"b"};
  FailoverSessionService service{
      inner_,
      [this, answer = MakeProbe()](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        if (Endpoint(params) == "a") {
          scada::base::AsyncCompletion never{executor_};
          co_await never.Wait();
        }
        co_return co_await answer(std::move(params));
      },
      /*probe_timeout=*/std::chrono::milliseconds{100}};

  EXPECT_TRUE(Connect(service, "a,b"));

  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b"));
}

// The levels that come after the time given to the others still choose.
TEST_F(FailoverSessionServiceTest, ARefusalAtOnceDoesNotEndTheChoice) {
  reachable_ = {"b", "c"};
  levels_ = {{"b", 100}, {"c", 200}};
  scada::base::AsyncCompletion link{executor_};
  FailoverSessionService service{
      inner_,
      [link, answer = MakeProbe()](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        if (Endpoint(params) != "a")
          co_await link.Wait();
        co_return co_await answer(std::move(params));
      },
      /*probe_timeout=*/std::chrono::milliseconds{1}};

  auto result = StartAwaitable(
      executor_,
      service.ConnectStatus(scada::SessionConnectParams{.host = "a,b,c"}));
  PollUntilDialled();
  link.Complete();

  EXPECT_TRUE(WaitResult(executor_, std::move(result)).good());
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a", "c"));
}

// The sign-in dialog offers a way out by the reason a server gave.
TEST_F(FailoverSessionServiceTest,
       ReportsTheServerThatAnsweredNotTheSilentOne) {
  ON_CALL(*inner_, ConnectStatus(_))
      .WillByDefault([this](scada::SessionConnectParams params) {
        connected_.push_back(params);
        return MakeStatus(Endpoint(params) == "b"
                              ? scada::StatusCode::Bad_UserIsAlreadyLoggedOn
                              : scada::StatusCode::Bad_Timeout);
      });
  scada::base::AsyncCompletion timed_out{executor_};
  FailoverSessionService service{
      inner_,
      [timed_out, answer = MakeProbe()](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        if (Endpoint(params) == "a")
          co_await timed_out.Wait();
        co_return co_await answer(std::move(params));
      },
      /*probe_timeout=*/std::chrono::milliseconds{1}};

  auto result = StartAwaitable(
      executor_,
      service.ConnectStatus(scada::SessionConnectParams{.host = "a,b"}));
  PollUntilDialled();
  timed_out.Complete();

  EXPECT_EQ(WaitResult(executor_, std::move(result)).code(),
            scada::StatusCode::Bad_UserIsAlreadyLoggedOn);
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b", "a"));
}

// The other way round: the first server is not there at all, and the one with
// the reason is slow to answer its probe.
TEST_F(FailoverSessionServiceTest, ReportsTheReasonOfASlowServer) {
  ON_CALL(*inner_, ConnectStatus(_))
      .WillByDefault([this](scada::SessionConnectParams params) {
        connected_.push_back(params);
        return MakeStatus(Endpoint(params) == "b"
                              ? scada::StatusCode::Bad_UserIsAlreadyLoggedOn
                              : scada::StatusCode::Bad);
      });
  scada::base::AsyncCompletion answered{executor_};
  FailoverSessionService service{
      inner_,
      [answered](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        if (Endpoint(params) == "a")
          co_return scada::StatusCode::Bad;
        co_await answered.Wait();
        co_return scada::UInt8{200};
      },
      /*probe_timeout=*/std::chrono::milliseconds{1}};

  auto result = StartAwaitable(
      executor_,
      service.ConnectStatus(scada::SessionConnectParams{.host = "a,b"}));
  PollUntilDialled();
  answered.Complete();

  EXPECT_EQ(WaitResult(executor_, std::move(result)).code(),
            scada::StatusCode::Bad_UserIsAlreadyLoggedOn);
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a", "b"));
}

// The best server's reason is the one the operator can act on.
TEST_F(FailoverSessionServiceTest, OfTwoReasonsReportsThatOfTheBestServer) {
  levels_ = {{"a", 100}, {"b", 200}, {"c", 50}};
  ON_CALL(*inner_, ConnectStatus(_))
      .WillByDefault([this](scada::SessionConnectParams params) {
        connected_.push_back(params);
        const std::string endpoint = Endpoint(params);
        return MakeStatus(
            endpoint == "a"   ? scada::StatusCode::Bad_LicenseExpired
            : endpoint == "b" ? scada::StatusCode::Bad_UserIsAlreadyLoggedOn
                              : scada::StatusCode::Bad);
      });
  FailoverSessionService service{inner_, MakeProbe()};

  EXPECT_EQ(Connect(service, "a, b, c").code(),
            scada::StatusCode::Bad_UserIsAlreadyLoggedOn);

  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b", "a", "c"));
}

// The best server may be the last one dialled.
TEST_F(FailoverSessionServiceTest, TheBestServersReasonCountsHoweverLate) {
  levels_ = {{"b", 200}};
  ON_CALL(*inner_, ConnectStatus(_))
      .WillByDefault([this](scada::SessionConnectParams params) {
        connected_.push_back(params);
        return MakeStatus(Endpoint(params) == "a"
                              ? scada::StatusCode::Bad_LicenseExpired
                              : scada::StatusCode::Bad_UserIsAlreadyLoggedOn);
      });
  scada::base::AsyncCompletion link{executor_};
  FailoverSessionService service{
      inner_,
      [link, answer = MakeProbe()](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        if (Endpoint(params) == "b")
          co_await link.Wait();
        co_return co_await answer(std::move(params));
      },
      /*probe_timeout=*/std::chrono::milliseconds{1}};

  auto result = StartAwaitable(
      executor_,
      service.ConnectStatus(scada::SessionConnectParams{.host = "a,b"}));
  PollUntilDialled();
  link.Complete();

  EXPECT_EQ(WaitResult(executor_, std::move(result)).code(),
            scada::StatusCode::Bad_UserIsAlreadyLoggedOn);
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a", "b"));
}

// Another vendor's transport error keeps its wire code, which is none of ours.
TEST_F(FailoverSessionServiceTest, AForeignTransportErrorIsNoReason) {
  levels_ = {{"a", 200}, {"b", 100}};
  ON_CALL(*inner_, ConnectStatus(_))
      .WillByDefault([this](scada::SessionConnectParams params) {
        connected_.push_back(params);
        return MakeStatus(Endpoint(params) == "a"
                              ? static_cast<scada::StatusCode>(0x8082)
                              : scada::StatusCode::Bad_UserIsAlreadyLoggedOn);
      });
  FailoverSessionService service{inner_, MakeProbe()};

  EXPECT_EQ(Connect(service, "a, b").code(),
            scada::StatusCode::Bad_UserIsAlreadyLoggedOn);
}

// Without the guard the sign-in waited for a probe that had already gone.
TEST_F(FailoverSessionServiceTest, AProbeThatThrowsIsAFailedOne) {
  reachable_ = {"a"};
  FailoverSessionService service{
      inner_,
      [](scada::SessionConnectParams) -> scada::CoStatusOr<scada::UInt8> {
        throw std::runtime_error{"no certificate"};
        co_return scada::UInt8{0};
      }};

  EXPECT_TRUE(Connect(service, "a,b"));

  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a"));
}

TEST_F(FailoverSessionServiceTest, NoProbeAnsweredTriesTheListInOrder) {
  FailoverSessionService service{inner_, MakeProbe()};
  reachable_ = {"b"};

  EXPECT_TRUE(Connect(service, "a, b, c"));

  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a", "b"));
}

TEST_F(FailoverSessionServiceTest, NothingReachableReportsAFailure) {
  FailoverSessionService service{inner_, MakeProbe()};

  const scada::Status status = Connect(service, "a, b");

  EXPECT_EQ(status.code(), scada::StatusCode::Bad_Timeout);
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a", "b"));
}

// A reconnect retries the server the session was on first, unprobed, so the
// session resumes there: a probe signing in as the same user would evict it.
TEST_F(FailoverSessionServiceTest, ReconnectResumesOnTheCurrentServer) {
  FailoverSessionService service{inner_, MakeProbe()};
  levels_ = {{"a", 100}, {"b", 200}};
  reachable_ = {"a", "b"};
  ASSERT_TRUE(Connect(service, "a, b"));
  ASSERT_THAT(ConnectedEndpoints(), ElementsAre("b"));
  probed_.clear();

  connected_now_ = false;
  WaitAwaitable(executor_, service.Reconnect());

  EXPECT_EQ(reconnects_, 1);
  EXPECT_THAT(probed_, IsEmpty());
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b"));
  EXPECT_TRUE(service.IsConnected());
}

TEST_F(FailoverSessionServiceTest, ReconnectProbesOnlyTheOtherServers) {
  FailoverSessionService service{inner_, MakeProbe()};
  levels_ = {{"a", 100}, {"b", 200}, {"c", 150}};
  reachable_ = {"a", "b", "c"};
  ASSERT_TRUE(Connect(service, "a, b, c"));
  ASSERT_THAT(ConnectedEndpoints(), ElementsAre("b"));
  probed_.clear();

  // b goes down; of the others, c serves best.
  connected_now_ = false;
  reachable_.erase("b");
  WaitAwaitable(executor_, service.Reconnect());

  EXPECT_EQ(reconnects_, 1);
  EXPECT_THAT(ProbedEndpoints(), ElementsAre("a", "c"));
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b", "c"));
  EXPECT_TRUE(service.IsConnected());
}

// The sign-in goes on without a slow server, whose probe is then still signed
// in there, or about to be; a second one would collide with it.
TEST_F(FailoverSessionServiceTest, ReconnectWaitsForTheProbeOfTheSignIn) {
  reachable_ = {"a", "b"};
  levels_ = {{"a", 100}, {"b", 200}};
  scada::base::AsyncCompletion slow{executor_};
  FailoverSessionService service{
      inner_,
      [this, slow, answer = MakeProbe()](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        auto level = answer(params);
        if (Endpoint(params) == "b")
          co_await slow.Wait();
        co_return co_await std::move(level);
      },
      /*probe_timeout=*/std::chrono::milliseconds{1},
      /*earlier_probe_timeout=*/std::chrono::hours{1}};
  ASSERT_TRUE(Connect(service, "a, b"));
  ASSERT_THAT(ConnectedEndpoints(), ElementsAre("a"));

  connected_now_ = false;
  reachable_.erase("a");
  auto result = StartAwaitable(executor_, service.Reconnect());
  executor_.Poll();
  EXPECT_THAT(ProbedEndpoints(), ElementsAre("a", "b"));
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a"));

  slow.Complete();
  WaitResult(executor_, std::move(result));
  EXPECT_THAT(ProbedEndpoints(), ElementsAre("a", "b"));
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a", "b"));
}

// Its packets may have been lost while the server was off, and the system tries
// again for minutes.
TEST_F(FailoverSessionServiceTest, ReconnectDoesNotWaitLongForAnEarlierProbe) {
  reachable_ = {"a", "b"};
  levels_ = {{"a", 100}, {"b", 200}};
  scada::base::AsyncCompletion never{executor_};
  FailoverSessionService service{
      inner_,
      [this, never, answer = MakeProbe()](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        auto level = answer(params);
        if (Endpoint(params) == "b")
          co_await never.Wait();
        co_return co_await std::move(level);
      },
      /*probe_timeout=*/std::chrono::milliseconds{1},
      /*earlier_probe_timeout=*/std::chrono::milliseconds{1}};
  ASSERT_TRUE(Connect(service, "a, b"));
  ASSERT_THAT(ConnectedEndpoints(), ElementsAre("a"));

  connected_now_ = false;
  reachable_.erase("a");
  WaitAwaitable(executor_, service.Reconnect());

  EXPECT_THAT(ProbedEndpoints(), ElementsAre("a", "b"));
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a", "b"));
  never.Complete();
  executor_.Poll();
}

// Dialling the silent one could take the system's connect timeout.
TEST_F(FailoverSessionServiceTest, AServerThatRefusedGoesBeforeASilentOne) {
  reachable_ = {"c"};
  levels_ = {{"c", 200}};
  scada::base::AsyncCompletion never{executor_};
  FailoverSessionService service{
      inner_,
      [this, never, answer = MakeProbe()](scada::SessionConnectParams params)
          -> scada::CoStatusOr<scada::UInt8> {
        auto level = answer(params);
        if (Endpoint(params) == "a")
          co_await never.Wait();
        co_return co_await std::move(level);
      },
      /*probe_timeout=*/std::chrono::milliseconds{1},
      /*earlier_probe_timeout=*/std::chrono::milliseconds{1}};
  ASSERT_TRUE(Connect(service, "a, b, c"));
  ASSERT_THAT(ConnectedEndpoints(), ElementsAre("c"));

  connected_now_ = false;
  reachable_ = {"b"};
  WaitAwaitable(executor_, service.Reconnect());

  EXPECT_THAT(ConnectedEndpoints().back(), "b");
  EXPECT_THAT(ConnectedEndpoints(), Not(Contains("a")));
  never.Complete();
  executor_.Poll();
}

TEST_F(FailoverSessionServiceTest, AnAddressListedTwiceIsAskedOnce) {
  reachable_ = {"a"};
  levels_ = {{"a", 200}};
  FailoverSessionService service{inner_, MakeProbe()};

  EXPECT_TRUE(Connect(service, "a, a"));

  EXPECT_THAT(ProbedEndpoints(), ElementsAre("a"));
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a"));
}

TEST_F(FailoverSessionServiceTest, ReconnectWithAllDownTriesTheOthersInOrder) {
  FailoverSessionService service{inner_, MakeProbe()};
  levels_ = {{"b", 200}};
  reachable_ = {"a", "b", "c"};
  ASSERT_TRUE(Connect(service, "a, b, c"));
  ASSERT_THAT(ConnectedEndpoints(), ElementsAre("b"));
  probed_.clear();

  connected_now_ = false;
  levels_.clear();
  reachable_.clear();
  WaitAwaitable(executor_, service.Reconnect());

  EXPECT_EQ(reconnects_, 1);
  EXPECT_THAT(ProbedEndpoints(), ElementsAre("a", "c"));
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b", "a", "c"));
  EXPECT_FALSE(service.IsConnected());

  // The next attempt still starts from b -- by name now, since the wrapped
  // session last dialled c -- and finds it back.
  reachable_ = {"b"};
  WaitAwaitable(executor_, service.Reconnect());

  EXPECT_EQ(reconnects_, 1);
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("b", "a", "c", "b"));
  EXPECT_TRUE(service.IsConnected());
}

TEST_F(FailoverSessionServiceTest, ReconnectLeavesAnUpSessionAlone) {
  FailoverSessionService service{inner_, MakeProbe()};
  levels_ = {{"a", 100}};
  reachable_ = {"a", "b"};
  ASSERT_TRUE(Connect(service, "a, b"));
  probed_.clear();

  WaitAwaitable(executor_, service.Reconnect());

  EXPECT_THAT(probed_, IsEmpty());
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a"));
}

TEST_F(FailoverSessionServiceTest, ReconnectAfterDisconnectDoesNothing) {
  FailoverSessionService service{inner_, MakeProbe()};
  reachable_ = {"a", "b"};
  ASSERT_TRUE(Connect(service, "a, b"));
  WaitAwaitable(executor_, service.Disconnect());
  connected_now_ = false;

  // The wrapped session is asked, and has nothing to repeat either.
  EXPECT_CALL(*inner_, Reconnect());
  WaitAwaitable(executor_, service.Reconnect());

  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a"));
}

// A backend with no ServiceLevel (gRPC, Vidicon) tries the list in order on
// connect and on reconnect.
TEST_F(FailoverSessionServiceTest, WithoutAProbeUsesListOrder) {
  FailoverSessionService service{inner_, ServiceLevelProbe{}};
  reachable_ = {"a", "b"};

  ASSERT_TRUE(Connect(service, "a, b"));
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a"));

  connected_now_ = false;
  reachable_.erase("a");
  WaitAwaitable(executor_, service.Reconnect());

  EXPECT_EQ(reconnects_, 1);
  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("a", "b"));
  EXPECT_TRUE(service.IsConnected());
}

TEST_F(FailoverSessionServiceTest, ReadsTheSetFromTheConnectionString) {
  FailoverSessionService service{inner_, ServiceLevelProbe{}};
  reachable_ = {"TCP;Host=b"};

  EXPECT_TRUE(WaitAwaitable(
      executor_, service.ConnectStatus(scada::SessionConnectParams{
                     .connection_string = "TCP;Host=a, TCP;Host=b"})));

  EXPECT_THAT(ConnectedEndpoints(), ElementsAre("TCP;Host=a", "TCP;Host=b"));
  EXPECT_EQ(connected_[1].host, "");
}

}  // namespace
