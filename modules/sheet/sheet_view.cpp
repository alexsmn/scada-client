#include "modules/sheet/sheet_view.h"

#include "aui/color.h"
#include "aui/dialog_service.h"
#include "aui/grid.h"
#include "aui/qt/color_dialog.h"
#include "aui/translation.h"
#include "base/u16format.h"
#include "base/utf_convert.h"
#include "common/formula_util.h"
#include "controller/controller_delegate.h"
#include "controller/selection_model.h"
#include "model/scada_node_ids.h"
#include "modules/sheet/sheet_cell.h"
#include "modules/sheet/sheet_model.h"
#include "node_service/node_service.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "scada/session_service.h"
#include "ui/common/client_utils.h"

#include <optional>
#include <utility>
#include <vector>

#if defined(UI_QT)
#include <QHeaderView>
#include <QLayout>
#include <QLineEdit>
#include <QScrollBar>
#endif

const int kFormulaRowHeight = 20;

// SheetController

SheetController::SheetController(const ControllerContext& context)
    : ControllerContext{context},
      model_{std::make_shared<SheetModel>(
          SheetModelContext{timed_data_service_, blinker_manager_})} {
  selection_.multiple_handler = [this] { return GetSelectedNodeIdList(); };
}

std::unique_ptr<UiView> SheetController::Init(
    const WindowDefinition& definition) {
  model_->SetSizes(kSheetRowCount, kSheetColumnCount);
  model_->column_model().SetColumnCount(model_->column_count(),
                                        kDefaultSheetColumnWidth);

  model_->Load(definition);

  grid_ = new scada::aui::Grid{
      model_,
      std::shared_ptr<scada::aui::HeaderModel>{model_, &model_->row_model()},
      std::shared_ptr<scada::aui::HeaderModel>{model_,
                                               &model_->column_model()}};

#if defined(UI_QT)
  formula_row_ = new QLineEdit;
  QObject::connect(formula_row_, &QLineEdit::editingFinished,
                   [this] { OnFormulaEdited(); });

  auto* layout = new QVBoxLayout;
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(formula_row_);
  layout->addWidget(grid_);

  contents_view_ = new QWidget;
  contents_view_->setLayout(layout);

#endif

  grid_->SetSelectionChangeHandler([this] { OnSelectionChanged(); });

  grid_->SetContextMenuHandler([this](const scada::aui::Point& point) {
    // While editing, offer the view's cross-platform menu model (the "Color..."
    // command); otherwise fall back to the generic item popup. Replaces the
    // Windows-only `IDR_SHEET_POPUP` resource menu.
    controller_delegate_.ShowPopupMenu(
        model_->is_editing() ? &sheet_menu_model_.model() : nullptr, point,
        true);
  });

  // The headings are on the screen only while editing.
  for (const auto& [kind, header] :
       {std::pair{SheetLineMenuModel::Kind::Row, grid_->verticalHeader()},
        std::pair{SheetLineMenuModel::Kind::Column,
                  grid_->horizontalHeader()}}) {
    header->setContextMenuPolicy(Qt::CustomContextMenu);
    QObject::connect(header, &QWidget::customContextMenuRequested, grid_,
                     [this, kind, header](const QPoint& pos) {
                       ShowLineMenu(kind, header->logicalIndexAt(pos),
                                    header->viewport()->mapToGlobal(pos));
                     });
  }

  TrackColumnWidths();

  command_registry_.AddCommand(
      Command{ID_EDIT}
          .set_execute_handler([this] {
            ResetKeepingSizes(GetSectionSizes(), [this] {
              model_->SetEditing(!model_->is_editing());
            });
            UpdateEditing();
          })
          .set_enabled_handler([this] {
            return session_service_.HasAccessRight(
                scada::AccessRight::kConfigure);
          })
          .set_checked_handler([this] { return model_->is_editing(); }));

  command_registry_.AddCommand(
      Command{ID_GRAPH_COLOR}
          .set_execute_handler([this] {
            CoSpawn(executor_, cancelation_,
                    [this] { return ChooseSelectionColor(); });
          })
          .set_enabled_handler([this] { return model_->is_editing(); }));

  UpdateEditing();

  return std::unique_ptr<UiView>{contents_view_};
}

void SheetController::Save(WindowDefinition& definition) {
  model_->Save(definition);
}

void SheetController::AddContainedItem(const scada::NodeId& node_id,
                                       unsigned flags) {
  const auto& current_index = grid_->GetCurrentIndex();
  if (model_->is_editing() && current_index.column != -1 &&
      current_index.row != -1) {
    SheetCell& cell = model_->GetCell(current_index.row, current_index.column);
    cell.SetFormula(u'=' + UtfConvert<char16_t>(MakeNodeIdFormula(node_id)));
  }
}

void SheetController::UpdateEditing() {
  grid_->SetExpandAllowed(model_->is_editing());

  grid_->SetColumnHeaderVisible(model_->is_editing());
  grid_->SetRowHeaderVisible(model_->is_editing());

  UpdateFormulaRow();
}

CommandHandler* SheetController::GetCommandHandler(unsigned command_id) {
  return command_registry_.GetCommandHandler(command_id);
}

Awaitable<void> SheetController::ChooseSelectionColor() {
  const CancelationRef alive = cancelation_.ref();
  const scada::aui::GridRange range = grid_->GetSelectionRange();
  if (range.empty())
    co_return;

  const std::optional<QColor> color = co_await scada::aui::ChooseColor(
      model_->GetRangeColor(range).qcolor(), grid_);
  if (!alive.canceled() && color)
    model_->SetRangeColor(range, *color);
}

void SheetController::TrackColumnWidths() {
  QHeaderView* header = grid_->horizontalHeader();
  // The grid fits its columns to what is in them. That stays for those nobody
  // has resized; before the widths were followed, all were saved as such.
  for (int column = 0; column < header->count(); ++column) {
    const int width = model_->column_model().GetSize(column);
    if (width != kDefaultSheetColumnWidth)
      header->resizeSection(column, width);
  }
  QObject::connect(header, &QHeaderView::sectionResized, grid_,
                   [this](int column, int /*old_size*/, int new_size) {
                     if (!restoring_sizes_ && new_size > 0)
                       model_->column_model().SetSize(column, new_size);
                   });
}

SheetLineMenuModel::Actions SheetController::MakeLineActions(
    SheetLineMenuModel::Kind kind) {
  return {
      .disabled_reason =
          [this, kind](SheetLineCommand command) {
            return GetDisabledReason(kind, command);
          },
      .execute =
          [this, kind](SheetLineCommand command) {
            if (command == SheetLineCommand::Delete) {
              CoSpawn(executor_, cancelation_, [this, kind, at = menu_line_] {
                return DeleteLine(kind, at);
              });
              return;
            }
            InsertLine(kind,
                       menu_line_ + (command == SheetLineCommand::InsertAfter));
          },
  };
}

std::u16string SheetController::GetDisabledReason(
    SheetLineMenuModel::Kind kind,
    SheetLineCommand command) const {
  if (command == SheetLineCommand::Delete)
    return {};

  const bool row = kind == SheetLineMenuModel::Kind::Row;
  const int at = menu_line_ + (command == SheetLineCommand::InsertAfter);
  if (at >= (row ? model_->row_count() : model_->column_count())) {
    return row ? Translate("This is the last row of the table.")
               : Translate("This is the last column of the table.");
  }
  if (row ? model_->CanInsertRow(at) : model_->CanInsertColumn(at))
    return {};
  return row ? Translate("There is no room: the last row is not empty.")
             : Translate("There is no room: the last column is not empty.");
}

void SheetController::ShowLineMenu(SheetLineMenuModel::Kind kind,
                                   int line,
                                   const scada::aui::Point& point) {
  if (line < 0 || !model_->is_editing())
    return;

  // A heading takes no focus, so the text being typed in a cell or in the
  // formula row is entered here, before its cell moves.
  grid_->RequestFocus();

  // As a press on the heading does, so that it is seen which line is meant.
  const bool row = kind == SheetLineMenuModel::Kind::Row;
  if (row)
    grid_->selectRow(line);
  else
    grid_->selectColumn(line);

  menu_line_ = line;
  controller_delegate_.ShowPopupMenu(
      row ? &row_menu_model_.model() : &column_menu_model_.model(), point,
      true);
}

void SheetController::InsertLine(SheetLineMenuModel::Kind kind, int at) {
  ChangeLines(kind, at, 1, [this, kind, at] {
    if (kind == SheetLineMenuModel::Kind::Row)
      model_->InsertRow(at);
    else
      model_->InsertColumn(at);
  });
}

Awaitable<void> SheetController::DeleteLine(SheetLineMenuModel::Kind kind,
                                            int at) {
  const CancelationRef alive = cancelation_.ref();
  const bool row = kind == SheetLineMenuModel::Kind::Row;
  const int filled = model_->CountFilledCells(
      row ? scada::aui::GridRange::Range(at, 0, 1, model_->column_count())
          : scada::aui::GridRange::Range(0, at, model_->row_count(), 1));
  if (filled > 0) {
    const std::u16string message =
        row ? u16format(Translate("Delete row {}? Cells that will be lost: {}. "
                                  "This cannot be undone."),
                        at + 1, filled)
            : u16format(Translate("Delete column {}? Cells that will be lost: "
                                  "{}. This cannot be undone."),
                        GetSheetColumnName(at), filled);
    const std::u16string title =
        row ? Translate("Delete row") : Translate("Delete column");
    const MessageBoxResult answer = co_await dialog_service_.RunMessageBox(
        message, title, MessageBoxMode::QuestionYesNoDefaultNo);
    if (alive.canceled() || answer != MessageBoxResult::Yes)
      co_return;
  }

  ChangeLines(kind, at, -1, [this, row, at] {
    if (row)
      model_->DeleteRow(at);
    else
      model_->DeleteColumn(at);
  });
}

void SheetController::ChangeLines(SheetLineMenuModel::Kind kind,
                                  int at,
                                  int delta,
                                  const std::function<void()>& change) {
  const bool row = kind == SheetLineMenuModel::Kind::Row;
  SectionSizes sizes = GetSectionSizes();
  std::vector<int>& lines = row ? sizes.rows : sizes.columns;
  const int usual = row ? grid_->verticalHeader()->defaultSectionSize()
                        : kDefaultSheetColumnWidth;
  // One line comes and another goes, so the count stays.
  if (delta > 0) {
    lines.insert(lines.begin() + at, usual);
    lines.pop_back();
  } else {
    lines.erase(lines.begin() + at);
    lines.push_back(usual);
  }
  scada::aui::GridModelIndex current = grid_->GetCurrentIndex();
  const int scroll_x = grid_->horizontalScrollBar()->value();
  const int scroll_y = grid_->verticalScrollBar()->value();

  ResetKeepingSizes(sizes, change);

  // The change was told to the view as a new sheet, which has nothing selected.
  // The selection goes with its cell: at the same place there is another one,
  // and the formula row would write into it.
  int& line = row ? current.row : current.column;
  const int count = row ? model_->row_count() : model_->column_count();
  const bool deleted = delta < 0 && line == at;
  if (line >= at)
    line += delta;
  if (current.is_valid() && !deleted && line < count) {
    grid_->selectionModel()->setCurrentIndex(
        grid_->model()->index(current.row, current.column),
        QItemSelectionModel::ClearAndSelect);
  } else {
    OnSelectionChanged();
  }
  grid_->horizontalScrollBar()->setValue(scroll_x);
  grid_->verticalScrollBar()->setValue(scroll_y);
}

SheetController::SectionSizes SheetController::GetSectionSizes() const {
  SectionSizes sizes;
  const QHeaderView& columns = *grid_->horizontalHeader();
  for (int column = 0; column < columns.count(); ++column)
    sizes.columns.push_back(columns.sectionSize(column));
  const QHeaderView& rows = *grid_->verticalHeader();
  for (int row = 0; row < rows.count(); ++row)
    sizes.rows.push_back(rows.sectionSize(row));
  return sizes;
}

void SheetController::ResetKeepingSizes(const SectionSizes& sizes,
                                        const std::function<void()>& change) {
  restoring_sizes_ = true;
  change();
  for (int column = 0; column < static_cast<int>(sizes.columns.size());
       ++column) {
    grid_->horizontalHeader()->resizeSection(column, sizes.columns[column]);
  }
  for (int row = 0; row < static_cast<int>(sizes.rows.size()); ++row)
    grid_->verticalHeader()->resizeSection(row, sizes.rows[row]);
  restoring_sizes_ = false;
}

void SheetController::ClearSelection() {
  const auto& range = grid_->GetSelectionRange();
  if (!range.empty())
    model_->ClearRange(range);
}

void SheetController::UpdateFormulaRow() {
#if defined(UI_QT)
  formula_row_->setVisible(model_->is_editing());
#endif

  if (!model_->is_editing())
    return;

  scada::aui::GridRange range = grid_->GetSelectionRange();

#if defined(UI_QT)
  formula_row_->setEnabled(!range.empty());
#endif

  std::u16string text;
  if (!range.empty()) {
    const SheetCell* cell = model_->cell(range.row(), range.column());
    if (cell)
      text = cell->formula();
  }

#if defined(UI_QT)
  formula_row_->setText(QString::fromStdU16String(text));
#endif
}

void SheetController::OnFormulaEdited() {
  const auto& current_index = grid_->GetCurrentIndex();
  if (!current_index.is_valid())
    return;

#if defined(UI_QT)
  const auto& text = formula_row_->text().toStdU16String();
#endif

  if (model_->SetCellText(current_index.row, current_index.column, text))
    grid_->RequestFocus();
}

void SheetController::OnSelectionChanged() {
  UpdateFormulaRow();

  scada::aui::GridRange range = grid_->GetSelectionRange();
  if (range.empty()) {
    selection_.Clear();
  } else if (range.is_cell()) {
    const SheetCell* cell = model_->cell(range.row(), range.column());
    if (cell)
      selection_.SelectTimedData(cell->timed_data_);
    else
      selection_.Clear();
  } else {
    selection_.SelectMultiple();
  }
}

NodeIdSet SheetController::GetSelectedNodeIdList() {
  NodeIdSet result;

  const auto& range = grid_->GetSelectionRange();
  if (range.empty())
    return result;

  for (int row = range.row(); row <= range.last_row(); ++row) {
    for (int column = range.column(); column <= range.last_column(); ++column) {
      const SheetCell* cell = model_->cell(row, column);
      if (cell) {
        if (auto node_id = cell->timed_data().node_id(); !node_id.is_null()) {
          result.emplace(std::move(node_id));
        }
      }
    }
  }

  return result;
}
