#pragma once

#include "aui/color.h"
#include "aui/point.h"
#include "base/awaitable.h"
#include "base/cancelation.h"
#include "controller/command_registry.h"
#include "controller/contents_model.h"
#include "controller/controller.h"
#include "controller/controller_context.h"
#include "controller/selection_model.h"
#include "modules/sheet/sheet_menu_model.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace scada::aui {
class Grid;
}

#if defined(UI_QT)
class QLineEdit;
class QWidget;
#endif

class SheetModel;

class SheetController : protected ControllerContext,
                        public Controller,
                        public ContentsModel {
 public:
  explicit SheetController(const ControllerContext& context);

  // Controller
  virtual std::unique_ptr<UiView> Init(
      const WindowDefinition& definition) override;
  virtual void Save(WindowDefinition& definition) override;
  virtual CommandHandler* GetCommandHandler(unsigned command_id) override;
  virtual SelectionModel* GetSelectionModel() override { return &selection_; }
  virtual ContentsModel* GetContentsModel() override { return this; }

  // ContentsModel
  virtual void AddContainedItem(const scada::NodeId& node_id,
                                unsigned flags) override;

 private:
  class ContentsView;

  void UpdateEditing();
  void UpdateFormulaRow();
  void ClearSelection();

  // Asks for the color of the selected cells.
  Awaitable<void> ChooseSelectionColor();

  // Shows the menu of the heading of `line`, a row or a column, at `point`.
  void ShowLineMenu(SheetLineMenuModel::Kind kind,
                    int line,
                    const scada::aui::Point& point);
  SheetLineMenuModel::Actions MakeLineActions(SheetLineMenuModel::Kind kind);
  // Why `command` cannot run on `menu_line_`, or nothing when it can.
  std::u16string GetDisabledReason(SheetLineMenuModel::Kind kind,
                                   SheetLineCommand command) const;
  void InsertLine(SheetLineMenuModel::Kind kind, int at);
  // Deletes a line, asking first when it holds something.
  Awaitable<void> DeleteLine(SheetLineMenuModel::Kind kind, int at);
  // Runs `change`, which moves the lines from `at` on by `delta`, keeping the
  // current cell, the widths on the screen and the scroll position.
  void ChangeLines(SheetLineMenuModel::Kind kind,
                   int at,
                   int delta,
                   const std::function<void()>& change);

  // The sizes of all rows and columns on the screen.
  struct SectionSizes {
    std::vector<int> columns;
    std::vector<int> rows;
  };
  SectionSizes GetSectionSizes() const;
  // Runs `change`, which resets the model, and gives the lines `sizes`: on a
  // reset the grid widens every column to its title.
  void ResetKeepingSizes(const SectionSizes& sizes,
                         const std::function<void()>& change);

  // Gives the columns resized by hand their saved width, and follows the next
  // changes.
  void TrackColumnWidths();

  NodeIdSet GetSelectedNodeIdList();

  void OnFormulaEdited();
  void OnSelectionChanged();

  std::shared_ptr<SheetModel> model_;

  SelectionModel selection_{{timed_data_service_}};

#if defined(UI_QT)
  QWidget* contents_view_ = nullptr;
  QLineEdit* formula_row_ = nullptr;
#endif

  scada::aui::Grid* grid_ = nullptr;

  CommandRegistry command_registry_;

  // Cross-platform context menu, backed by `command_registry_`. Declared after
  // it so the registry outlives the menu's delegate.
  SheetMenuModel sheet_menu_model_{command_registry_};

  // The menus of the headings, and the line whose heading was clicked.
  SheetLineMenuModel row_menu_model_{
      SheetLineMenuModel::Kind::Row,
      MakeLineActions(SheetLineMenuModel::Kind::Row)};
  SheetLineMenuModel column_menu_model_{
      SheetLineMenuModel::Kind::Column,
      MakeLineActions(SheetLineMenuModel::Kind::Column)};
  int menu_line_ = 0;

  // Set during `ResetKeepingSizes`, whose resizing is not done by hand.
  bool restoring_sizes_ = false;

  // Expires with the view, for coroutines that wait on a dialog.
  Cancelation cancelation_;

  friend class SheetCell;
};
