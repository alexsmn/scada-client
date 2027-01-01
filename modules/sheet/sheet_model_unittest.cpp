#include "modules/sheet/sheet_model.h"

#include "aui/models/grid_range.h"
#include "modules/sheet/sheet_cell.h"
#include "profile/window_definition.h"
#include "timed_data/timed_data_service_fake.h"

#include <gtest/gtest.h>

#include <memory>

namespace {

// A blinker that is always in its "on" phase and never fires. The sheet only
// needs a manager to register with; nothing here depends on the blink cycle.
class FakeBlinkerManager : public BlinkerManager {
 public:
  virtual bool GetState() const override { return true; }

  virtual boost::signals2::scoped_connection Subscribe(
      const BlinkerCallback& callback) override {
    return {};
  }
};

// A sheet holding one cell bound to `formula`, over a service that reports
// that formula as alerting — the state that puts the cell in the model's
// blinking set.
class SheetModelTest : public testing::Test {
 protected:
  std::unique_ptr<SheetModel> MakeAlertingSheet(const std::string& formula) {
    auto timed_data = timed_data_service_.AddTimedData(formula);
    timed_data->alerting = true;

    auto model = std::make_unique<SheetModel>(SheetModelContext{
        .timed_data_service_ = timed_data_service_,
        .blinker_manager_ = blinker_manager_,
    });
    model->SetSizes(10, 10);

    WindowDefinition definition{"CusTable"};
    definition.AddItem("SheetCell")
        .SetInt("row", 1)
        .SetInt("col", 1)
        .SetString("text", "=" + formula);
    model->Load(definition);

    return model;
  }

  FakeTimedDataService timed_data_service_;
  FakeBlinkerManager blinker_manager_;
};

TEST_F(SheetModelTest, LoadsAFormulaCell) {
  auto model = MakeAlertingSheet("TIT.200");

  scada::aui::GridCell cell{.row = 0, .column = 0};
  model->GetCell(cell);

  // The cell blinks, which is what the destruction test below depends on.
  EXPECT_EQ(cell.cell_color, scada::aui::ColorCode::Yellow);
}

// Regression: a formula cell cached the text it formatted when the sheet
// opened. The item's display format is fetched asynchronously and nothing
// notifies when it arrives, so a sheet opened before its nodes loaded rendered
// unformatted numbers for the life of the window — visible as a capture that
// differed between a full generator run and `--only sheet.png`.
TEST_F(SheetModelTest, FormulaCellFormatsItsValueOnRead) {
  auto timed_data = timed_data_service_.AddTimedData("TIT.200");
  timed_data->current = scada::DataValue{
      scada::Variant{1.0}, {}, scada::kNullTime, scada::kNullTime};

  FakeBlinkerManager blinker_manager;
  SheetModel model{SheetModelContext{
      .timed_data_service_ = timed_data_service_,
      .blinker_manager_ = blinker_manager,
  }};
  model.SetSizes(10, 10);

  WindowDefinition definition{"CusTable"};
  definition.AddItem("SheetCell")
      .SetInt("row", 1)
      .SetInt("col", 1)
      .SetString("text", "=TIT.200");
  model.Load(definition);

  // The value changes with no notification of any kind — the cell must still
  // report it, because it formats on read.
  timed_data->current = scada::DataValue{
      scada::Variant{2.0}, {}, scada::kNullTime, scada::kNullTime};

  scada::aui::GridCell cell{.row = 0, .column = 0};
  model.GetCell(cell);
  EXPECT_EQ(cell.text, u"2");
}

// Regression: a cell's alignment is parsed from the saved window, kept in its
// format and offered in the context menu, but the model never handed it to the
// grid — GridCell had nowhere to put it — so a right-aligned or centred cell
// rendered left-aligned.
TEST_F(SheetModelTest, ReportsTheCellsStoredAlignment) {
  FakeBlinkerManager blinker_manager;
  SheetModel model{SheetModelContext{
      .timed_data_service_ = timed_data_service_,
      .blinker_manager_ = blinker_manager,
  }};
  model.SetSizes(10, 10);

  WindowDefinition definition{"CusTable"};
  definition.AddItem("SheetCell")
      .SetInt("row", 1)
      .SetInt("col", 1)
      .SetString("text", "Итого")
      .SetString("align", "right");
  definition.AddItem("SheetCell")
      .SetInt("row", 1)
      .SetInt("col", 2)
      .SetString("text", "42")
      .SetString("align", "center");
  definition.AddItem("SheetCell")
      .SetInt("row", 2)
      .SetInt("col", 1)
      .SetString("text", "Без выравнивания");
  model.Load(definition);

  scada::aui::GridCell right{.row = 0, .column = 0};
  model.GetCell(right);
  EXPECT_EQ(right.alignment, scada::aui::TableColumn::RIGHT);

  scada::aui::GridCell center{.row = 0, .column = 1};
  model.GetCell(center);
  EXPECT_EQ(center.alignment, scada::aui::TableColumn::CENTER);

  scada::aui::GridCell left{.row = 1, .column = 0};
  model.GetCell(left);
  EXPECT_EQ(left.alignment, scada::aui::TableColumn::LEFT);
}

// A header cell is a semantic flag, not a colour: it reaches the grid as
// `ColorRole::Header` for the view to resolve against the palette, it survives
// a save, and an operator's own fill still wins over it (task 696).
TEST_F(SheetModelTest, HeaderCellIsARoleThatRoundTrips) {
  FakeBlinkerManager blinker_manager;
  SheetModel model{SheetModelContext{
      .timed_data_service_ = timed_data_service_,
      .blinker_manager_ = blinker_manager,
  }};
  model.SetSizes(10, 10);

  WindowDefinition definition{"CusTable"};
  definition.AddItem("SheetCell")
      .SetInt("row", 1)
      .SetInt("col", 1)
      .SetString("text", "Связь")
      .SetBool("header", true);
  definition.AddItem("SheetCell")
      .SetInt("row", 1)
      .SetInt("col", 2)
      .SetString("text", "Итого")
      .SetBool("header", true)
      .SetString("color",
                 scada::aui::ColorToString(scada::aui::ColorCode::Red));
  definition.AddItem("SheetCell")
      .SetInt("row", 2)
      .SetInt("col", 1)
      .SetString("text", "42");
  model.Load(definition);

  scada::aui::GridCell header{.row = 0, .column = 0};
  model.GetCell(header);
  EXPECT_EQ(header.color_role, scada::aui::ColorRole::Header);
  EXPECT_EQ(header.cell_color,
            scada::aui::Color{scada::aui::ColorCode::Transparent});

  scada::aui::GridCell filled{.row = 0, .column = 1};
  model.GetCell(filled);
  EXPECT_EQ(filled.cell_color, scada::aui::Color{scada::aui::ColorCode::Red});
  // A role or a literal, never both.
  EXPECT_EQ(filled.color_role, scada::aui::ColorRole::Default);

  scada::aui::GridCell plain{.row = 1, .column = 0};
  model.GetCell(plain);
  EXPECT_EQ(plain.color_role, scada::aui::ColorRole::Default);

  WindowDefinition saved{"CusTable"};
  model.Save(saved);
  int saved_headers = 0;
  for (const WindowItem& item : saved.items) {
    if (item.name == "SheetCell" && item.GetBool("header"))
      ++saved_headers;
  }
  EXPECT_EQ(saved_headers, 2);
}

// Regression: a saved window is profile data the user can edit, and one whose
// cell coordinates fell outside the sheet's fixed size panicked in
// `SheetModel::GetCell` the moment the page opened; a column index outside it
// wrote past `ColumnHeaderModel`'s vector. Both are skipped now, and the cells
// that do fit still load.
TEST_F(SheetModelTest, SkipsCellsAndColumnsOutsideTheSheet) {
  FakeBlinkerManager blinker_manager;
  SheetModel model{SheetModelContext{
      .timed_data_service_ = timed_data_service_,
      .blinker_manager_ = blinker_manager,
  }};
  model.SetSizes(3, 2);
  // The controller sizes the column header alongside the model
  // (`SheetController::Init`); the model does not do it itself.
  model.column_model().SetColumnCount(model.column_count(), 65);

  WindowDefinition definition{"CusTable"};
  definition.AddItem("SheetCell")
      .SetInt("row", 3)
      .SetInt("col", 2)
      .SetString("text", "fits");
  definition.AddItem("SheetCell")
      .SetInt("row", 4)
      .SetInt("col", 1)
      .SetString("text", "row past the end");
  definition.AddItem("SheetCell")
      .SetInt("row", 1)
      .SetInt("col", 3)
      .SetString("text", "column past the end");
  definition.AddItem("SheetCell")
      .SetInt("row", 101)
      .SetInt("col", 101)
      .SetString("text", "far outside");
  definition.AddItem("Column").SetInt("ix", 2).SetInt("width", 77);
  definition.AddItem("Column").SetInt("ix", 3).SetInt("width", 99);
  definition.AddItem("Column").SetInt("ix", 1000).SetInt("width", 99);
  model.Load(definition);

  scada::aui::GridCell fits{.row = 2, .column = 1};
  model.GetCell(fits);
  EXPECT_EQ(fits.text, u"fits");

  EXPECT_EQ(nullptr, model.cell(0, 0));
  EXPECT_EQ(77, model.column_model().GetSize(1));
  EXPECT_EQ(0, model.column_model().GetSize(2));
  EXPECT_EQ(0, model.column_model().GetSize(999));
}

// Regression: `SetSizes` copied surviving cells into the new vector at
// `row * old-or-new row count + column` rather than `row * column count +
// column`, which is the layout `mutable_cell` reads. The two agree only for a
// square sheet, and the tree only ever built square ones; any other shape
// misplaced the cells and, for a taller-than-wide sheet, wrote past the end.
TEST_F(SheetModelTest, ResizingKeepsCellsAtTheirCoordinates) {
  FakeBlinkerManager blinker_manager;
  SheetModel model{SheetModelContext{
      .timed_data_service_ = timed_data_service_,
      .blinker_manager_ = blinker_manager,
  }};
  model.SetSizes(3, 2);
  model.GetCell(2, 1).SetFormula(u"corner");
  model.GetCell(0, 1).SetFormula(u"top right");

  model.SetSizes(4, 2);

  scada::aui::GridCell corner{.row = 2, .column = 1};
  model.GetCell(corner);
  EXPECT_EQ(corner.text, u"corner");
  scada::aui::GridCell top_right{.row = 0, .column = 1};
  model.GetCell(top_right);
  EXPECT_EQ(top_right.text, u"top right");
  EXPECT_EQ(nullptr, model.cell(3, 1));

  // Shrinking drops what no longer fits and keeps the rest in place.
  model.SetSizes(1, 2);
  model.GetCell(top_right);
  EXPECT_EQ(top_right.text, u"top right");
}

// A sheet of 4 rows and 3 columns with text in (1, 1) and (2, 2).
class SheetLinesTest : public SheetModelTest {
 protected:
  SheetLinesTest() {
    model_.SetSizes(4, 3);
    model_.column_model().SetColumnCount(3, kDefaultSheetColumnWidth);
    model_.GetCell(1, 1).SetFormula(u"first");
    model_.GetCell(2, 2).SetFormula(u"second");
  }

  std::u16string Text(int row, int column) {
    scada::aui::GridCell cell{.row = row, .column = column};
    model_.GetCell(cell);
    return cell.text;
  }

  SheetModel model_{SheetModelContext{
      .timed_data_service_ = timed_data_service_,
      .blinker_manager_ = blinker_manager_,
  }};
};

TEST_F(SheetLinesTest, AnInsertedRowMovesThoseFromItOn) {
  model_.InsertRow(2);

  EXPECT_EQ(Text(1, 1), u"first");
  EXPECT_EQ(Text(2, 2), u"");
  EXPECT_EQ(Text(3, 2), u"second");
  EXPECT_EQ(model_.cell(3, 2)->row(), 3);
  EXPECT_EQ(model_.row_count(), 4);
}

TEST_F(SheetLinesTest, ADeletedRowTakesItsCellsAndMovesThoseAfterIt) {
  model_.DeleteRow(1);

  EXPECT_EQ(Text(1, 1), u"");
  EXPECT_EQ(Text(1, 2), u"second");
  EXPECT_EQ(Text(2, 2), u"");
  EXPECT_EQ(model_.row_count(), 4);
}

TEST_F(SheetLinesTest, ColumnsMoveWithTheirWidths) {
  model_.DeleteColumn(2);
  model_.column_model().SetSize(1, 120);

  model_.InsertColumn(1);

  EXPECT_EQ(Text(1, 1), u"");
  EXPECT_EQ(Text(1, 2), u"first");
  EXPECT_EQ(model_.column_model().GetSize(1), kDefaultSheetColumnWidth);
  EXPECT_EQ(model_.column_model().GetSize(2), 120);

  model_.DeleteColumn(0);

  EXPECT_EQ(Text(1, 1), u"first");
  EXPECT_EQ(model_.column_model().GetSize(1), 120);
  EXPECT_EQ(model_.column_model().GetSize(2), kDefaultSheetColumnWidth);
}

TEST_F(SheetLinesTest, NothingIsInsertedOverAFilledLastLine) {
  EXPECT_TRUE(model_.CanInsertRow(0));
  EXPECT_FALSE(model_.CanInsertRow(4));
  EXPECT_FALSE(model_.CanInsertColumn(0));

  // A cell that was opened and left empty is no content.
  model_.GetCell(3, 0);
  EXPECT_TRUE(model_.CanInsertRow(0));
  model_.GetCell(3, 0).SetFormula(u"last");
  EXPECT_FALSE(model_.CanInsertRow(0));
}

TEST_F(SheetLinesTest, OnlyCellsThatHoldSomethingAreCounted) {
  model_.GetCell(0, 0);
  model_.SetRangeColor(scada::aui::GridRange::Cell(0, 1),
                       scada::aui::ColorCode::Yellow);

  EXPECT_EQ(model_.CountFilledCells(scada::aui::GridRange::Range(0, 0, 4, 3)),
            3);
}

TEST_F(SheetModelTest, ABlinkingCellCanBeMovedAndDeletedWithItsRow) {
  auto model = MakeAlertingSheet("TIT.200");
  model->InsertRow(0);
  ASSERT_NE(model->cell(1, 0), nullptr);
  EXPECT_TRUE(model->cell(1, 0)->is_blinking());

  model->DeleteRow(1);
  EXPECT_EQ(model->cell(1, 0), nullptr);
}

// The web client keeps a number format and color rules in a cell, and as many
// as 200 rows. Saving the window here used to drop them.
TEST_F(SheetModelTest, KeepsWhatAnotherClientWroteInACell) {
  SheetModel model{SheetModelContext{
      .timed_data_service_ = timed_data_service_,
      .blinker_manager_ = blinker_manager_,
  }};
  model.SetSizes(kSheetRowCount, kSheetColumnCount);
  WindowDefinition definition{"CusTable"};
  definition.AddItem("SheetCell")
      .SetInt("row", 200)
      .SetInt("col", 1)
      .SetString("text", "1")
      .SetString("format", "0.00");
  model.Load(definition);
  model.DeleteRow(0);

  WindowDefinition saved{"CusTable"};
  model.Save(saved);

  const WindowItem* cell = saved.FindItem("SheetCell");
  ASSERT_NE(cell, nullptr);
  EXPECT_EQ(cell->GetInt("row"), 199);
  EXPECT_EQ(cell->GetString("format"), "0.00");
}

TEST(SheetColumnNameTest, GoesOnWithTwoLettersAfterZ) {
  EXPECT_EQ(GetSheetColumnName(0), u"A");
  EXPECT_EQ(GetSheetColumnName(25), u"Z");
  EXPECT_EQ(GetSheetColumnName(26), u"AA");
  EXPECT_EQ(GetSheetColumnName(99), u"CV");
}

// Regression: ~SheetCell erases itself from SheetModel::blinking_cells_, so
// that set has to outlive the cells. It was declared after them, hence
// destroyed first, and closing a custom table holding a blinking cell
// segfaulted inside std::set::erase — reachable from any sheet whose cells are
// bound to live values.
TEST_F(SheetModelTest, DestroyingASheetWithABlinkingCellDoesNotUseFreedMemory) {
  auto model = MakeAlertingSheet("TIT.200");
  model.reset();
}

}  // namespace
