#include "modules/reports/reports_module.h"

#include "aui/translation.h"
#include "base/callback_awaitable.h"
#include "base/u16format.h"
#include "base/utf_convert.h"
#include "common/report_table.h"
#include "controller/action.h"
#include "controller/command_registry.h"
#include "controller/command_ui_registry.h"
#include "controller/selection_model.h"
#include "core/selection_command_context.h"
#include "events/local_event_util.h"
#include "events/local_events.h"
#include "main_window/main_window_interface.h"
#include "model/history_node_ids.h"
#include "model/node_id_util.h"
#include "modules/summary/summary_component.h"
#include "node_service/node_ref.h"
#include "node_service/node_util.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "scada/session_service.h"

#include <string>
#include <string_view>
#include <utility>

namespace {

bool IsReportSelected(const SelectionCommandContext& context) {
  return IsInstanceOf(context.selection.node(), scada::history::id::ReportType);
}

Awaitable<void> Delay(AnyExecutor executor, std::chrono::milliseconds delay) {
  co_await CallbackToAwaitable<>(executor, [executor, delay](auto done) {
    PostDelayedTask(executor, delay,
                    [done = std::move(done)]() mutable { done(); });
  });
}

// How the run of `report` goes, or an empty text if that cannot be read.
Awaitable<std::string> ReadRunStatus(NodeRef report) {
  const scada::StatusOr<scada::DataValue> value =
      co_await report
          .scada_node(
              scada::MakeNestedNodeId(report.node_id(), "LastRunStatus"))
          .read_value();
  if (!value.ok() || !scada::IsGood(value->status_code))
    co_return std::string{};
  co_return value->value.get_or(scada::String{});
}

// Whether `run_status` is the reason of a failure.
bool IsFailureReason(std::string_view run_status) {
  return !run_status.empty() && run_status != scada::kReportRunning &&
         run_status != scada::kReportSucceeded;
}

}  // namespace

WindowDefinition MakeReportWindowDefinition(const NodeRef& report) {
  WindowDefinition definition{kSummaryWindowInfo};
  definition.title = ToString16(report.display_name());
  definition.AddItem("Report").SetString("path",
                                         NodeIdToScadaString(report.node_id()));
  return definition;
}

ReportsModule::ReportsModule(ReportsModuleContext&& context)
    : ReportsModuleContext{std::move(context)} {
  ui_command_registry_.AddAction(Action{.command_id_ = ID_OPEN_REPORT_RESULTS,
                                        .category_ = CATEGORY_SPECIFIC,
                                        .title_ = Translate("Show Results")});
  ui_command_registry_.AddAction(Action{.command_id_ = ID_RUN_REPORT,
                                        .category_ = CATEGORY_SPECIFIC,
                                        .title_ = Translate("Run Now")});

  selection_commands_.AddCommand(
      {.command_id = ID_OPEN_REPORT_RESULTS,
       .execute_handler =
           [executor = executor_](const SelectionCommandContext& context) {
             CoSpawn(executor,
                     [main_window = context.main_window.GetRef(),
                      definition = MakeReportWindowDefinition(
                          context.selection.node())]() -> Awaitable<void> {
                       if (MainWindowInterface* window = main_window.get())
                         co_await window->OpenView(definition);
                     });
           },
       .available_handler = &IsReportSelected});

  selection_commands_.AddCommand(
      {.command_id = ID_RUN_REPORT,
       .execute_handler =
           [this](const SelectionCommandContext& context) {
             CoSpawn(executor_, cancelation_,
                     [this, report = context.selection.node(),
                      main_window = context.main_window.GetRef()] {
                       return RunReport(report, main_window);
                     });
           },
       .available_handler =
           [this](const SelectionCommandContext& context) {
             return session_service_.HasPermission(scada::Permission::kCall) &&
                    IsReportSelected(context);
           }});
}

Awaitable<void> ReportsModule::RunReport(NodeRef report,
                                         MainWindowRef main_window) {
  // Signing out destroys the module, and a report may take longer than that.
  const CancelationRef cancelation = cancelation_.ref();
  const std::u16string title = ToString16(report.display_name());
  const scada::Status started =
      co_await report.scada_node().call(scada::history::id::ReportType_Start);
  if (cancelation.canceled())
    co_return;
  const auto report_failure = [&](const std::string& reason) {
    local_events_.ReportEvent(
        LocalEvents::SEV_ERROR,
        u16format(L"{} - {}", title, UtfConvert<char16_t>(reason)));
  };

  std::string run_status;
  if (!started) {
    // The Server refuses a report with wrong settings by a bare Bad, and says
    // in the status what is wrong with them.
    if (started.code() == scada::StatusCode::Bad) {
      run_status = co_await ReadRunStatus(report);
      if (cancelation.canceled())
        co_return;
    }
    if (IsFailureReason(run_status))
      report_failure(run_status);
    else
      ReportRequestResult(title, started, local_events_, profile_);
    co_return;
  }

  for (int read_count = 0;; ++read_count) {
    run_status = co_await ReadRunStatus(report);
    if (cancelation.canceled())
      co_return;
    // The Server builds on, but the outcome read after a lost connection may be
    // that of an earlier run: a restart ends the one in progress.
    if (run_status.empty()) {
      local_events_.ReportEvent(
          LocalEvents::SEV_WARNING,
          Translate("The state of the report could not be read. Look for its "
                    "results later."));
      co_return;
    }
    if (run_status != scada::kReportRunning)
      break;

    // Said once, and not of a report that is ready in a moment.
    if (read_count == 1) {
      local_events_.ReportEvent(
          LocalEvents::SEV_INFO,
          Translate("The report is being built. Its results will open when it "
                    "is ready."));
    }
    co_await Delay(executor_, run_poll_period_);
    if (cancelation.canceled())
      co_return;
  }

  if (IsFailureReason(run_status)) {
    report_failure(run_status);
    co_return;
  }
  ReportRequestResult(title, scada::StatusCode::Good, local_events_, profile_);
  // The window can close while the report is built.
  if (MainWindowInterface* window = main_window.get())
    co_await window->OpenView(MakeReportWindowDefinition(report));
}
