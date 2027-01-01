#include "modules/sheet/sheet_menu_model.h"

#include "aui/translation.h"
#include "controller/command_handler.h"
#include "resources/common_resources.h"

#include <utility>

bool SheetMenuModel::Delegate::IsCommandIdChecked(int command_id) const {
  auto* handler = commands_.GetCommandHandler(command_id);
  return handler && handler->IsCommandChecked(command_id);
}

bool SheetMenuModel::Delegate::IsCommandIdEnabled(int command_id) const {
  auto* handler = commands_.GetCommandHandler(command_id);
  return handler && handler->IsCommandEnabled(command_id);
}

void SheetMenuModel::Delegate::ExecuteCommand(int command_id) {
  if (auto* handler = commands_.GetCommandHandler(command_id))
    handler->ExecuteCommand(command_id);
}

SheetMenuModel::SheetMenuModel(CommandHandler& commands)
    : delegate_{commands}, model_{&delegate_} {
  model_.AddItem(ID_GRAPH_COLOR, Translate("Color..."));
}

SheetMenuModel::~SheetMenuModel() = default;

// SheetLineMenuModel ---------------------------------------------------------

SheetLineMenuModel::SheetLineMenuModel(Kind kind, Actions actions)
    : actions_{std::move(actions)} {
  const bool row = kind == Kind::Row;
  model_.AddItem(static_cast<int>(SheetLineCommand::InsertBefore),
                 row ? Translate("Insert 1 row above")
                     : Translate("Insert 1 column left"));
  model_.AddItem(static_cast<int>(SheetLineCommand::InsertAfter),
                 row ? Translate("Insert 1 row below")
                     : Translate("Insert 1 column right"));
  model_.AddSeparator(scada::aui::NORMAL_SEPARATOR);
  model_.AddItem(static_cast<int>(SheetLineCommand::Delete),
                 row ? Translate("Delete row") : Translate("Delete column"));
}

SheetLineMenuModel::~SheetLineMenuModel() = default;

bool SheetLineMenuModel::IsCommandIdChecked(int command_id) const {
  return false;
}

bool SheetLineMenuModel::IsCommandIdEnabled(int command_id) const {
  return GetDisabledReasonForCommandId(command_id).empty();
}

std::u16string SheetLineMenuModel::GetDisabledReasonForCommandId(
    int command_id) const {
  return actions_.disabled_reason(static_cast<SheetLineCommand>(command_id));
}

void SheetLineMenuModel::ExecuteCommand(int command_id) {
  actions_.execute(static_cast<SheetLineCommand>(command_id));
}
