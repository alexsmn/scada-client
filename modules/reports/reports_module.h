#pragma once

#include "base/any_executor.h"

template <class T>
class BasicCommandRegistry;

namespace scada {
class SessionService;
}

class LocalEvents;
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
};

// The commands of a selected scheduled report: *Show Results* opens what the
// Server has stored for it in a Summary, *Run Now* builds the report's last
// finished period first.
class ReportsModule : private ReportsModuleContext {
 public:
  explicit ReportsModule(ReportsModuleContext&& context);
};

// The Summary window showing the results of the scheduled report `report`.
WindowDefinition MakeReportWindowDefinition(const NodeRef& report);
