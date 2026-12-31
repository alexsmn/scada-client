#pragma once

#include "aui/models/simple_menu_model.h"
#include "base/lifetime.h"
#include "display_view/display_runtime.h"

#include <functional>
#include <string>
#include <vector>

// The items a Vidicon display has for the shape under the pointer, as the
// `merge_menu` of ControllerDelegate::ShowPopupMenu. Their captions are the
// display's own words, in whatever language it was drawn.
class VidiconDisplayMenuModel : private scada::aui::SimpleMenuModel::Delegate {
 public:
  // Does what the chosen item says.
  using RunHandler = std::function<void(const DisplayAction& action)>;

  VidiconDisplayMenuModel(std::vector<DisplayAction> actions, RunHandler run);

  VidiconDisplayMenuModel(const VidiconDisplayMenuModel&) = delete;
  VidiconDisplayMenuModel& operator=(const VidiconDisplayMenuModel&) = delete;

  scada::aui::MenuModel& model() SCADA_LIFETIME_BOUND { return model_; }

 private:
  // scada::aui::SimpleMenuModel::Delegate
  bool IsCommandIdChecked(int command_id) const override;
  bool IsCommandIdEnabled(int command_id) const override;
  void ExecuteCommand(int command_id) override;

  const DisplayAction& ActionOf(int command_id) const SCADA_LIFETIME_BOUND;

  const std::vector<DisplayAction> actions_;
  const RunHandler run_;
  scada::aui::SimpleMenuModel model_{this};
};
