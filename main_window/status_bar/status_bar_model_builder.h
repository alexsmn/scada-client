#pragma once

#include "base/any_executor.h"
#include "main_window/status_bar/session_status_provider.h"

#include <memory>

namespace scada::aui {
class StatusBarModel;
}

namespace scada {
class SessionService;
}

class DisplaySelectionRegistry;
class FrameCaptureRegistry;
class LocalEvents;
class NodeEventProvider;
class NodeService;
class Profile;
class StatusProvider;

struct StatusBarModelBuilder {
  std::shared_ptr<scada::aui::StatusBarModel> Build();

  AnyExecutor executor_;
  scada::SessionService& session_service_;
  NodeEventProvider& node_event_provider_;
  LocalEvents& local_events_;
  NodeService& node_service_;
  Profile& profile_;
  FrameCaptureRegistry& frame_capture_registry_;
  DisplaySelectionRegistry& display_selection_registry_;
  // The servers besides the primary, for the connection cell; null when none.
  SessionStatusProvider::OtherServersProvider other_servers_;
};