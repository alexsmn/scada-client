#include "modules/node_table/node_table_model.h"

#include "address_space/generic_node_factory.h"
#include "address_space/node_factory_util.h"
#include "address_space/test/scada_test_address_space.h"
#include "aui/dialog_service_mock.h"
#include "base/any_executor.h"
#include "base/async_completion.h"
#include "base/check.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "common/node_state.h"
#include "events/view_events_subscription.h"
#include "model/data_items_node_ids.h"
#include "model/history_node_ids.h"
#include "model/namespaces.h"
#include "model/node_id_util.h"
#include "node_service/node_fetch_status.h"
#include "node_service/v3/node_fetcher.h"
#include "node_service/v3/node_service_impl.h"
#include "properties/property_context.h"
#include "properties/property_service.h"
#include "scada/attribute_service_mock.h"
#include "scada/co_result.h"
#include "scada/monitored_item_service_mock.h"
#include "scada/status.h"
#include "services/task_manager_mock.h"

#include <boost/signals2/connection.hpp>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>

namespace {

using namespace testing;

constexpr scada::NodeId kGroupId{1, scada::NamespaceIndexes::GROUP};

// Controllable v3::NodeFetcher (mirrors the node_property_model harness): each
// FetchNode suspends until the test calls CompleteFetch, so the test drives the
// exact moment a node's data becomes available and thus when the model's
// SetParentNode coroutine resumes.
class ControllableNodeFetcher : public v3::NodeFetcher {
 public:
  ControllableNodeFetcher(AnyExecutor executor,
                          scada::AddressSpace& address_space)
      : executor_{std::move(executor)}, address_space_{address_space} {}

  scada::CoStatusOr<scada::NodeState> FetchNode(
      const scada::NodeId& node_id) override {
    fetch_requests.emplace_back(node_id, NodeFetchStatus::NodeOnly);
    co_await GetGate(node_id).Wait();
    const auto* node = address_space_.GetNode(node_id);
    if (!node)
      co_return scada::StatusCode::Bad_WrongNodeId;
    co_return scada::MakeNodeState(*node);
  }

  scada::CoStatusOr<scada::ReferenceDescriptions> FetchChildren(
      const scada::NodeId& node_id) override {
    if (!children_status)
      co_return children_status;
    auto i = children.find(node_id);
    co_return i != children.end() ? i->second : scada::ReferenceDescriptions{};
  }

  void CompleteFetch(const scada::NodeId& node_id) {
    auto& gate = GetGate(node_id);
    if (!gate.completed())
      gate.Complete();
  }

  std::vector<std::pair<scada::NodeId, NodeFetchStatus>> fetch_requests;
  // What a node's browse answers; a node absent here has no children.
  std::map<scada::NodeId, scada::ReferenceDescriptions> children;
  // What every browse answers instead, while bad.
  scada::Status children_status = scada::StatusCode::Good;

 private:
  scada::base::AsyncCompletion& GetGate(const scada::NodeId& node_id) {
    return gates_.try_emplace(node_id, executor_).first->second;
  }

  AnyExecutor executor_;
  scada::AddressSpace& address_space_;
  std::map<scada::NodeId, scada::base::AsyncCompletion> gates_;
};

class NodeTableModelTest : public Test {
 protected:
  NodeTableModelTest() {
    GenericNodeFactory factory{address_space_};
    auto [status, node] = factory.CreateNode(scada::NodeState{
        .node_id = kGroupId,
        .node_class = scada::NodeClass::Object,
        .type_definition_id = scada::data_items::id::DataGroupType,
        .parent_id = scada::data_items::id::DataItems,
        .reference_type_id = scada::id::Organizes,
        .attributes = scada::NodeAttributes{.display_name = u"Group"}});
    scada::base::Check(status);
    scada::base::Check(node);

    node_service_->OnChannelOpened();
  }

  ViewEventsProvider MakeViewEventsProvider() {
    return [this](scada::ViewEvents& events)
               -> std::unique_ptr<IViewEventsSubscription> {
      view_events_ = &events;
      return std::make_unique<IViewEventsSubscription>();
    };
  }

  std::shared_ptr<NodeTableModel> CreateModel(const scada::NodeId& parent) {
    auto model = std::make_shared<NodeTableModel>(
        executor_, property_service_, attribute_service_,
        PropertyContext{executor_, *node_service_, task_manager_,
                        dialog_service_});
    model->SetParentNode(node_service_->GetNode(parent));
    return model;
  }

  // Drives the SetParentNode coroutine to completion by releasing each fetch it
  // requests until no new request appears (the model chases the type chain).
  void CompleteAllFetches() {
    Drain(executor_);
    for (size_t i = 0; i < fetcher_->fetch_requests.size(); ++i) {
      fetcher_->CompleteFetch(fetcher_->fetch_requests[i].first);
      Drain(executor_);
    }
  }

  scada_test::ScadaTestAddressSpace address_space_;
  TestExecutor executor_;
  NiceMock<scada::MockMonitoredItemService> monitored_item_service_;
  scada::ViewEvents* view_events_ = nullptr;
  std::shared_ptr<ControllableNodeFetcher> fetcher_ =
      std::make_shared<ControllableNodeFetcher>(executor_, address_space_);
  std::shared_ptr<v3::NodeServiceImpl> node_service_ =
      std::make_shared<v3::NodeServiceImpl>(v3::NodeServiceImplContext{
          .executor_ = executor_,
          .monitored_item_service_ = monitored_item_service_,
          .node_fetcher_ = fetcher_,
          .view_events_provider_ = MakeViewEventsProvider(),
          .keep_alive_capacity_ = 1024,
          .reread_pause_ = std::chrono::milliseconds{0}});
  StrictMock<MockTaskManager> task_manager_;
  StrictMock<MockDialogService> dialog_service_;
  PropertyService property_service_;
  NiceMock<scada::MockAttributeService> attribute_service_;
};

// Baseline: the async browse resolves and the model fires a change
// notification, proving the harness drives the SetParentNode coroutine.
TEST_F(NodeTableModelTest, NotifiesAfterAsyncBrowseCompletes) {
  auto model = CreateModel(kGroupId);
  int model_changed = 0;
  boost::signals2::scoped_connection conn = model->SubscribeModelChanged(
      [&](scada::aui::GridModel&) { ++model_changed; });

  CompleteAllFetches();

  EXPECT_GE(model_changed, 1);
}

// Task 155: the node table's "[Loading]" title marker is pushed rather than
// polled, so the model has to say when loading ends — once, and only then.
TEST_F(NodeTableModelTest, ReportsLoadedOnceWhenTheBrowseCompletes) {
  auto model = CreateModel(kGroupId);
  int loaded = 0;
  model->loaded_handler = [&] {
    EXPECT_FALSE(model->loading());
    ++loaded;
  };

  EXPECT_TRUE(model->loading());
  Drain(executor_);
  EXPECT_EQ(loaded, 0);

  CompleteAllFetches();

  EXPECT_FALSE(model->loading());
  EXPECT_EQ(loaded, 1);
}

// While the browse is outstanding the one placeholder row is drawn as
// inactive, by role rather than by a literal grey, so it follows the theme.
// Regression: the cell used to carry `Rgba{0xF0, 0xF0, 0xF0}`, which stayed a
// light stripe under the dark and high-contrast themes (task 367).
TEST_F(NodeTableModelTest, LoadingRowIsInactiveByRoleNotByColour) {
  auto model = CreateModel(kGroupId);

  scada::aui::GridCell cell;
  model->GetCell(cell);

  EXPECT_EQ(cell.color_role, scada::aui::ColorRole::Disabled);
  EXPECT_EQ(cell.cell_color,
            scada::aui::Color{scada::aui::ColorCode::Transparent});

  CompleteAllFetches();
}

// Regression for the on-close SIGSEGV: a fetch completing during teardown
// resumes the SetParentNode coroutine and fires model_changed_signal_. A
// handler — in the app, the grid adapter's endResetModel driving the
// view/controller teardown — drops the model's last external reference *inside*
// that dispatch. The coroutine must keep the model alive so the signal (a
// member of the model) is not freed while boost::signals2::signal::operator()
// is still iterating its slots. Pre-fix this is a use-after-free; with the
// coroutine holding a shared_from_this keep-alive the model outlives the
// notification and is destroyed only when the coroutine frame unwinds.
TEST_F(NodeTableModelTest, SurvivesReentrantRefDropDuringAsyncNotify) {
  auto model = CreateModel(kGroupId);
  std::weak_ptr<NodeTableModel> weak = model;

  bool notified = false;
  bool alive_after_reentrant_drop = false;
  boost::signals2::scoped_connection conn =
      model->SubscribeModelChanged([&](scada::aui::GridModel&) {
        if (notified)
          return;
        notified = true;
        model.reset();  // release the last external ref mid-notification
        // The coroutine's keep-alive must still hold the model here; pre-fix
        // the model (and this very signal) is already freed.
        alive_after_reentrant_drop = !weak.expired();
      });

  CompleteAllFetches();

  ASSERT_TRUE(notified);
  EXPECT_TRUE(alive_after_reentrant_drop);
  // Once the notification returns and the coroutine unwinds, the keep-alive is
  // released and the model is gone — no leak.
  EXPECT_TRUE(weak.expired());
}

// A table open to a user without the Configure right shows its rows and edits
// none of them: the strict task manager would fail the test on a posted change.
TEST_F(NodeTableModelTest, ReadOnlyTableEditsNothing) {
  fetcher_->children[scada::data_items::id::DataItems] = {
      {.reference_type_id = scada::id::Organizes,
       .forward = true,
       .node_id = kGroupId}};
  auto model = CreateModel(scada::data_items::id::DataItems);
  model->set_read_only(true);
  CompleteAllFetches();
  scada::aui::GridModel& grid = *model;
  ASSERT_GT(model->row_model().GetCount(), 0);

  for (int column = 0; column < model->column_model().GetCount(); ++column) {
    EXPECT_EQ(grid.GetEditData(0, column).editor_type,
              scada::aui::EditData::EditorType::NONE);
    EXPECT_FALSE(grid.SetCellText(0, column, u"Other"));
  }
}

// Backlog 1322: a table whose folder timed out once stayed empty until it was
// opened again.
TEST_F(NodeTableModelTest, LoadsAgainAfterATimeout) {
  static constexpr scada::NodeId kChildId{2, scada::NamespaceIndexes::GROUP};
  GenericNodeFactory factory{address_space_};
  ASSERT_TRUE(factory
                  .CreateNode({.node_id = kChildId,
                               .node_class = scada::NodeClass::Object,
                               .type_definition_id =
                                   scada::data_items::id::DataGroupType,
                               .parent_id = kGroupId,
                               .reference_type_id = scada::id::Organizes,
                               .attributes = {.display_name = u"Child"}})
                  .first);
  fetcher_->children[kGroupId].push_back(
      {.reference_type_id = scada::id::Organizes,
       .forward = true,
       .node_id = kChildId});
  fetcher_->children_status = scada::StatusCode::Bad_Timeout;
  std::shared_ptr<NodeTableModel> model = CreateModel(kGroupId);
  model->reload_pause = std::chrono::milliseconds{1};
  while (model->loading())
    CompleteAllFetches();
  EXPECT_FALSE(model->node(0));

  fetcher_->children_status = scada::StatusCode::Good;
  while (!model->node(0))
    CompleteAllFetches();
  EXPECT_EQ(model->node(0).node_id(), kChildId);
}

// A report's run state is components of its type that the server changes
// without announcing it. A table of properties alone left them out, so a failed
// report gave no reason anywhere in the list.
TEST_F(NodeTableModelTest, ReportsTableShowsTheRunState) {
  namespace id = scada::history::id;
  static constexpr scada::NodeId kReportId{1, scada::NamespaceIndexes::REPORT};
  GenericNodeFactory factory{address_space_};
  ASSERT_TRUE(factory
                  .CreateNode({.node_id = kReportId,
                               .node_class = scada::NodeClass::Object,
                               .type_definition_id = id::ReportType,
                               .parent_id = id::Reports,
                               .reference_type_id = scada::id::Organizes,
                               .attributes = {.display_name = u"Water"}})
                  .first);
  for (const scada::NodeState& state : scada::MakeNodeStates(address_space_)) {
    fetcher_->children[state.parent_id].push_back(
        {.reference_type_id = state.reference_type_id,
         .forward = true,
         .node_id = state.node_id});
  }
  ON_CALL(attribute_service_, Read(_, _))
      .WillByDefault([](scada::ServiceContext,
                        std::vector<scada::ReadValueId> inputs) {
        std::vector<scada::DataValue> values;
        for (const scada::ReadValueId& input : inputs) {
          values.push_back(
              input.node_id == MakeNestedNodeId(kReportId, "LastRunStatus")
                  ? scada::MakeReadResult(scada::String{"No such object"})
                  : scada::MakeReadError(scada::StatusCode::Bad));
        }
        return scada::MakeAttributeResult<scada::DataValue>(std::move(values));
      });

  std::shared_ptr<NodeTableModel> model = CreateModel(id::Reports);
  CompleteAllFetches();

  scada::aui::GridModel& grid = *model;
  std::vector<int> shown;
  for (int column = 0; column < model->column_model().GetCount(); ++column) {
    scada::aui::GridCell cell;
    cell.row = 0;
    cell.column = column;
    grid.GetCell(cell);
    if (cell.text == u"No such object")
      shown.push_back(column);
  }
  ASSERT_THAT(shown, SizeIs(1));
  EXPECT_EQ(grid.GetEditData(0, shown.front()).editor_type,
            scada::aui::EditData::EditorType::NONE);
  EXPECT_FALSE(grid.SetCellText(0, shown.front(), u"Other"));
}

}  // namespace
