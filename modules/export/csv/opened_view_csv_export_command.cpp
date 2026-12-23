#include "export/csv/opened_view_csv_export_command.h"

#include "base/check.h"
#include "export/csv/csv_export_command.h"
#include "net/net_executor_adapter.h"
#include "resources/common_resources.h"

OpenedViewCsvExportCommand::OpenedViewCsvExportCommand(
    OpenedViewCsvExportCommandContext&& context)
    : OpenedViewCsvExportCommandContext{std::move(context)} {}

OpenedViewCsvExportCommand::~OpenedViewCsvExportCommand() = default;

CommandHandler* OpenedViewCsvExportCommand::GetCommandHandler(
    unsigned command_id) {
  return command_id == ID_EXPORT_CSV && export_model_getter_() ? this : nullptr;
}

void OpenedViewCsvExportCommand::ExecuteCommand(unsigned command_id) {
  scada::base::Check(command_id == ID_EXPORT_CSV);
  if (auto* export_model = export_model_getter_()) {
    // The export checks the token itself, after each dialog. CoSpawn's own
    // cancelation overload would hold it alive for the whole export.
    CoSpawn(
        executor_,
        [executor = executor_, &dialog_service = dialog_service_,
         &profile = profile_, export_model, view_alive = cancelation_.ref(),
         window_title = window_title_getter_()]() mutable -> Awaitable<void> {
          if (view_alive.canceled())
            co_return;
          co_await RunCsvExport({.executor_ = executor,
                                 .dialog_service_ = dialog_service,
                                 .profile_ = profile,
                                 .export_model_ = *export_model,
                                 .window_title_ = std::move(window_title),
                                 .view_alive_ = view_alive});
          co_return;
        });
  }
}
