#include "vidicon/display/native/vidicon_display_menu_model.h"

#include "base/utf_convert.h"

#include <utility>

namespace {

// Above every command of the client: the shell leaves out of the object's own
// menu the commands this one lists.
constexpr int kFirstCommandId = 1 << 20;

}  // namespace

VidiconDisplayMenuModel::VidiconDisplayMenuModel(
    std::vector<DisplayAction> actions,
    RunHandler run)
    : actions_{std::move(actions)}, run_{std::move(run)} {
  int command_id = kFirstCommandId;
  for (const DisplayAction& action : actions_) {
    if (action.separator_before)
      model_.AddSeparator(scada::aui::NORMAL_SEPARATOR);
    const std::u16string caption = UtfConvert<char16_t>(action.caption);
    if (action.checked)
      model_.AddCheckItem(command_id, caption);
    else
      model_.AddItem(command_id, caption);
    ++command_id;
  }
}

const DisplayAction& VidiconDisplayMenuModel::ActionOf(int command_id) const {
  return actions_.at(static_cast<size_t>(command_id - kFirstCommandId));
}

bool VidiconDisplayMenuModel::IsCommandIdChecked(int command_id) const {
  return ActionOf(command_id).checked;
}

bool VidiconDisplayMenuModel::IsCommandIdEnabled(int command_id) const {
  return !ActionOf(command_id).disabled;
}

void VidiconDisplayMenuModel::ExecuteCommand(int command_id) {
  // A copy: opening a display may close the one this menu is of.
  const RunHandler run = run_;
  const DisplayAction action = ActionOf(command_id);
  run(action);
}
