#pragma once

#include "base/any_executor.h"
#include "main_window/status_bar/session_status_provider.h"

#include "controller/controller_factory.h"
#include "core/node_command_context.h"

#include <functional>
#include <memory>
#include <stack>

template <class T>
class BasicCommandRegistry;

class ActionManager;
class CreateTree;
class DefaultNodeCommandRegistry;
class EventDispatcher;
class Favourites;
class FileCache;
class FileManager;
class DisplaySelectionRegistry;
class FrameCaptureRegistry;
class LocalEvents;
class MainWindow;
class MainWindowManager;
class NodeEventProvider;
class NodeService;
class OpenedViewCommandRegistry;
class OpenedView;
class PortfolioManager;
class Profile;
class PrintService;
class ProgressHost;
class SelectionCommandRouter;
class SelectionPanelRegistry;
class SpeechService;
class TaskManager;
class TimedDataService;
class UiCommandRegistry;
struct GlobalCommandContext;
struct MainWindowContext;
struct SelectionCommandContext;

using LoginHandler = std::function<void()>;
// Ends the current session and offers the login dialog again. Separate from
// LoginHandler rather than a bool parameter on it: the two do opposite things
// to the session, and a caller that gets the flag wrong signs an operator out
// instead of in.
using SignOutHandler = std::function<void()>;
using QuitHandler = std::function<void()>;

struct MainWindowModuleContext {
  AnyExecutor executor_;
  Profile& profile_;
  QuitHandler quit_handler_;
  scada::services scada_services_;
  LoginHandler login_handler_;
  SignOutHandler sign_out_handler_;
  TaskManager& task_manager_;
  NodeEventProvider& node_event_provider_;
  TimedDataService& timed_data_service_;
  NodeService& node_service_;
  PrintService* print_service_;
  PortfolioManager& portfolio_manager_;
  LocalEvents& local_events_;
  FrameCaptureRegistry& frame_capture_registry_;
  DisplaySelectionRegistry& display_selection_registry_;
  Favourites& favourites_;
  FileCache& file_cache_;
  FileManager& file_manager_;
  SpeechService& speech_service_;
  NodeCommandHandler node_command_handler_;
  DefaultNodeCommandRegistry& default_node_commands_;
  ProgressHost& progress_host_;
  CreateTree& create_tree_;
  BasicCommandRegistry<GlobalCommandContext>& global_commands_;
  BasicCommandRegistry<SelectionCommandContext>& selection_commands_;
  UiCommandRegistry& ui_command_registry_;
  OpenedViewCommandRegistry& opened_view_commands_;
  // TODO: Keep either controller factory or controller registry.
  ControllerFactory controller_factory_;
  // Optional: the right dock's specialist panels. Null gives each main window
  // the Inspector alone.
  const SelectionPanelRegistry* selection_panel_registry_ = nullptr;
  // The servers besides the primary, for the status bar; null when none
  // (services/connection_manager.h).
  SessionStatusProvider::OtherServersProvider other_servers_;
};

class MainWindowModule : private MainWindowModuleContext {
 public:
  explicit MainWindowModule(MainWindowModuleContext&& context);
  ~MainWindowModule();

  MainWindowManager& main_window_manager() { return *main_window_manager_; }

 private:
  MainWindowContext MakeMainWindowContext(int window_id);

  std::unique_ptr<OpenedView> CreateOpenedView(MainWindow& main_window,
                                               WindowDefinition& window_def);

  void OnEvents(bool has_events);

  std::unique_ptr<MainWindowManager> main_window_manager_;
  std::unique_ptr<EventDispatcher> event_dispatcher_;
  std::shared_ptr<SelectionCommandRouter> selection_command_router_;

  std::stack<std::shared_ptr<void>> singletons_;
};
