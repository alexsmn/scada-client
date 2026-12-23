#include "main_window/main_window_util.h"

#include "aui/dialog_service_mock.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "controller/command_ui_registry.h"
#include "controller/contents_model.h"
#include "controller/main_menu_id.h"
#include "controller/window_info.h"
#include "core/node_command_context.h"
#include "main_window/main_window_mock.h"
#include "node_service/test/fake_node_service.h"
#include "resources/common_resources.h"
#include "scada/standard_node_ids.h"
#include "test/fake_opened_view.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace {

// The "Empty" group of the workspace tab strip's `+`
// (docs/product/ui-mockups/screens/shell-chrome.html): the commands that open a
// view with no selection at all.

std::vector<std::u16string> Titles(
    const std::vector<MenuContribution>& contributions) {
  std::vector<std::u16string> titles;
  for (const MenuContribution& contribution : contributions) {
    titles.push_back(contribution.title);
  }
  return titles;
}

bool Contains(const std::vector<MenuContribution>& contributions,
              unsigned command_id) {
  return std::ranges::any_of(contributions,
                             [command_id](const MenuContribution& c) {
                               return c.command_id == command_id;
                             });
}

auto AlwaysEnabled() {
  return [](unsigned) { return true; };
}

// These are the ids the real modules register under the Graph and Table menus.
// ID_GRAPH_VIEW / ID_TABLE_VIEW / ID_TIMED_DATA_VIEW are *window* ids, so each
// opens a view; ID_OPEN_GROUP_TABLE is a selection command that sits in the
// same menu and names no window.
void RegisterTheRealShape(UiCommandRegistry& registry) {
  registry.AddMenuItem({.menu_id = MainMenuId::Graph,
                        .order = 100,
                        .command_id = ID_GRAPH_VIEW,
                        .title = u"New Graph"});
  registry.AddMenuItem({.menu_id = MainMenuId::Table,
                        .order = 100,
                        .command_id = ID_TABLE_VIEW,
                        .title = u"New Table"});
  registry.AddMenuItem({.menu_id = MainMenuId::Table,
                        .order = 120,
                        .command_id = ID_TIMED_DATA_VIEW,
                        .title = u"New Data Table"});
  registry.AddMenuItem({.menu_id = MainMenuId::Table,
                        .order = 200,
                        .command_id = ID_OPEN_GROUP_TABLE,
                        .title = u"Group Table"});
}

TEST(FindEmptyViewCommandsTest, OffersTheThreeWindowOpenersInMenuOrder) {
  UiCommandRegistry registry;
  RegisterTheRealShape(registry);

  const std::vector<MenuContribution> empty =
      FindEmptyViewCommands(registry, AlwaysEnabled());

  EXPECT_EQ(Titles(empty), (std::vector<std::u16string>{
                               u"New Graph", u"New Table", u"New Data Table"}));
}

// The test that earns the window-id rule: `Group Table` is registered in the
// Table menu beside the two empty-view openers and must not be offered as one.
// It opens a view over the *selected* node's parent group, so in a menu whose
// section says "Empty" it would be a command that cannot do what the section
// promises.
TEST(FindEmptyViewCommandsTest, LeavesOutASelectionCommandInTheSameMenu) {
  UiCommandRegistry registry;
  RegisterTheRealShape(registry);

  const std::vector<MenuContribution> empty =
      FindEmptyViewCommands(registry, AlwaysEnabled());

  EXPECT_FALSE(Contains(empty, ID_OPEN_GROUP_TABLE));
}

// Nothing is hard-coded: a command registered in one of the two menus whose id
// is a window id is offered, whoever registered it.
TEST(FindEmptyViewCommandsTest, PicksUpANewlyRegisteredWindowOpener) {
  UiCommandRegistry registry;
  RegisterTheRealShape(registry);
  registry.AddMenuItem({.menu_id = MainMenuId::Graph,
                        .order = 150,
                        .command_id = ID_SUMMARY_VIEW,
                        .title = u"New Summary"});

  const std::vector<MenuContribution> empty =
      FindEmptyViewCommands(registry, AlwaysEnabled());

  EXPECT_TRUE(Contains(empty, ID_SUMMARY_VIEW));
}

// A command the session cannot run is left out rather than offered dead — the
// caller owns resolution, so the predicate is where that judgement lands.
TEST(FindEmptyViewCommandsTest, LeavesOutACommandThePredicateRejects) {
  UiCommandRegistry registry;
  RegisterTheRealShape(registry);

  const std::vector<MenuContribution> empty = FindEmptyViewCommands(
      registry,
      [](unsigned command_id) { return command_id != ID_TIMED_DATA_VIEW; });

  EXPECT_FALSE(Contains(empty, ID_TIMED_DATA_VIEW));
  EXPECT_TRUE(Contains(empty, ID_TABLE_VIEW));
}

// Every contribution rejected means an empty group, which the `+` menu renders
// as no section at all rather than a header over nothing.
TEST(FindEmptyViewCommandsTest, ReturnsNothingWhenEveryCommandIsRejected) {
  UiCommandRegistry registry;
  RegisterTheRealShape(registry);

  EXPECT_TRUE(
      FindEmptyViewCommands(registry, [](unsigned) { return false; }).empty());
}

// A menu this group does not draw from contributes nothing, however many
// window openers it holds. The group is the Graph and Table menus' by design:
// `Events` and `Summary` have no "open an empty one" command to offer.
TEST(FindEmptyViewCommandsTest, IgnoresOtherMenus) {
  UiCommandRegistry registry;
  registry.AddMenuItem({.menu_id = MainMenuId::More,
                        .order = 100,
                        .command_id = ID_SUMMARY_VIEW,
                        .title = u"New Summary"});

  EXPECT_TRUE(FindEmptyViewCommands(registry, AlwaysEnabled()).empty());
}

// A Variable of a third-party server has no DataItemType. Activating it must
// open its value, not the admin-only property sheet, which is what every such
// variable fell through to (backlog 1054).
TEST(GetDefaultNodeWindowInfoTest, APlainVariableOpensInTheTable) {
  FakeNodeService node_service;
  const NodeRef variable = node_service.Add(scada::NodeState{
      .node_id = scada::NodeId{"Demo.Temperature", 2},
      .node_class = scada::NodeClass::Variable,
      // BaseDataVariableType, ns=0;i=63 — what a third-party server types an
      // ordinary variable with. Not in this tree's standard id table.
      .type_definition_id = scada::NodeId{63}});

  EXPECT_EQ(GetDefaultNodeWindowInfo(variable, {}).name, "Table");
  // Ctrl still opens the configuration editor, as for every node.
  EXPECT_EQ(
      GetDefaultNodeWindowInfo(variable, scada::aui::ControlModifier).name,
      "TableEditor");
}

TEST(GetDefaultNodeWindowInfoTest, APlainObjectStillOpensItsProperties) {
  FakeNodeService node_service;
  const NodeRef object = node_service.Add(
      scada::NodeState{.node_id = scada::NodeId{"Demo.Pump", 2},
                       .node_class = scada::NodeClass::Object,
                       .type_definition_id = scada::id::BaseObjectType});

  EXPECT_EQ(GetDefaultNodeWindowInfo(object, {}).name, "NewProps");
}

// Counts, in a counter that outlives it, the items added to it.
class CountingContents : public ContentsModel {
 public:
  explicit CountingContents(int& added) : added_{added} {}

  void AddContainedItem(const scada::NodeId&, unsigned) override { ++added_; }

 private:
  int& added_;
};

// An open view that takes items and owns the contents they go to.
class ViewWithContents : public FakeOpenedView {
 public:
  explicit ViewWithContents(int& added)
      : FakeOpenedView{WindowInfo{.flags = WIN_INS}}, contents_{added} {}

  ContentsModel* GetContents() override { return &contents_; }

 private:
  CountingContents contents_;
};

class ExecuteDefaultNodeCommandTest : public ::testing::Test {
 protected:
  // Ctrl+activates a variable, which inserts it into `view_`.
  void Activate() {
    EXPECT_CALL(main_window_, GetActiveDataView())
        .WillRepeatedly(::testing::Return(view_.get()));
    const NodeRef node = node_service_.Add(
        scada::NodeState{.node_id = scada::NodeId{"Demo.Temperature", 2},
                         .node_class = scada::NodeClass::Variable,
                         .type_definition_id = scada::NodeId{63}});
    ExecuteDefaultNodeCommand(
        executor_,
        NodeCommandContext{.main_window = &main_window_,
                           .dialog_service = dialog_service_,
                           .node = node,
                           .key_modifiers = scada::aui::ControlModifier});
  }

  TestExecutor executor_;
  FakeNodeService node_service_;
  ::testing::NiceMock<MockDialogService> dialog_service_;
  ::testing::NiceMock<MockMainWindow> main_window_;
  int added_ = 0;
  std::unique_ptr<ViewWithContents> view_ =
      std::make_unique<ViewWithContents>(added_);
};

TEST_F(ExecuteDefaultNodeCommandTest, CtrlInsertsIntoTheActiveView) {
  Activate();
  Drain(executor_);
  EXPECT_EQ(added_, 1);
}

// Backlog 727: the view can close before the items to insert are known.
TEST_F(ExecuteDefaultNodeCommandTest, ViewClosedMeanwhileInsertsNothing) {
  Activate();
  view_.reset();
  Drain(executor_);
  EXPECT_EQ(added_, 0);
}

}  // namespace
