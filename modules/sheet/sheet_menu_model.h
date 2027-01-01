#pragma once

#include "aui/models/simple_menu_model.h"
#include "base/lifetime.h"

#include <functional>
#include <string>

class CommandHandler;

// Builds and owns the custom-table (sheet) view's cross-platform context menu
// model.
//
// This mirrors the view-specific portion of the legacy Windows-only
// `IDR_SHEET_POPUP` resource menu -- the "Color..." command `SheetController`
// contributes while editing -- as an `aui::MenuModel`, so it renders
// identically on Windows and macOS through the shared menu-model path
// instead of a `CMenu::LoadMenu` that only exists on Windows. The node-specific
// commands the resource menu carried via its `<Item>` placeholder are supplied
// by the generic context menu the shell appends.
//
// Checked/enabled state and command execution are delegated to the supplied
// `CommandHandler` (the `SheetController`'s command registry).
class SheetMenuModel {
 public:
  explicit SheetMenuModel(CommandHandler& commands);
  ~SheetMenuModel();

  SheetMenuModel(const SheetMenuModel&) = delete;
  SheetMenuModel& operator=(const SheetMenuModel&) = delete;

  // The top-level menu model, suitable for the `merge_menu` argument of
  // `ControllerDelegate::ShowPopupMenu`.
  scada::aui::MenuModel& model() SCADA_LIFETIME_BOUND { return model_; }

 private:
  // Routes menu item state queries and activation to the backing command
  // handler, keyed by command id. Mirrors `SimpleMenuCommandHandler` but is
  // kept local so the sheet module does not depend on `main_window/`.
  class Delegate : public scada::aui::SimpleMenuModel::Delegate {
   public:
    explicit Delegate(CommandHandler& commands) : commands_{commands} {}

    // scada::aui::SimpleMenuModel::Delegate
    virtual bool IsCommandIdChecked(int command_id) const override;
    virtual bool IsCommandIdEnabled(int command_id) const override;
    virtual void ExecuteCommand(int command_id) override;

   private:
    CommandHandler& commands_;
  };

  // Order matters: `delegate_` is referenced by the model constructed after it.
  Delegate delegate_;
  scada::aui::SimpleMenuModel model_;
};

// What the menu of a row's or a column's heading can do with that line.
enum class SheetLineCommand { InsertBefore, InsertAfter, Delete };

// Builds and owns the context menu of a row's or a column's heading, shown
// while editing: insert a line on either side of it, or delete it.
class SheetLineMenuModel : private scada::aui::SimpleMenuModel::Delegate {
 public:
  // Whose heading the menu is for.
  enum class Kind { Row, Column };

  // What the menu asks of the view that shows it.
  struct Actions {
    // Why the command cannot run now, for the operator; empty when it can.
    // Asked when the menu is shown.
    std::function<std::u16string(SheetLineCommand)> disabled_reason;
    // Runs the command that was chosen.
    std::function<void(SheetLineCommand)> execute;
  };

  SheetLineMenuModel(Kind kind, Actions actions);
  ~SheetLineMenuModel();

  SheetLineMenuModel(const SheetLineMenuModel&) = delete;
  SheetLineMenuModel& operator=(const SheetLineMenuModel&) = delete;

  // Suitable for the `merge_menu` of `ControllerDelegate::ShowPopupMenu`.
  scada::aui::MenuModel& model() SCADA_LIFETIME_BOUND { return model_; }

 private:
  // scada::aui::SimpleMenuModel::Delegate
  virtual bool IsCommandIdChecked(int command_id) const override;
  virtual bool IsCommandIdEnabled(int command_id) const override;
  virtual std::u16string GetDisabledReasonForCommandId(
      int command_id) const override;
  virtual void ExecuteCommand(int command_id) override;

  const Actions actions_;
  scada::aui::SimpleMenuModel model_{this};
};
