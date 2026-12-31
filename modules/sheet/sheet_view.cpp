#include "modules/sheet/sheet_view.h"

#include "aui/color.h"
#include "aui/grid.h"
#include "aui/qt/color_dialog.h"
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

#if defined(UI_QT)
#include <QLayout>
#include <QLineEdit>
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
  model_->SetSizes(100, 100);
  model_->column_model().SetColumnCount(model_->column_count(), 65);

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

  command_registry_.AddCommand(
      Command{ID_EDIT}
          .set_execute_handler([this] {
            model_->SetEditing(!model_->is_editing());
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
