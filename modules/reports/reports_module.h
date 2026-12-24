#pragma once

#include "base/any_executor.h"
#include "base/awaitable.h"
#include "base/cancelation.h"

#include <chrono>

template <class T>
class BasicCommandRegistry;

namespace scada {
class SessionService;
}

class LocalEvents;
class MainWindowRef;
class NodeRef;
class Profile;
struct SelectionCommandContext;
class UiCommandRegistry;
class WindowDefinition;

// What ReportsModule works with.
struct ReportsModuleContext {
  AnyExecutor executor_;
  const scada::SessionService& session_service_;
  LocalEvents& local_events_;
  const Profile& profile_;
  BasicCommandRegistry<SelectionCommandContext>& selection_commands_;
  UiCommandRegistry& ui_command_registry_;
  // How often a running report is asked whether it is ready.
  std::chrono::milliseconds run_poll_period_{1000};
};

// The commands of a selected scheduled report: *Show Results* opens what the
// Server has stored for it in a Summary, *Run Now* starts building the
// report's last finished period, follows the run and then opens the result.
class ReportsModule : private ReportsModuleContext {
 public:
  explicit ReportsModule(ReportsModuleContext&& context);

 private:
  Awaitable<void> RunReport(NodeRef report, MainWindowRef main_window);

  Cancelation cancelation_;
};

// The Summary window showing the results of the scheduled report `report`.
WindowDefinition MakeReportWindowDefinition(const NodeRef& report);
