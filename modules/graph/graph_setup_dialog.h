#pragma once

#include "aui/color.h"
#include "base/awaitable.h"

#include <optional>

class DialogService;

// What the graph setup dialog edits: the look of a line.
class GraphSetupDialog {
 public:
  scada::aui::Color color = scada::aui::ColorCode::Black;
  int line_weight_ = 1;
};

// Shows `setup` for editing and completes with what was chosen, or with nullopt
// when the dialog was cancelled. `dialog_service` is used only until the dialog
// shows. If the dialog's parent window is destroyed first, never completes (see
// aui/qt/dialog_util.h).
Awaitable<std::optional<GraphSetupDialog>> RunGraphSetupDialog(
    DialogService& dialog_service,
    GraphSetupDialog setup);
