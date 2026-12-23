#include "services/connection_manager.h"

#include "base/async_completion.h"
#include "base/memory_settings_store.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "common/routing_data_services.h"
#include "scada/standard_node_ids.h"

#include <boost/json/parse.hpp>
#include <gtest/gtest.h>

#include <chrono>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

ConnectionDefinition PlantB() {
  return {.display_name = u"Plant B",
          .server_uri = "urn:plant-b",
          .endpoint = "opc.tcp://plant-b:4840",
          .security_mode = scada::SessionSecuritySettings::Mode::SignAndEncrypt,
          .user_name = u"operator"};
}

ConnectionDefinition PlantC() {
  return {.display_name = u"Plant C",
          .server_uri = "urn:plant-c",
          .endpoint = "opc.tcp://plant-c:4840"};
}

TEST(ConnectionDefinitionsTest, RoundTripThroughJson) {
  const std::vector<ConnectionDefinition> definitions = {PlantB(), PlantC()};
  EXPECT_EQ(
      ConnectionDefinitionsFromJson(ConnectionDefinitionsToJson(definitions)),
      definitions);
}

TEST(ConnectionDefinitionsTest, RoundTripThroughTheSettingsStore) {
  MemorySettingsStore store;
  EXPECT_TRUE(ReadConnectionDefinitions(store).empty());
  WriteConnectionDefinitions(store, {PlantB()});
  EXPECT_EQ(ReadConnectionDefinitions(store),
            std::vector<ConnectionDefinition>{PlantB()});
}

TEST(ConnectionDefinitionsTest, SkipsWhatIsNotAConnection) {
  // No endpoint, no server URI, not an object; a missing name is the URI.
  const boost::json::value json = boost::json::parse(R"([
    {"server_uri": "urn:a"},
    {"endpoint": "opc.tcp://b"},
    42,
    {"server_uri": "urn:c", "endpoint": "opc.tcp://c"}
  ])");
  const std::vector<ConnectionDefinition> definitions =
      ConnectionDefinitionsFromJson(json);
  ASSERT_EQ(definitions.size(), 1u);
  EXPECT_EQ(definitions[0].display_name, u"urn:c");
  EXPECT_EQ(definitions[0].security_mode,
            scada::SessionSecuritySettings::Mode::None);
}

TEST(ConnectionDefinitionsTest, AnUnreadableSettingIsAnEmptyList) {
  MemorySettingsStore store;
  store.Write(kConnectionsSettingName, std::string_view{"not json ["});
  EXPECT_TRUE(ReadConnectionDefinitions(store).empty());
}

// The primary's view service: every node has no references.
class EmptyView final : public scada::ViewService {
 public:
  scada::CoStatusOr<std::vector<scada::BrowseResult>> Browse(
      scada::ServiceContext,
      std::vector<scada::BrowseDescription> inputs) override {
    co_return std::vector<scada::BrowseResult>(inputs.size());
  }
  scada::CoStatusOr<std::vector<scada::BrowsePathResult>> TranslateBrowsePaths(
      scada::ServiceContext,
      std::vector<scada::BrowsePath> inputs) override {
    co_return std::vector<scada::BrowsePathResult>(inputs.size());
  }
};

// A session that signs in -- once `release` completes, when it is given one --
// and can be dropped from the server's side.
class FakeSession final : public scada::SessionService {
 public:
  explicit FakeSession(std::optional<scada::base::AsyncCompletion> release)
      : release_{std::move(release)} {}

  // How many sign-ins have started, finished or not.
  int sign_ins_started() const { return sign_ins_started_; }

  // The server ends the session.
  void Drop(scada::Status status) {
    connected_ = false;
    state_changed_(false, status);
  }

  scada::CoStatus ConnectStatus(scada::SessionConnectParams) override {
    ++sign_ins_started_;
    if (release_)
      co_await release_->Wait();
    connected_ = true;
    co_return scada::StatusCode::Good;
  }
  Awaitable<void> Connect(scada::SessionConnectParams params) override {
    (void)co_await ConnectStatus(std::move(params));
  }
  Awaitable<void> Reconnect() override { co_return; }
  Awaitable<void> Disconnect() override { co_return; }
  bool IsConnected(scada::Duration* ping_delay) const override {
    if (ping_delay)
      *ping_delay = scada::Duration::zero();
    return connected_;
  }
  scada::NodeId GetUserId() const override { return {}; }
  std::uint32_t GetAccessRights() const override { return 0; }
  std::string GetHostName() const override { return {}; }
  bool IsScada() const override { return false; }
  boost::signals2::scoped_connection SubscribeSessionStateChanged(
      const SessionStateChangedCallback& callback) override {
    return state_changed_.connect(callback);
  }
  scada::SessionDebugger* GetSessionDebugger() override { return nullptr; }

 private:
  const std::optional<scada::base::AsyncCompletion> release_;
  int sign_ins_started_ = 0;
  bool connected_ = false;
  boost::signals2::signal<void(bool, const scada::Status&)> state_changed_;
};

class ConnectionManagerTest : public testing::Test {
 protected:
  ConnectionManagerTest() {
    routing_.AddConnection(scada::kPrimaryConnection,
                           {.view_service = &primary_view_});
  }

  ConnectionManager& manager() {
    if (!manager_) {
      manager_ = std::make_unique<ConnectionManager>(ConnectionManagerContext{
          .executor_ = executor_,
          .namespace_table_ = table_,
          .routing_ = routing_,
          // No backend unless a test asks for sessions: every connection is
          // registered and stays signed out.
          .create_services_ =
              [this](scada::ConnectionId id) -> std::optional<DataServices> {
            created_.push_back(id);
            if (!with_sessions_)
              return std::nullopt;
            auto session = std::make_shared<FakeSession>(release_);
            sessions_[id] = session;
            return DataServices{.session_service_ = session};
          },
          .ask_password_ = [this](const ConnectionDefinition& definition)
              -> Awaitable<std::optional<std::u16string>> {
            asked_.push_back(definition.user_name);
            if (prompt_answered_)
              co_await prompt_answered_->Wait();
            co_return std::u16string{u"secret"};
          },
          .reconnect_delays_ = {},
          .on_dropped_ =
              [this](const ConnectionDefinition& definition,
                     const scada::Status& status, std::chrono::milliseconds) {
                dropped_.emplace_back(definition.display_name, status);
              }});
    }
    return *manager_;
  }

  std::vector<scada::ReferenceDescription> RootFolderReferences() {
    const auto results = WaitAwaitable(
        executor_, routing_.Browse({}, {{.node_id = {scada::id::RootFolder}}}));
    return results.ok() ? (*results)[0].references
                        : std::vector<scada::ReferenceDescription>{};
  }

  TestExecutor executor_;
  EmptyView primary_view_;
  std::shared_ptr<scada::ConnectionNamespaceTable> table_ =
      std::make_shared<scada::ConnectionNamespaceTable>();
  RoutingDataServices routing_{executor_, table_};
  std::vector<scada::ConnectionId> created_;
  std::vector<std::u16string> asked_;
  // Whether connections get a FakeSession, and what their sign-ins wait for.
  bool with_sessions_ = false;
  std::optional<scada::base::AsyncCompletion> release_;
  // What a password prompt waits for before it is answered; none waits when
  // unset.
  std::optional<scada::base::AsyncCompletion> prompt_answered_;
  std::map<scada::ConnectionId, std::shared_ptr<FakeSession>> sessions_;
  std::vector<std::pair<std::u16string, scada::Status>> dropped_;
  std::unique_ptr<ConnectionManager> manager_;
};

TEST_F(ConnectionManagerTest, EachConnectionIsARootEvenBeforeItSignsIn) {
  WaitAwaitable(executor_, manager().ConnectAll({PlantB(), PlantC()}));
  const std::vector<scada::ReferenceDescription> roots = RootFolderReferences();
  ASSERT_EQ(roots.size(), 2u);
  EXPECT_EQ(roots[0].display_name, scada::LocalizedText{u"Plant B"});
  EXPECT_EQ(roots[1].display_name, scada::LocalizedText{u"Plant C"});

  const std::vector<ConnectionManager::State> states = manager().states();
  ASSERT_EQ(states.size(), 2u);
  EXPECT_FALSE(states[0].connected);
  EXPECT_TRUE(states[0].status.bad());
}

TEST_F(ConnectionManagerTest, ConnectionIdsAreNotThePrimarysAndStayPerServer) {
  WaitAwaitable(executor_, manager().ConnectAll({PlantB(), PlantC()}));
  const auto b = manager().FindByServerUri("urn:plant-b");
  const auto c = manager().FindByServerUri("urn:plant-c");
  ASSERT_TRUE(b && c);
  EXPECT_NE(*b, scada::kPrimaryConnection);
  EXPECT_NE(*b, *c);
  // A second ConnectAll in another order keeps each server's id, so its
  // nodes keep their local indexes.
  WaitAwaitable(executor_, manager().ConnectAll({PlantC(), PlantB()}));
  EXPECT_EQ(manager().FindByServerUri("urn:plant-b"), b);
  EXPECT_EQ(manager().FindByServerUri("urn:plant-c"), c);
  EXPECT_EQ(manager().FindByServerUri("urn:absent"), std::nullopt);
}

TEST_F(ConnectionManagerTest, OnlyAConnectionWithAUserIsAskedForAPassword) {
  WaitAwaitable(executor_, manager().ConnectAll({PlantB(), PlantC()}));
  EXPECT_EQ(asked_, std::vector<std::u16string>{u"operator"});
  EXPECT_EQ(created_.size(), 2u);
}

TEST_F(ConnectionManagerTest, TwoConnectionsWithOneServerUriKeepTheFirst) {
  ConnectionDefinition copy = PlantB();
  copy.display_name = u"Plant B again";
  WaitAwaitable(executor_, manager().ConnectAll({PlantB(), copy}));
  ASSERT_EQ(manager().states().size(), 1u);
  EXPECT_EQ(manager().states()[0].definition.display_name, u"Plant B");
}

TEST_F(ConnectionManagerTest, DisconnectAllRemovesTheRoots) {
  WaitAwaitable(executor_, manager().ConnectAll({PlantB()}));
  WaitAwaitable(executor_, manager().DisconnectAll());
  EXPECT_TRUE(RootFolderReferences().empty());
  EXPECT_TRUE(manager().states().empty());
}

TEST_F(ConnectionManagerTest, StateChangesAreAnnounced) {
  int changes = 0;
  auto connection = manager().SubscribeStateChanged([&] { ++changes; });
  WaitAwaitable(executor_, manager().ConnectAll({PlantB()}));
  EXPECT_GT(changes, 0);
}

TEST_F(ConnectionManagerTest, AServerNoDefinitionNamesStillGetsAnId) {
  // A stored reference may name a server the list does not (yet) have.
  const scada::ConnectionId reserved = manager().ConnectionIdFor("urn:old");
  EXPECT_NE(reserved, scada::kPrimaryConnection);
  EXPECT_EQ(manager().ConnectionIdFor("urn:old"), reserved);
  EXPECT_EQ(manager().ServerUriOf(reserved), "urn:old");
  EXPECT_EQ(manager().ServerUriOf(scada::kPrimaryConnection), std::nullopt);
  // When the list names it later, it connects under the id already given.
  ConnectionDefinition old = PlantC();
  old.server_uri = "urn:old";
  WaitAwaitable(executor_, manager().ConnectAll({old}));
  EXPECT_EQ(manager().FindByServerUri("urn:old"), reserved);
}

TEST_F(ConnectionManagerTest, ANamespaceOfAnotherConnectionHasItsUri) {
  const scada::NamespaceIndex index =
      table_->GetOrAdd(/*connection=*/2, "urn:vendor:plc");
  EXPECT_EQ(manager().NamespaceUriOf(index), "urn:vendor:plc");
  EXPECT_EQ(manager().NamespaceUriOf(index + 1), std::nullopt);
}

TEST_F(ConnectionManagerTest, ServersSignInConcurrently) {
  // Neither server answers until released: one signed in after the other
  // would have only the first one started.
  with_sessions_ = true;
  release_.emplace(executor_);
  bool done = false;
  CoSpawn(executor_, [&]() -> Awaitable<void> {
    co_await manager().ConnectAll({PlantB(), PlantC()});
    done = true;
  });
  Drain(executor_);
  ASSERT_EQ(sessions_.size(), 2u);
  for (const auto& [id, session] : sessions_)
    EXPECT_EQ(session->sign_ins_started(), 1) << "connection " << id;
  EXPECT_FALSE(done);

  release_->Complete();
  Drain(executor_);
  EXPECT_TRUE(done);
  for (const ConnectionManager::State& state : manager().states())
    EXPECT_TRUE(state.connected) << state.definition.server_uri;
  // The passwords were still asked for, and one at a time.
  EXPECT_EQ(asked_, std::vector<std::u16string>{u"operator"});
}

TEST_F(ConnectionManagerTest, ASignOutDuringAPromptSignsNothingIn) {
  with_sessions_ = true;
  prompt_answered_.emplace(executor_);
  CoSpawn(executor_, [&]() -> Awaitable<void> {
    co_await manager().ConnectAll({PlantB(), PlantC()});
  });
  Drain(executor_);
  ASSERT_EQ(asked_, std::vector<std::u16string>{u"operator"});

  // The client signs out while the prompt is still open; the operator then
  // answers it.
  WaitAwaitable(executor_, manager().DisconnectAll());
  prompt_answered_->Complete();
  Drain(executor_);

  EXPECT_TRUE(created_.empty());
  EXPECT_TRUE(manager().states().empty());
}

TEST_F(ConnectionManagerTest, ADropIsReportedOnceAndASignOutIsNot) {
  with_sessions_ = true;
  WaitAwaitable(executor_, manager().ConnectAll({PlantB(), PlantC()}));
  const scada::ConnectionId c = *manager().FindByServerUri("urn:plant-c");
  sessions_.at(c)->Drop(scada::Status{scada::StatusCode::Bad_Timeout});
  Drain(executor_);
  ASSERT_EQ(dropped_.size(), 1u);
  EXPECT_EQ(dropped_[0].first, u"Plant C");
  EXPECT_EQ(dropped_[0].second.code(), scada::StatusCode::Bad_Timeout);

  // Signing out is the client's own doing, not a drop.
  WaitAwaitable(executor_, manager().DisconnectAll());
  EXPECT_EQ(dropped_.size(), 1u);
}

}  // namespace
