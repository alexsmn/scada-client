#pragma once

#include "base/any_executor.h"
#include "base/cancelation.h"
#include "controller/command_handler.h"
#include "time_range/time_range_dialog.h"

#include <functional>

class DialogService;
class Profile;
class TimeModel;

using TimeModelGetter = std::function<TimeModel*()>;

// Asks the operator for a custom range: ShowTimeRangeDialog, or a test's stub.
using TimeRangeDialogRunner =
    std::function<Awaitable<scada::RelativeTimeRange>(DialogService&,
                                                      TimeRangeContext&&)>;

struct OpenedViewTimeRangeCommandContext {
  AnyExecutor executor_;
  DialogService& dialog_service_;
  Profile& profile_;
  TimeModelGetter time_model_getter_;
  // Asks for a custom range. Defaults to ShowTimeRangeDialog.
  TimeRangeDialogRunner show_dialog_;
};

// The period commands of one opened view. Lives as long as the view does, so
// its cancelation tells a pending dialog that the view has closed.
class OpenedViewTimeRangeCommand final
    : private OpenedViewTimeRangeCommandContext,
      public CommandHandler {
 public:
  explicit OpenedViewTimeRangeCommand(
      OpenedViewTimeRangeCommandContext&& context);
  ~OpenedViewTimeRangeCommand();

  // CommandHandler
  virtual CommandHandler* GetCommandHandler(unsigned command_id) override;
  virtual void ExecuteCommand(unsigned command_id) override;
  virtual bool IsCommandChecked(unsigned command_id) const override;

 private:
  // Expires with the view.
  Cancelation cancelation_;
};
