#include "services/alias_service.h"

#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "model/data_items_node_ids.h"
#include "model/namespaces.h"
#include "model/node_id_util.h"
#include "node_service/test/fake_node_service.h"
#include "scada/attribute_service_mock.h"
#include "scada/session_service_mock.h"
#include "scada/standard_node_ids.h"
#include "scada/view_service_mock.h"

#include <boost/signals2/signal.hpp>
#include <format>
#include <gmock/gmock.h>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using namespace testing;

constexpr scada::NodeId kNode1{1, 1};
constexpr scada::NodeId kNode2{2, 1};

class AliasServiceTest : public Test {
 public:
  AliasServiceTest() {
    ON_CALL(*view_service_, Browse)
        .WillByDefault([this](scada::ServiceContext,
                              std::vector<scada::BrowseDescription> inputs) {
          requests_.push_back(inputs.size());
          return scada::MakeViewResult<scada::BrowseResult>(Answer(inputs));
        });
    ON_CALL(*attribute_service_, Read)
        .WillByDefault([this](scada::ServiceContext,
                              std::vector<scada::ReadValueId> inputs) {
          return scada::MakeAttributeResult<scada::DataValue>(
              ReadAddresses(inputs));
        });
    ON_CALL(session_service_, SubscribeSessionStateChanged)
        .WillByDefault(
            [this](const scada::SessionService::SessionStateChangedCallback&
                       callback) {
              return boost::signals2::scoped_connection{
                  session_state_.connect(callback)};
            });
  }

 protected:
  scada::StatusOr<std::vector<scada::BrowseResult>> Answer(
      const std::vector<scada::BrowseDescription>& inputs) const {
    if (failure_)
      return *failure_;
    if (inputs.size() > max_nodes_per_browse_)
      return scada::Status{scada::StatusCode::Bad_TooManyOperations};
    std::vector<scada::BrowseResult> results(inputs.size());
    for (size_t i = 0; i < inputs.size(); ++i) {
      results[i].status_code = scada::StatusCode::Good;
      if (inputs[i].node_id == scada::data_items::id::ShortNames) {
        results[i].status_code = short_names_status_;
        for (scada::NumericId row = 0; row < short_names_.size(); ++row) {
          results[i].references.push_back(
              {.reference_type_id = scada::id::Organizes,
               .node_id = ShortNameId(row),
               .display_name =
                   scada::ToLocalizedText(short_names_[row].first)});
        }
        continue;
      }
      if (inputs[i].node_id == scada::data_items::id::Aliases) {
        results[i].status_code = folder_status_;
        for (const auto& [name, targets] : aliases_) {
          results[i].references.push_back(
              {.reference_type_id = scada::id::Organizes,
               .node_id = scada::NodeId{name, 5},
               .browse_name = scada::QualifiedName{name}});
        }
        continue;
      }
      EXPECT_EQ(inputs[i].reference_type_id, scada::data_items::id::AliasOf);
      if (inputs[i].node_id.string_id() == broken_alias_) {
        results[i].status_code = broken_status_;
        continue;
      }
      for (const scada::NodeId& target :
           aliases_.at(inputs[i].node_id.string_id())) {
        results[i].references.push_back(
            {.reference_type_id = scada::data_items::id::AliasOf,
             .node_id = target});
      }
    }
    return results;
  }

  static scada::NodeId ShortNameId(scada::NumericId row) {
    return {row + 1, scada::NamespaceIndexes::SHORT_NAME};
  }

  // The Address of each row of the table of short names asked for.
  std::vector<scada::DataValue> ReadAddresses(
      const std::vector<scada::ReadValueId>& inputs) const {
    std::vector<scada::DataValue> values;
    for (const scada::ReadValueId& input : inputs) {
      scada::DataValue value =
          scada::MakeReadError(scada::StatusCode::Bad_WrongNodeId);
      for (scada::NumericId row = 0; row < short_names_.size(); ++row) {
        if (input.node_id ==
            scada::MakeNestedNodeId(ShortNameId(row), "Address")) {
          value = scada::MakeReadResult(short_names_[row].second);
        }
      }
      values.push_back(std::move(value));
    }
    return values;
  }

  AliasService MakeService() {
    return AliasService{
        AliasServiceContext{.logger_ = nullptr,
                            .executor_ = executor_,
                            .scada_client_ = scada::client{scada::services{
                                .attribute_service = attribute_service_.get(),
                                .view_service = view_service_.get()}},
                            .node_service_ = node_service_,
                            .session_service_ = &session_service_,
                            .retry_delay_ = retry_delay_}};
  }

  // The answer for `name`: a node, a null one for a refusal, or nullopt while
  // there is none.
  std::optional<scada::NodeId> Resolve(AliasService& service,
                                       std::string_view name) {
    auto answer = std::make_shared<std::optional<scada::NodeId>>();
    service.Resolve(name, [answer](const scada::Status& status,
                                   const scada::NodeId& node_id) {
      EXPECT_EQ(static_cast<bool>(status), !node_id.is_null());
      *answer = node_id;
    });
    executor_.Poll();
    return *answer;
  }

  TestExecutor executor_;
  FakeNodeService node_service_;
  boost::signals2::signal<void(bool, const scada::Status&)> session_state_;
  NiceMock<scada::MockSessionService> session_service_;
  const std::shared_ptr<NiceMock<scada::MockViewService>> view_service_ =
      std::make_shared<NiceMock<scada::MockViewService>>();
  const std::shared_ptr<NiceMock<scada::MockAttributeService>>
      attribute_service_ =
          std::make_shared<NiceMock<scada::MockAttributeService>>();
  // The table of short names: name and address.
  std::vector<std::pair<std::string, std::string>> short_names_;
  scada::StatusCode short_names_status_ = scada::StatusCode::Good;
  std::map<std::string, std::vector<scada::NodeId>> aliases_;
  scada::StatusCode folder_status_ = scada::StatusCode::Good;
  std::optional<scada::Status> failure_;
  size_t max_nodes_per_browse_ = 1000;
  std::string broken_alias_;
  scada::StatusCode broken_status_ = scada::StatusCode::Bad;
  std::chrono::milliseconds retry_delay_ = std::chrono::milliseconds::zero();
  // The size of each Browse.
  std::vector<size_t> requests_;
};

TEST_F(AliasServiceTest, FindsATagByItsWholeAddress) {
  aliases_ = {{R"(Demo.IEC104.3\PS1.Ua)", {kNode1}}, {"u35_s1", {kNode2}}};
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, R"({Demo.IEC104.3\PS1.Ua})"), kNode1);
  EXPECT_EQ(Resolve(service, "u35_s1"), kNode2);
  EXPECT_EQ(Resolve(service, R"({Demo.IEC104.3\PS2.Ua})"), scada::NodeId{});
}

TEST_F(AliasServiceTest, FindsATagByTheProjectsShortName) {
  aliases_ = {{R"(Demo.IEC104.3\PS1.Ua)", {kNode1}}, {"[Bay]Ub", {kNode2}}};
  short_names_ = {{"Link", "Demo.IEC104.3"}, {"Bay", R"([Link]\PS1.)"}};
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, "{[Bay]Ua}"), kNode1);
  EXPECT_EQ(Resolve(service, R"({[link]\PS1.Ua})"), kNode1);
  EXPECT_EQ(Resolve(service, R"({Demo.IEC104.3\PS1.Ub})"), kNode2);
  EXPECT_EQ(Resolve(service, "{[South]Ua}"), scada::NodeId{});
  EXPECT_EQ(service.ExpandShortNames("{[Bay]Ua}"), R"({Demo.IEC104.3\PS1.Ua})");
}

TEST_F(AliasServiceTest, AServerWithoutShortNamesHasItsAliases) {
  aliases_ = {{"u35_s1", {kNode1}}};
  short_names_status_ = scada::StatusCode::Bad_WrongNodeId;
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, "u35_s1"), kNode1);
}

TEST_F(AliasServiceTest, FollowsAnEditOfAShortName) {
  aliases_ = {{R"(Demo.IEC104.3\PS1.Ua)", {kNode1}}};
  short_names_ = {{"Link", ""}};
  AliasService service = MakeService();
  EXPECT_EQ(Resolve(service, "{[Link]PS1.Ua}"), scada::NodeId{});

  short_names_ = {{"Link", R"(Demo.IEC104.3\)"}};
  node_service_.EmitNodeSemanticChanged(ShortNameId(0));
  executor_.Poll();
  EXPECT_EQ(Resolve(service, "{[Link]PS1.Ua}"), kNode1);

  short_names_.clear();
  node_service_.EmitModelChanged(
      {.node_id = scada::data_items::id::ShortNames,
       .verb = scada::ModelChangeEvent::ReferenceDeleted});
  executor_.Poll();
  EXPECT_EQ(Resolve(service, "{[Link]PS1.Ua}"), scada::NodeId{});
}

TEST_F(AliasServiceTest, AnAliasOfSeveralNodesNamesNone) {
  aliases_ = {{"u35_s1", {kNode1, kNode2}}};
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, "u35_s1"), scada::NodeId{});
}

TEST_F(AliasServiceTest, ReadsThousandsOfAliasesInAFewRequests) {
  for (int i = 0; i < 2500; ++i)
    aliases_[std::format(R"(Demo.IEC104.3\PS{}.Ua)", i)] = {kNode2};
  aliases_[R"(Demo.IEC104.3\PS2499.Ua)"] = {kNode1};
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, R"({Demo.IEC104.3\PS2499.Ua})"), kNode1);
  EXPECT_THAT(requests_, ElementsAre(1, 1, 500, 500, 500, 500, 500));
}

TEST_F(AliasServiceTest, AServerWithoutAliasesAnswersAtOnce) {
  folder_status_ = scada::StatusCode::Bad_WrongNodeId;
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, "u35_s1"), scada::NodeId{});
}

TEST_F(AliasServiceTest, ReadsAgainAfterAFailure) {
  aliases_ = {{"u35_s1", {kNode1}}};
  failure_ = scada::StatusCode::Bad_Disconnected;
  AliasService service = MakeService();
  int answers = 0;
  scada::NodeId found;
  service.Resolve("u35_s1", [&](const scada::Status&, const scada::NodeId& id) {
    ++answers;
    found = id;
  });
  EXPECT_CALL(*view_service_, Browse)
      .WillOnce([this](scada::ServiceContext,
                       std::vector<scada::BrowseDescription> inputs) {
        auto refused =
            scada::MakeViewResult<scada::BrowseResult>(Answer(inputs));
        failure_.reset();
        return refused;
      })
      .WillRepeatedly([this](scada::ServiceContext,
                             std::vector<scada::BrowseDescription> inputs) {
        return scada::MakeViewResult<scada::BrowseResult>(Answer(inputs));
      });

  // The retry comes through a timer of no length, which one poll may miss.
  for (int i = 0; i < 1000 && answers == 0; ++i)
    executor_.Poll();

  EXPECT_EQ(answers, 1);
  EXPECT_EQ(found, kNode1);
}

TEST_F(AliasServiceTest, FollowsAChangeOfTheAliases) {
  AliasService service = MakeService();
  EXPECT_EQ(Resolve(service, "u35_s1"), scada::NodeId{});

  aliases_ = {{"u35_s1", {kNode1}}};
  node_service_.EmitModelChanged(
      {.node_id = scada::data_items::id::Aliases,
       .verb = scada::ModelChangeEvent::ReferenceAdded});
  executor_.Poll();

  EXPECT_EQ(Resolve(service, "u35_s1"), kNode1);
}

TEST_F(AliasServiceTest, AsksAServerWithALowerLimitAboutFewer) {
  for (int i = 0; i < 300; ++i)
    aliases_[std::format("u{}", i)] = {kNode2};
  aliases_["u299"] = {kNode1};
  max_nodes_per_browse_ = 100;
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, "u299"), kNode1);
  EXPECT_EQ(Resolve(service, "u0"), kNode2);
}

// Who waits hears of it; the next read may still succeed.
TEST_F(AliasServiceTest, ARefusalIsAnAnswer) {
  aliases_ = {{"u35_s1", {kNode1}}};
  failure_ = scada::StatusCode::Bad_UserAccessDenied;
  retry_delay_ = std::chrono::hours{1};
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, "u35_s1"), scada::NodeId{});
}

// An index with a hole would call an existing tag missing.
TEST_F(AliasServiceTest, OneAliasNotReadFailsTheWholeRead) {
  aliases_ = {{"u1", {kNode1}}, {"u2", {kNode2}}};
  broken_alias_ = "u2";
  broken_status_ = scada::StatusCode::Bad_Disconnected;
  retry_delay_ = std::chrono::hours{1};
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, "u2"), std::nullopt);

  broken_alias_.clear();
  session_state_(true, scada::StatusCode::Good);
  EXPECT_EQ(Resolve(service, "u2"), kNode2);
}

TEST_F(AliasServiceTest, AnAliasRemovedMeanwhileIsNone) {
  aliases_ = {{"u1", {kNode1}}, {"u2", {kNode2}}};
  broken_alias_ = "u2";
  broken_status_ = scada::StatusCode::Bad_WrongNodeId;
  AliasService service = MakeService();

  EXPECT_EQ(Resolve(service, "u2"), scada::NodeId{});
  EXPECT_EQ(Resolve(service, "u1"), kNode1);
}

TEST_F(AliasServiceTest, ReadsAgainWhenTheConnectionIsBack) {
  AliasService service = MakeService();
  EXPECT_EQ(Resolve(service, "u35_s1"), scada::NodeId{});

  aliases_ = {{"u35_s1", {kNode1}}};
  session_state_(false, scada::StatusCode::Bad_Disconnected);
  session_state_(true, scada::StatusCode::Good);
  executor_.Poll();

  EXPECT_EQ(Resolve(service, "u35_s1"), kNode1);
}

TEST_F(AliasServiceTest, AChangeDuringAReadIsNotLost) {
  aliases_ = {{"u1", {kNode1}}};
  AliasService service = MakeService();
  bool changed = false;
  ON_CALL(*view_service_, Browse)
      .WillByDefault([&](scada::ServiceContext,
                         std::vector<scada::BrowseDescription> inputs) {
        auto answer =
            scada::MakeViewResult<scada::BrowseResult>(Answer(inputs));
        // After the folder was read, and before the read ended.
        if (!std::exchange(changed, true)) {
          aliases_["u2"] = {kNode2};
          node_service_.EmitModelChanged(
              {.node_id = scada::data_items::id::Aliases,
               .verb = scada::ModelChangeEvent::ReferenceAdded});
        }
        return answer;
      });
  Drain(executor_);

  EXPECT_EQ(Resolve(service, "u2"), kNode2);
}

// A callback closes the display's session, and the service with it.
TEST_F(AliasServiceTest, ACallbackMayDestroyTheService) {
  aliases_ = {{"u1", {kNode1}}, {"u2", {kNode2}}};
  auto service = std::make_unique<AliasService>(AliasServiceContext{
      .executor_ = executor_,
      .scada_client_ =
          scada::client{scada::services{.view_service = view_service_.get()}},
      .node_service_ = node_service_});
  int answers = 0;
  for (const char* name : {"u1", "u2"}) {
    service->Resolve(name, [&](const scada::Status&, const scada::NodeId&) {
      ++answers;
      service.reset();
    });
  }
  executor_.Poll();

  EXPECT_EQ(answers, 1);
}

TEST_F(AliasServiceTest, ACallbackMayAskForMore) {
  aliases_ = {{"u1", {kNode1}}, {"u2", {kNode2}}};
  AliasService service = MakeService();
  scada::NodeId second;
  service.Resolve("u1", [&](const scada::Status&, const scada::NodeId&) {
    service.Resolve("u2", [&](const scada::Status&, const scada::NodeId& id) {
      second = id;
    });
  });
  executor_.Poll();

  EXPECT_EQ(second, kNode2);
}

}  // namespace
