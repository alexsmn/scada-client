#include "services/alias_service.h"

#include "base/test/test_executor.h"
#include "model/data_items_node_ids.h"
#include "node_service/test/fake_node_service.h"
#include "scada/standard_node_ids.h"
#include "scada/view_service_mock.h"

#include <format>
#include <gmock/gmock.h>
#include <map>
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
  }

 protected:
  scada::StatusOr<std::vector<scada::BrowseResult>> Answer(
      const std::vector<scada::BrowseDescription>& inputs) const {
    if (failure_)
      return *failure_;
    std::vector<scada::BrowseResult> results(inputs.size());
    for (size_t i = 0; i < inputs.size(); ++i) {
      results[i].status_code = scada::StatusCode::Good;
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
      for (const scada::NodeId& target :
           aliases_.at(inputs[i].node_id.string_id())) {
        results[i].references.push_back(
            {.reference_type_id = scada::data_items::id::AliasOf,
             .node_id = target});
      }
    }
    return results;
  }

  AliasService MakeService() {
    return AliasService{AliasServiceContext{
        .logger_ = nullptr,
        .executor_ = executor_,
        .scada_client_ =
            scada::client{scada::services{.view_service = view_service_.get()}},
        .node_service_ = node_service_,
        .retry_delay_ = std::chrono::milliseconds::zero()}};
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
  const std::shared_ptr<NiceMock<scada::MockViewService>> view_service_ =
      std::make_shared<NiceMock<scada::MockViewService>>();
  std::map<std::string, std::vector<scada::NodeId>> aliases_;
  scada::StatusCode folder_status_ = scada::StatusCode::Good;
  std::optional<scada::Status> failure_;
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
  EXPECT_THAT(requests_, ElementsAre(1, 1000, 1000, 500));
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

}  // namespace
