#include "modules/reports/reports_module.h"

#include "aui/translation.h"
#include "base/awaitable.h"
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

#include <utility>

namespace {

bool IsReportSelected(const SelectionCommandContext& context) {
  return IsInstanceOf(context.selection.node(), scada::history::id::ReportType);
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
             CoSpawn(executor_,
                     [main_window = context.main_window.GetRef(),
                      &local_events = local_events_, &profile = profile_,
                      report = context.selection.node()]() -> Awaitable<void> {
                       const scada::Status status =
                           co_await report.scada_node().call(
                               scada::history::id::ReportType_Start);
                       // The answer comes with the finished report, which over
                       // a month of many objects outlasts a request. The server
                       // builds on.
                       if (status.code() == scada::StatusCode::Bad_Timeout) {
                         local_events.ReportEvent(
                             LocalEvents::SEV_INFO,
                             Translate("The report is still being built. Open "
                                       "its results later."));
                         co_return;
                       }
                       ReportRequestResult(ToString16(report.display_name()),
                                           status, local_events, profile);
                       // The window can close while the report is built.
                       MainWindowInterface* window = main_window.get();
                       if (status && window) {
                         co_await window->OpenView(
                             MakeReportWindowDefinition(report));
                       }
                     });
           },
       .available_handler =
           [this](const SelectionCommandContext& context) {
             return session_service_.HasPermission(scada::Permission::kCall) &&
                    IsReportSelected(context);
           }});
}
