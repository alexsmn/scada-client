#include "modules/sheet/sheet_view.h"

#include "aui/grid.h"
#include "aui/models/menu_model.h"
#include "aui/test/app_environment.h"
#include "base/test/awaitable_test.h"
#include "common/node_state.h"
#include "controller/selection_model.h"
#include "controller/test/controller_environment.h"
#include "model/node_id_util.h"
#include "model/scada_node_ids.h"
#include "node_service/static/static_node_service.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "timed_data/timed_data_fake.h"

#include <QApplication>
#include <QColorDialog>
#include <QHeaderView>
#include <QItemSelectionModel>
#include <QTableView>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

using namespace testing;

namespace {

constexpr scada::NodeId kItemA{101, 1};
constexpr scada::NodeId kItemB{102, 1};

class NodeFakeTimedData final : public FakeTimedData {
 public:
  explicit NodeFakeTimedData(NodeRef node) : node_{std::move(node)} {}

  NodeRef GetNode() const override { return node_; }

 private:
  NodeRef node_;
};

class SheetControllerTest : public Test {
 protected:
  SheetControllerTest() {
    for (const scada::NodeId& id : {kItemA, kItemB}) {
      node_service_.Add(
          scada::NodeState{.node_id = id,
                           .node_class = scada::NodeClass::Variable,
                           .type_definition_id = scada::id::BaseVariableType});
    }
    // Every formula resolves to the node it names, the way the real service
    // binds a cell that holds a bare node id.
    ON_CALL(env_.timed_data_service_, GetFormulaTimedData(_, _))
        .WillByDefault([this](std::string_view formula,
                              const scada::AggregateFilter&) {
          const scada::NodeId id =
              formula.find("101") != std::string_view::npos ? kItemA : kItemB;
          return std::make_shared<NodeFakeTimedData>(node_service_.GetNode(id));
        });
  }

  AppEnvironment app_env_;
  ControllerEnvironment env_;
  StaticNodeService node_service_;
};

}  // namespace

// «Сводка»/«График» on a cell range collect the range's nodes through this
// list, which kept only cells with NO node — an inverted test — so a range
// opened nothing (backlog 927).
TEST_F(SheetControllerTest, ARangeSelectsTheNodesOfItsCells) {
  WindowDefinition definition{"CusTable"};
  definition.AddItem("SheetCell")
      .SetInt("row", 1)
      .SetInt("col", 1)
      .SetString("text", "=" + NodeIdToScadaString(kItemA));
  definition.AddItem("SheetCell")
      .SetInt("row", 2)
      .SetInt("col", 1)
      .SetString("text", "=" + NodeIdToScadaString(kItemB));

  SheetController controller{env_.MakeControllerContext()};
  std::unique_ptr<UiView> view = controller.Init(definition);
  // Grid has no Q_OBJECT, so it is found as the QTableView it is.
  auto* grid = view->findChild<QTableView*>();
  ASSERT_NE(grid, nullptr);

  grid->selectionModel()->select(
      QItemSelection{grid->model()->index(0, 0), grid->model()->index(2, 2)},
      QItemSelectionModel::ClearAndSelect);

  EXPECT_THAT(controller.GetSelectionModel()->GetMultipleNodeIds(),
              UnorderedElementsAre(kItemA, kItemB));
}

class SheetColorDialogTest : public SheetControllerTest {
 protected:
  SheetColorDialogTest() {
    controller_->GetCommandHandler(ID_EDIT)->ExecuteCommand(ID_EDIT);
  }

  void SelectCell() {
    grid_->selectionModel()->select(grid_->model()->index(1, 1),
                                    QItemSelectionModel::ClearAndSelect);
  }

  QVariant CellColor() const {
    return grid_->model()->index(1, 1).data(Qt::BackgroundRole);
  }

  // Runs the color command and returns the dialog it shows, or null.
  QColorDialog* OpenDialog() {
    controller_->GetCommandHandler(ID_GRAPH_COLOR)
        ->ExecuteCommand(ID_GRAPH_COLOR);
    Drain(env_.executor_);
    return view_->findChild<QColorDialog*>();
  }

  std::unique_ptr<SheetController> controller_ =
      std::make_unique<SheetController>(env_.MakeControllerContext());
  std::unique_ptr<UiView> view_ =
      controller_->Init(WindowDefinition{"CusTable"});
  QTableView* grid_ = view_->findChild<QTableView*>();
};

TEST_F(SheetColorDialogTest, AcceptColorsTheSelectedCells) {
  SelectCell();
  QColorDialog* dialog = OpenDialog();
  ASSERT_NE(dialog, nullptr);
  dialog->setCurrentColor(Qt::magenta);
  dialog->accept();
  Drain(env_.executor_);

  EXPECT_EQ(CellColor().value<QColor>(), QColor{Qt::magenta});
}

TEST_F(SheetColorDialogTest, CancelChangesNothing) {
  SelectCell();
  QColorDialog* dialog = OpenDialog();
  ASSERT_NE(dialog, nullptr);
  dialog->setCurrentColor(Qt::magenta);
  dialog->reject();
  Drain(env_.executor_);

  EXPECT_FALSE(CellColor().isValid());
}

// Coloring an empty range used to end the client in a failed check.
TEST_F(SheetColorDialogTest, NoDialogWithoutASelection) {
  grid_->selectionModel()->clear();
  EXPECT_EQ(OpenDialog(), nullptr);
}

TEST_F(SheetColorDialogTest, ViewClosedAfterAcceptIsLeftAlone) {
  SelectCell();
  QColorDialog* dialog = OpenDialog();
  ASSERT_NE(dialog, nullptr);
  dialog->setCurrentColor(Qt::magenta);
  dialog->accept();
  controller_.reset();
  Drain(env_.executor_);

  // The grid shares the model, so a late write would show here.
  EXPECT_FALSE(CellColor().isValid());
}

// The menus of the headings, over a sheet with text in B2 and C3.
class SheetLineMenuTest : public SheetControllerTest {
 protected:
  SheetLineMenuTest() {
    controller_->GetCommandHandler(ID_EDIT)->ExecuteCommand(ID_EDIT);
  }

  static WindowDefinition MakeDefinition() {
    WindowDefinition definition{"CusTable"};
    definition.AddItem("Column").SetInt("ix", 2).SetInt("width", 140);
    definition.AddItem("SheetCell")
        .SetInt("row", 2)
        .SetInt("col", 2)
        .SetString("text", "first");
    definition.AddItem("SheetCell")
        .SetInt("row", 3)
        .SetInt("col", 3)
        .SetString("text", "second");
    return definition;
  }

  // Right-clicks the heading of `line` and runs `command` of its menu.
  void RunFromHeading(QHeaderView* header, int line, SheetLineCommand command) {
    EXPECT_CALL(env_.controller_delegate_, ShowPopupMenu(NotNull(), _, true))
        .WillOnce([command](scada::aui::MenuModel* menu,
                            const scada::aui::Point&, bool) {
          for (int i = 0; i < menu->GetItemCount(); ++i) {
            if (menu->GetTypeAt(i) == scada::aui::MenuModel::TYPE_COMMAND &&
                menu->GetCommandIdAt(i) == static_cast<int>(command)) {
              ASSERT_TRUE(menu->IsEnabledAt(i));
              menu->ActivatedAt(i);
              return;
            }
          }
          FAIL() << "no such command in the menu";
        });
    const int middle =
        header->sectionViewportPosition(line) + header->sectionSize(line) / 2;
    emit header->customContextMenuRequested(
        header->orientation() == Qt::Horizontal ? QPoint{middle, 3}
                                                : QPoint{3, middle});
    Drain(env_.executor_);
  }

  static Awaitable<MessageBoxResult> MakeAnswer(MessageBoxResult result) {
    co_return result;
  }

  void AnswerWith(MessageBoxResult result) {
    EXPECT_CALL(env_.dialog_service_, RunMessageBox(_, _, _))
        .WillOnce([result](std::u16string_view, std::u16string_view,
                           MessageBoxMode) { return MakeAnswer(result); });
  }

  QString Text(int row, int column) const {
    return grid_->model()->index(row, column).data().toString();
  }

  std::unique_ptr<SheetController> controller_ =
      std::make_unique<SheetController>(env_.MakeControllerContext());
  std::unique_ptr<UiView> view_ = controller_->Init(MakeDefinition());
  QTableView* grid_ = view_->findChild<QTableView*>();
};

TEST_F(SheetLineMenuTest, InsertsARowBelowTheHeading) {
  RunFromHeading(grid_->verticalHeader(), 1, SheetLineCommand::InsertAfter);

  EXPECT_EQ(Text(1, 1), "first");
  EXPECT_EQ(Text(2, 2), "");
  EXPECT_EQ(Text(3, 2), "second");
}

TEST_F(SheetLineMenuTest, AnInsertedColumnTakesNoWidthFromItsNeighbour) {
  RunFromHeading(grid_->horizontalHeader(), 1, SheetLineCommand::InsertBefore);

  EXPECT_EQ(Text(1, 2), "first");
  EXPECT_EQ(grid_->columnWidth(1), 65);
  EXPECT_EQ(grid_->columnWidth(2), 140);
}

TEST_F(SheetLineMenuTest, AnEmptyRowIsDeletedAtOnce) {
  EXPECT_CALL(env_.dialog_service_, RunMessageBox(_, _, _)).Times(0);
  RunFromHeading(grid_->verticalHeader(), 0, SheetLineCommand::Delete);

  EXPECT_EQ(Text(0, 1), "first");
}

TEST_F(SheetLineMenuTest, AFilledRowIsDeletedOnlyOnYes) {
  AnswerWith(MessageBoxResult::No);
  RunFromHeading(grid_->verticalHeader(), 1, SheetLineCommand::Delete);
  EXPECT_EQ(Text(1, 1), "first");

  AnswerWith(MessageBoxResult::Yes);
  RunFromHeading(grid_->verticalHeader(), 1, SheetLineCommand::Delete);
  EXPECT_EQ(Text(1, 1), "");
  EXPECT_EQ(Text(1, 2), "second");
}

// The formula row writes into the current cell, which must not become the one
// that took the place of a deleted one.
TEST_F(SheetLineMenuTest, NothingIsSelectedAfterTheSelectedRowIsDeleted) {
  RunFromHeading(grid_->verticalHeader(), 0, SheetLineCommand::Delete);

  EXPECT_FALSE(grid_->currentIndex().isValid());
  EXPECT_FALSE(grid_->selectionModel()->hasSelection());
}

TEST_F(SheetLineMenuTest, AHeightMovesWithItsRow) {
  grid_->verticalHeader()->resizeSection(4, 50);
  const int usual = grid_->rowHeight(3);
  RunFromHeading(grid_->verticalHeader(), 2, SheetLineCommand::InsertBefore);

  EXPECT_EQ(grid_->rowHeight(4), usual);
  EXPECT_EQ(grid_->rowHeight(5), 50);
}

// The headings, and so resizing by hand, are there only while editing, and the
// end of it widened every column to its title.
TEST_F(SheetLineMenuTest, AWidthSetByHandIsKeptAfterEditingAndSaved) {
  // The narrowest a heading allows, which depends on the platform's font.
  const int narrow = grid_->horizontalHeader()->minimumSectionSize();
  grid_->horizontalHeader()->resizeSection(4, narrow);
  controller_->GetCommandHandler(ID_EDIT)->ExecuteCommand(ID_EDIT);
  EXPECT_EQ(grid_->columnWidth(4), narrow);

  WindowDefinition saved{"CusTable"};
  controller_->Save(saved);

  EXPECT_THAT(saved.items, Contains(Truly([narrow](const WindowItem& item) {
                return item.name_is("Column") && item.GetInt("ix") == 5 &&
                       item.GetInt("width") == narrow;
              })));
}
