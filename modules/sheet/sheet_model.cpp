#include "modules/sheet/sheet_model.h"

#include "aui/color.h"
#include "aui/models/grid_range.h"
#include "base/check.h"
#include "modules/sheet/sheet_cell.h"
#include "profile/window_definition.h"

#include <boost/log/trivial.hpp>

#include <algorithm>
#include <utility>

namespace {

// The sheet stores alignment as the DT_* flags its formats and saved windows
// have always used; the grid speaks TableColumn::Alignment.
scada::aui::TableColumn::Alignment SheetAlignmentToAui(unsigned char align) {
  switch (align) {
    case DT_RIGHT:
      return scada::aui::TableColumn::RIGHT;
    case DT_CENTER:
      return scada::aui::TableColumn::CENTER;
    default:
      return scada::aui::TableColumn::LEFT;
  }
}

// The attributes of a saved cell that this client reads and writes itself.
constexpr const char* kCellAttributes[] = {"row",   "col",   "text",
                                           "align", "color", "header"};

// Where a line goes when one is inserted as `at`.
std::optional<int> MoveForInsertion(int at, int line) {
  return line >= at ? line + 1 : line;
}

// Where a line goes when `at` is deleted.
std::optional<int> MoveForDeletion(int at, int line) {
  if (line == at)
    return std::nullopt;
  return line > at ? line - 1 : line;
}

std::optional<int> KeepLine(int line) {
  return line;
}

}  // namespace

std::u16string GetSheetColumnName(int column) {
  scada::base::Check(column >= 0);
  std::u16string name;
  for (int rest = column + 1; rest > 0; rest = (rest - 1) / 26)
    name.insert(name.begin(), static_cast<char16_t>(u'A' + (rest - 1) % 26));
  return name;
}

// SheetColumnModel -----------------------------------------------------------

std::u16string SheetColumnModel::GetTitle(int index) const {
  return GetSheetColumnName(index);
}

// SheetModel -----------------------------------------------------------------

SheetModel::SheetModel(SheetModelContext&& context)
    : SheetModelContext{std::move(context)},
      Blinker{SheetModelContext::blinker_manager_} {
  Blinker::Start();
}

SheetModel::~SheetModel() {}

void SheetModel::Load(const WindowDefinition& definition) {
  for (const auto& item : definition.items) {
    if (item.name_is("SheetCell")) {
      // The window definition is profile data, so a coordinate outside the
      // sheet is a malformed file, never an invariant: `GetCell` would panic
      // on it, and the sheet is sized before `Load` runs.
      int row = item.GetInt("row", 0) - 1;
      int col = item.GetInt("col", 0) - 1;
      if (row < 0 || col < 0 || row >= row_count() || col >= column_count()) {
        BOOST_LOG_TRIVIAL(warning)
            << "Sheet cell (" << (row + 1) << ", " << (col + 1)
            << ") is outside the " << row_count() << "x" << column_count()
            << " sheet and was skipped";
        continue;
      }

      SheetCell& cell = GetCell(row, col);

      cell.SetFormula(item.GetString16("text"));

      SheetFormatBase format;

      auto align = item.GetString("align", "left");
      if (align == "right")
        format.align = DT_RIGHT;
      else if (align == "center")
        format.align = DT_CENTER;
      else
        format.align = DT_LEFT;

      auto color_string = item.GetString("color");
      if (!color_string.empty())
        format.color = scada::aui::StringToColor(color_string);

      format.header = item.GetBool("header");

      cell.format_ = formats().Get(format);

      if (const auto* attributes = item.attributes.if_object()) {
        cell.other_attributes_ = *attributes;
        for (const char* name : kCellAttributes)
          cell.other_attributes_.erase(name);
      }

    } else if (item.name_is("Column")) {
      // Same data path: `ColumnHeaderModel::SetSize` subscripts its vector
      // with this index, so an out-of-range column was an out-of-bounds write.
      int ix = item.GetInt("ix", 0) - 1;
      if (ix < 0 || ix >= column_count()) {
        BOOST_LOG_TRIVIAL(warning)
            << "Sheet column " << (ix + 1) << " is outside the "
            << column_count() << " columns and was skipped";
        continue;
      }

      int width = item.GetInt("width", 0);
      if (width <= 0)
        width = 100;
      column_model().SetSize(ix, width);
    }
  }
}

void SheetModel::Save(WindowDefinition& definition) {
  for (int i = 0; i < column_count(); ++i) {
    WindowItem& item = definition.AddItem("Column");
    item.SetInt("ix", i + 1);
    item.SetInt("width", column_model().GetSize(i));
  }

  for (int i = 0; i < row_count(); i++) {
    for (int j = 0; j < column_count(); j++) {
      if (const SheetCell* cell = this->cell(i, j)) {
        WindowItem& item = definition.AddItem("SheetCell");
        item.attributes = cell->other_attributes_;
        // coords
        item.SetInt("row", i + 1);
        item.SetInt("col", j + 1);
        // data
        item.SetString("text", cell->formula());

        if (cell->format_) {
          // color
          if (cell->format_->color != scada::aui::ColorCode::Transparent)
            item.SetString("color",
                           scada::aui::ColorToString(cell->format_->color));

          // align
          if (cell->format_->align == DT_RIGHT)
            item.SetString("align", "right");
          else if (cell->format_->align == DT_CENTER)
            item.SetString("align", "center");

          if (cell->format_->header)
            item.SetBool("header", true);
        }
      }
    }
  }
}

void SheetModel::SetSizes(int row_count, int column_count) {
  scada::base::Check(row_count > 0);
  scada::base::Check(column_count > 0);

  if (row_count_ == row_count && column_count_ == column_count)
    return;

  std::vector<std::unique_ptr<SheetCell>> new_cells(row_count * column_count);

  int crow = (std::min)(row_count, row_count_);        // rows to copy
  int ccol = (std::min)(column_count, column_count_);  // columns to copy
  for (int i = 0; i < crow; i++) {
    for (int j = 0; j < ccol; j++)
      // Row-major over the *new* column count, matching `mutable_cell`. This
      // multiplied by `row_count` until 2026-09-07, which coincided with the
      // right index only while the sheet stayed square — the one call the
      // tree makes is `SetSizes(100, 100)` on an empty sheet — and for any
      // other shape wrote past `new_cells`.
      new_cells[i * column_count + j] = std::move(mutable_cell(i, j));
  }

  cells_.swap(new_cells);
  column_count_ = column_count;
  row_count_ = row_count;

  NotifyModelChanged();
}

bool SheetModel::CanInsertRow(int at) const {
  return at >= 0 && at < row_count_ &&
         CountFilledCells(scada::aui::GridRange::Range(row_count_ - 1, 0, 1,
                                                       column_count_)) == 0;
}

bool SheetModel::CanInsertColumn(int at) const {
  return at >= 0 && at < column_count_ &&
         CountFilledCells(scada::aui::GridRange::Range(0, column_count_ - 1,
                                                       row_count_, 1)) == 0;
}

void SheetModel::InsertRow(int at) {
  scada::base::Check(CanInsertRow(at));
  MoveCells([at](int row) { return MoveForInsertion(at, row); }, KeepLine);
}

void SheetModel::InsertColumn(int at) {
  scada::base::Check(CanInsertColumn(at));
  MoveColumns([at](int column) { return MoveForInsertion(at, column); });
}

void SheetModel::DeleteRow(int at) {
  scada::base::Check(at >= 0 && at < row_count_);
  MoveCells([at](int row) { return MoveForDeletion(at, row); }, KeepLine);
}

void SheetModel::DeleteColumn(int at) {
  scada::base::Check(at >= 0 && at < column_count_);
  MoveColumns([at](int column) { return MoveForDeletion(at, column); });
}

void SheetModel::MoveColumns(const MoveLine& move_column) {
  std::vector<int> widths(column_count_, kDefaultSheetColumnWidth);
  for (int column = 0; column < column_count_; ++column) {
    const std::optional<int> to = move_column(column);
    if (to && *to < column_count_)
      widths[*to] = column_model_.GetSize(column);
  }
  for (int column = 0; column < column_count_; ++column)
    column_model_.SetSize(column, widths[column]);

  MoveCells(KeepLine, move_column);
}

void SheetModel::MoveCells(const MoveLine& move_row,
                           const MoveLine& move_column) {
  std::vector<std::unique_ptr<SheetCell>> new_cells(cells_.size());
  for (std::unique_ptr<SheetCell>& cell : cells_) {
    if (!cell)
      continue;
    const std::optional<int> row = move_row(cell->row());
    const std::optional<int> column = move_column(cell->column());
    if (!row || !column || *row >= row_count_ || *column >= column_count_)
      continue;
    cell->SetPosition(*row, *column);
    new_cells[*row * column_count_ + *column] = std::move(cell);
  }

  // The dropped cells are destroyed with the old vector, when the sheet is
  // whole again: a blinking one notifies of its own going.
  cells_.swap(new_cells);
  new_cells.clear();

  NotifyModelChanged();
}

int SheetModel::CountFilledCells(const scada::aui::GridRange& range) const {
  int count = 0;
  for (int row = range.row(); row <= range.last_row(); ++row) {
    for (int column = range.column(); column <= range.last_column(); ++column) {
      const SheetCell* cell = this->cell(row, column);
      if (cell && !cell->is_blank())
        ++count;
    }
  }
  return count;
}

void SheetModel::SetEditing(bool editing) {
  if (editing_ == editing)
    return;

  editing_ = editing;
  NotifyModelChanged();
}

int SheetModel::GetRowCount() {
  return row_count_;
}

void SheetModel::GetCell(scada::aui::GridCell& cell) {
  const SheetCell* c = this->cell(cell.row, cell.column);
  if (!c)
    return;

  cell.text = editing_ ? c->formula() : c->GetDisplayText();

  if (c->format_)
    cell.alignment = SheetAlignmentToAui(c->format_->align);

  // A cell answers with a role or with a literal colour, never both (see
  // `scada::aui::ColorRole`). The operator's own fill and the blink highlight
  // are literals and win; an unfilled header asks for the palette's header
  // role, so the band follows the theme (task 696).
  if (c->format_ && c->format_->color != scada::aui::ColorCode::Transparent)
    cell.cell_color = c->format_->color;
  else if (c->format_ && c->format_->header)
    cell.color_role = scada::aui::ColorRole::Header;

  if (!editing_ && c->is_blinking() && Blinker::GetState()) {
    cell.color_role = scada::aui::ColorRole::Default;
    cell.cell_color = scada::aui::ColorCode::Yellow;
  }
}

SheetCell& SheetModel::GetCell(int row, int column) {
  auto& cell = mutable_cell(row, column);
  if (!cell)
    cell.reset(new SheetCell(*this, row, column));
  return *cell;
}

void SheetModel::ClearRange(const scada::aui::GridRange& range) {
  scada::base::Check(!range.empty());

  scada::aui::GridRange update_range;

  for (int row = range.row(); row <= range.last_row(); ++row) {
    for (int column = range.column(); column <= range.last_column(); ++column) {
      auto& cell = mutable_cell(row, column);
      if (cell) {
        cell.reset();
        update_range.Expand(row, column);
      }
    }
  }

  NotifyRangeChanged(update_range);
}

void SheetModel::OnBlink(bool state) {
  if (editing_)
    return;
  if (blinking_cells_.empty())
    return;

  SheetCell& first_cell = **blinking_cells_.begin();

  scada::aui::GridRange range =
      scada::aui::GridRange::Cell(first_cell.row(), first_cell.column());

  for (auto i = std::next(blinking_cells_.begin()); i != blinking_cells_.end();
       ++i) {
    SheetCell& cell = **i;
    range.Expand(cell.row(), cell.column());
  }

  NotifyRangeChanged(range);
}

scada::aui::Color SheetModel::GetRangeColor(
    const scada::aui::GridRange& range) const {
  if (range.empty())
    return scada::aui::ColorCode::Transparent;

  auto* cell = this->cell(range.row(), range.column());
  if (!cell || !cell->format_)
    return scada::aui::ColorCode::Transparent;

  return cell->format_->color;
}

void SheetModel::SetRangeColor(const scada::aui::GridRange& range,
                               scada::aui::Color color) {
  scada::aui::GridRange update_range;

  for (int column = range.column(); column <= range.last_column(); ++column) {
    for (int row = range.row(); row <= range.last_row(); ++row) {
      SheetCell& cell = GetCell(row, column);

      SheetFormatBase format = cell.format_ ? *cell.format_ : SheetFormatBase();
      if (format.color != color) {
        format.color = color;
        cell.format_ = formats_.Get(format);
        update_range.Expand(cell.row(), cell.column());
      }
    }
  }

  NotifyRangeChanged(update_range);
}

bool SheetModel::SetCellText(int row, int column, const std::u16string& text) {
  GetCell(row, column).SetFormula(text);
  // TODO: Update formula row on model change notification.
  // UpdateFormulaRow();
  return true;
}

bool SheetModel::IsEditable(int row, int column) {
  return is_editing();
}
