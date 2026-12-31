#pragma once

#include "base/any_executor.h"
#include "base/boost_log.h"
#include "base/lifetime.h"

#include "app/client_application_modules.h"
#include "base/async_completion.h"
#include "base/awaitable.h"
#include "configuration/configuration_module.h"
#include "core/default_node_command_registry.h"
#include "scada/co_result.h"
#include "scada/data_services_factory.h"
#include "scada/node_id.h"
#include "scada/service_context.h"
#include "scada/services.h"
#include "scada/session_service.h"
#include "scada/status.h"
#include "scada/string.h"
#include "services/display_selection_registry.h"
#include "services/frame_capture_registry.h"
#include "timed_data/timed_data_service.h"

#include <boost/json.hpp>

#include <boost/signals2/connection.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <stack>
#include <stdexcept>
#include <vector>

// Runs a LIFO list of teardown callbacks when destroyed. Used by
// `ClientApplication` so each module's shutdown can be registered next
// to its construction site instead of being manually ordered in the
// destructor.
class ServerKindSessionService;

class ShutdownStack {
 public:
  ~ShutdownStack() {
    while (!actions_.empty()) {
      actions_.top()();
      actions_.pop();
    }
  }
  void Push(std::function<void()> action) { actions_.push(std::move(action)); }

  // How many actions are pushed: a mark `UnwindTo` can return to.
  size_t size() const { return actions_.size(); }

  // Runs, LIFO, every action pushed after the stack held `mark` of them, and
  // leaves the rest for the destructor.
  void UnwindTo(size_t mark) {
    while (actions_.size() > mark) {
      actions_.top()();
      actions_.pop();
    }
  }

 private:
  std::stack<std::function<void()>> actions_;
};

namespace transport {
class TransportFactory;
}

class ActionManager;
class AppNapSuppressor;
class BlinkerManager;
class ConnectionStateReporter;
class ControllerRegistry;
class CoreModule;
class CreateTree;
class DialogService;
class EventModule;
class NodeEventProvider;
class Favourites;
class LocalEvents;
class AdministrationModule;
class FavoritesModule;
class FileSystemComponent;
class MainWindowManager;
class MainWindowModule;
class ConnectionManager;
class MasterDataServices;
class RoutingDataServices;
struct ConnectionDefinition;
class NodeService;
class NodeServiceProgressTracker;
class OpenedViewCommandRegistry;
class SelectionPanelRegistry;
class PortfolioModule;
class Profile;
class PrintModule;
class PropertyService;
class TaskManager;
class Speech;
class UiCommandRegistry;
struct GlobalCommandContext;
class WriteService;

class ClientOtelLogExport;

namespace scada::metrics {
class OpenTelemetryMetrics;
}

namespace scada {
class ConnectionNamespaceTable;
}

struct ClientApplicationContext {
  const AnyExecutor executor_;

  // TODO: Remove the `DataServicesContext` parameter.
  //
  // `allow_auto_login` is true only for the sign-in at application start; a
  // Connect after a Disconnect passes false so a stored automatic login does
  // not sign the previous operator back in (backlog 934).
  const std::function<Awaitable<std::optional<DataServices>>(
      DataServicesContext&& services_context,
      bool allow_auto_login)>
      login_handler_;

  NodeServiceTreeFactory node_service_tree_factory_;

  // The servers to connect to besides the one signed in to, read after each
  // sign-in (docs/product/qt-client-multi-server.md); null or empty connects
  // none. `connection_security_` gives each its security; null signs in with
  // the definition's mode and no certificate.
  std::function<std::vector<ConnectionDefinition>()> read_connections_;
  // Saves the list the Connections dialog edited; null hides the dialog.
  std::function<void(const std::vector<ConnectionDefinition>&)>
      write_connections_;
  std::function<scada::SessionSecuritySettings(const ConnectionDefinition&)>
      connection_security_;

  // Optional override for testing/screenshots. If set, used instead of
  // creating a real TimedDataService from NodeService + HistoryService.
  std::unique_ptr<TimedDataService> timed_data_service_override_;

  // Optional override for testing/screenshots. If set, used instead of
  // creating a real NodeService from browse/attribute services.
  std::shared_ptr<NodeService> node_service_override_;

  DefaultNodeCommandRegistry default_node_commands_;

  ClientApplicationModuleConfigurator module_configurator_ =
      MakeDefaultClientApplicationModules();

  // Optional override for testing. Asks the operator what to do when the
  // profile cannot be saved to the server as the session ends. Null uses the
  // first main window's dialog host, or an unparented one once the last main
  // window has closed -- which is the usual state on quit.
  DialogService* session_end_dialog_service_ = nullptr;
};

class ClientApplication : private ClientApplicationContext {
 public:
  explicit ClientApplication(ClientApplicationContext&& context);
  ~ClientApplication();

  ClientApplication(const ClientApplication&) = delete;
  ClientApplication& operator=(const ClientApplication&) = delete;

  TimedDataService& timed_data_service() SCADA_LIFETIME_BOUND {
    return *timed_data_service_;
  }
  NodeService& node_service() SCADA_LIFETIME_BOUND { return *node_service_; }
  // The live event source, for surfaces that show the actionable backlog
  // outside a view (e.g. the display frame's Recent-events strip).
  NodeEventProvider& node_event_provider() SCADA_LIFETIME_BOUND;
  // The saved-window store behind the Favorites pane. Exposed so the
  // screenshot generator can seed it: the pane renders whatever the profile
  // holds, and with an empty profile it captures an empty panel.
  Favourites& favourites() SCADA_LIFETIME_BOUND;
  // Client-side events (connection established/lost, and the like). Exposed
  // for the same reason as favourites(): nothing reports one in an offline
  // fixture, so the journal's «Local Event» rows — the ones the manual's
  // event-journal pages are built around — never appear unless seeded.
  LocalEvents& local_events() SCADA_LIFETIME_BOUND;
  ControllerRegistry& controller_registry() SCADA_LIFETIME_BOUND {
    return *controller_registry_;
  }
  Profile& profile() SCADA_LIFETIME_BOUND { return *profile_; }
  MainWindowManager& main_window_manager() SCADA_LIFETIME_BOUND;
  bool HasSelectionCommandForTesting(unsigned command_id) const;
  // The signed-in session as every surface sees it (its `IsScada()` decided
  // from the server's NamespaceArray), for the e2e hooks' reports; null when
  // no session was built.
  const scada::SessionService* SessionForTesting() const;
  bool HasGlobalCommandForTesting(unsigned command_id) const;
  // Runs a registered global command's execute handler, as the main menu
  // would. Returns false when no such command is registered.
  bool ExecuteGlobalCommandForTesting(unsigned command_id,
                                      const GlobalCommandContext& context);

  // Saves the current profile to the logged-in server user, or to
  // `target_user_id` when provided.
  //
  // The Qt document is wrapped into the envelope last read from the server, so
  // the sections this client does not own -- the web client's, above all --
  // survive. See `profile/profile_envelope.h`.
  [[nodiscard]] scada::CoStatus SaveProfileToServer(
      scada::NodeId target_user_id = {});

  // Signs in, loads the profile and opens the main window. False when the
  // operator closed the login dialog, after which there is nothing to run.
  [[nodiscard]] Awaitable<bool> Start();
  // Enter the main loop.
  [[nodiscard]] Awaitable<void> Run();
  [[nodiscard]] Awaitable<void> Quit();

 private:
  struct PostLoginContext;

  // Awaitable because the profile is read from the server before anything is
  // built on it: `CreateMainWindow` at the end of this phase lays out whatever
  // the profile holds, so a read landing after it would be a read landing too
  // late.
  [[nodiscard]] Awaitable<void> PostLoginAsync();

  // Connects the servers `read_connections_` lists besides the primary, in
  // the background; their roots and nodes appear as they sign in.
  void StartOtherConnections();

  // The ConnectionManager, made on first use and kept for the client's life.
  ConnectionManager& EnsureConnectionManager();

  // The lookups a stored reference naming its server ("svu=") is read and
  // written with (scada::NodeIdLookups): a server URI's index for a namespace,
  // reserving a connection id for a server no definition names, and the
  // server URI of a non-primary index.
  std::optional<scada::NamespaceIndex> IndexForServerUri(
      std::string_view server_uri,
      std::string_view uri);
  std::optional<std::string> ServerUriForIndex(
      scada::NamespaceIndex index) const;

  // Adds Settings → Connections... for this session's main window.
  void RegisterConnectionsCommand();

  // Shows the Connections dialog and, when it is accepted, saves the list and
  // connects to what it names.
  Awaitable<void> EditConnectionsAsync();

  // Creates `profile_` and fills it from exactly ONE source: the server's copy
  // when it carries a Qt section; a fresh default when the server answers for
  // the account but holds no Qt section yet (keeping only this machine's window
  // placement from the local file, backlog 957); otherwise -- anonymous, or a
  // server that cannot tell -- the local file.
  //
  // One source and not two on purpose: `Profile::Load` overlays rather than
  // replaces, so calling it twice accumulates pages and windows instead of
  // superseding them.
  //
  // `context` carries the LoadProfile phase's traceparent, so the server
  // calls it makes nest under that phase.
  [[nodiscard]] Awaitable<void> LoadProfileAsync(scada::ServiceContext context);

  // What the server answered for the signed-in account's profile.
  struct ServerProfileRead {
    // The stored profile envelope, or null when there is none.
    boost::json::value document;
    // True when the server answered for this account at all, with a profile
    // or with an empty one. False for an anonymous session or a server that
    // cannot tell, where the local file is all the profile there is.
    bool account_backed = false;
    // The signed-in account when the server cannot hold its profile (a 2.5.7
    // Server, backlog 1014); null otherwise, and always null for anonymous.
    scada::NodeId local_account;
  };

  // The profile stored on the server for the signed-in user. Never throws: a
  // server that cannot answer means the local file, not a failed startup.
  [[nodiscard]] Awaitable<ServerProfileRead> ReadServerProfileAsync(
      scada::ServiceContext context);

  // The profile JSON as `UserType_GetProfile` answers it, recording the
  // revision it reports in `profile_revision_`. Null when the server has no
  // such method or the call fails, so the caller can fall back.
  [[nodiscard]] Awaitable<std::optional<scada::String>> CallGetProfileAsync(
      const scada::services& services,
      const scada::NodeId& user_id,
      scada::ServiceContext context);

  // The profile JSON from the user node's `ProfileJson`/`ProfileRevision`
  // properties -- where a server predating `GetProfile` kept it. Null when the
  // read fails.
  [[nodiscard]] Awaitable<std::optional<scada::String>>
  ReadLegacyProfilePropertiesAsync(const scada::services& services,
                                   const scada::NodeId& user_id,
                                   scada::ServiceContext context);

  // Writes the profile to the server, reporting a failure rather than
  // swallowing it. Called from `QuitAsync` and `SignOutAsync` -- see the note
  // in `QuitAsync` for why not from the destructor. A failure is put to the
  // operator in a modal box that offers another attempt, since nothing can
  // retry once the session is gone (backlog 924).
  [[nodiscard]] Awaitable<void> SaveProfileToServerOnQuitAsync();

  // The dialog host for `SaveProfileToServerOnQuitAsync`'s question.
  DialogService& GetSessionEndDialogService();
  void CreateNodeService(const PostLoginContext& ctx);
  void CreateEventAndDataServices(const PostLoginContext& ctx);
  void CreateUserServices(const PostLoginContext& ctx);
  void CreateFeatureComponents(const PostLoginContext& ctx);
  void RunModuleConfigurator(const PostLoginContext& ctx);
  void CreateMainWindow(const PostLoginContext& ctx);

  ClientApplicationModuleContext BuildModuleContext(
      const PostLoginContext& ctx);

  Awaitable<bool> StartAsync();
  Awaitable<void> Login();
  // False when the operator closed the dialog; the session stays as it was.
  [[nodiscard]] Awaitable<bool> LoginAsync(bool allow_auto_login);

  // End the current session and offer the login dialog again. Cancelling that
  // dialog leaves the client connected to nothing rather than quitting: a
  // dropped session is a state the client already handles, and `ID_LOGIN`
  // becomes enabled so the operator can come back. A sign-in that does go
  // through rebuilds the session around the new account's profile.
  Awaitable<void> SignOut();
  Awaitable<void> SignOutAsync();

  // Puts every main window's staged edits (the Properties form's) to the
  // operator, window by window (MainWindowInterface::ResolvePendingChanges).
  // True when nothing is staged any more; false on a Cancel, after which
  // nothing may be torn down. Sign-out runs it first (backlog 1077).
  Awaitable<bool> ResolvePendingChangesInAllWindowsAsync();

  // Tears down everything `PostLoginAsync` built and runs it again, so the
  // account now signed in gets its own profile -- pages, alarm tone, control
  // confirmation, severity threshold -- and every later save goes to it with
  // that profile rather than the previous operator's (backlog 887).
  [[nodiscard]] Awaitable<void> RebuildSessionAsync();

  // The teardown half of `RebuildSessionAsync`. Destroys the post-login
  // objects in the order `~ClientApplication` does, then gives every registry
  // the post-login modules fill a fresh instance, so the rebuild registers
  // each command and window type exactly once.
  void TearDownSession();

  // True when the session now signed in belongs to a different account from
  // the one the profile was loaded for.
  bool SignedInAccountChanged() const;
  Awaitable<void> RunAsync();
  Awaitable<void> QuitAsync();

  void OnLoginCompleted(const DataServices& services);

  // The Client's own messages («Отмена выбора: …», a lost connection, a
  // refused write). **The workstation's, not the session's**: a sign-out
  // rebuilds every post-login module, and a message the outgoing operator
  // left unacknowledged must still be in the events panel, the journal and
  // the alarm count when the next operator signs in -- whichever account that
  // is (backlog 1072, docs/client/design.md "Client messages"). Declared first
  // so it outlives everything that reports into it. Held by pointer so this
  // header need not include local_events.h, whose `#undef ReportEvent` would
  // break ATL's atlbase.h in every file that includes both (main.cpp).
  std::unique_ptr<LocalEvents> local_events_;

  // The OTLP log pipeline, when `--otlp-endpoint` is given: every Boost.Log
  // record at info or above also goes to the collector. Null otherwise.
  // Declared early so it is torn down late, and records logged during
  // shutdown still leave the process.
  std::unique_ptr<ClientOtelLogExport> otel_log_export_;

  std::unique_ptr<CoreModule> core_module_;

  std::shared_ptr<BoostLogger> logger_;
  std::unique_ptr<scada::metrics::OpenTelemetryMetrics> metrics_runtime_;

  std::shared_ptr<transport::TransportFactory> transport_factory_;

  std::unique_ptr<ControllerRegistry> controller_registry_;
  std::unique_ptr<UiCommandRegistry> ui_command_registry_;
  std::unique_ptr<OpenedViewCommandRegistry> opened_view_command_registry_;
  // The right dock's specialist panels, contributed by their modules.
  // Registered once, in the constructor: which panels exist does not depend on
  // the session, and every main window of every login builds from it.
  std::unique_ptr<SelectionPanelRegistry> selection_panel_registry_;

  std::shared_ptr<MasterDataServices> master_data_services_;

  // The client's namespace index space, shared by every server connection,
  // and the services that route each request to the connection owning its
  // node. Today the only connection is the primary, `master_data_services_`,
  // so every request reaches it unchanged
  // (docs/product/qt-client-multi-server.md, phase 2).
  std::shared_ptr<scada::ConnectionNamespaceTable> namespace_table_;
  std::shared_ptr<RoutingDataServices> routing_data_services_;
  // The connections besides the primary, made at the first sign-in and kept
  // for the client's life, so each server keeps its connection id (and its
  // nodes their local indexes) across sign-outs. Declared after the router,
  // which it unregisters from as it is destroyed.
  std::unique_ptr<ConnectionManager> connection_manager_;
  // The Settings menu item is the application's; the command, each session's.
  bool connections_menu_item_added_ = false;
  // Retries the node service's parked fetches as other servers connect.
  boost::signals2::scoped_connection other_servers_changed_;

  // The signed-in session, wrapped so that `IsScada()` answers whether the
  // server is ours. Set at login, decided at the top of PostLoginAsync, before
  // any view is created; see services/server_kind.h.
  std::shared_ptr<ServerKindSessionService> server_kind_session_;

  std::unique_ptr<Profile> profile_;

  std::shared_ptr<NodeService> node_service_;

  std::unique_ptr<EventModule> event_module_;
  std::unique_ptr<TimedDataService> timed_data_service_;

  std::shared_ptr<TaskManager> task_manager_;
  std::unique_ptr<PortfolioModule> portfolio_module_;
  std::unique_ptr<FavoritesModule> favorites_module_;
  std::unique_ptr<AdministrationModule> administration_module_;
  std::unique_ptr<PrintModule> print_module_;
  std::unique_ptr<Speech> speech_;
  std::unique_ptr<BlinkerManager> blinker_manager_;
  // Which devices this session has armed for frame capture. Plain member, not
  // a unique_ptr: it is pure state with no dependencies, and it must outlive
  // both the controllers that arm and the status strip that reports.
  FrameCaptureRegistry frame_capture_registry_;
  DisplaySelectionRegistry display_selection_registry_;

  std::unique_ptr<CreateTree> create_tree_;
  std::unique_ptr<PropertyService> property_service_;

  std::unique_ptr<WriteService> write_service_;

  std::unique_ptr<ConnectionStateReporter> connection_state_reporter_;

  // Keeps macOS App Nap from coalescing the Qt event loop that dispatches every
  // completion handler (services/app_nap_suppressor.h). Held for the logged-in
  // lifetime; a no-op on other platforms.
  std::unique_ptr<AppNapSuppressor> app_nap_suppressor_;

  std::unique_ptr<MainWindowModule> main_window_module_;

  // Created on demand by `GetSessionEndDialogService` when no main window is
  // left to own a message box.
  std::unique_ptr<DialogService> unparented_dialog_service_;

  std::unique_ptr<NodeServiceProgressTracker> node_service_progress_tracker_;

  std::unique_ptr<FileSystemComponent> filesystem_component_;

  std::stack<std::shared_ptr<void>> singletons_;

  // `shutdown_stack_`'s size when `PostLoginAsync` began: everything above it
  // belongs to the session and is unwound by `TearDownSession`.
  size_t post_login_mark_ = 0;
  // `default_node_commands_` as the caller handed it in, before any post-login
  // module added a handler; `TearDownSession` restores it.
  DefaultNodeCommandRegistry default_node_commands_before_login_;
  // The account `profile_` was loaded for; null when anonymous or unknown.
  scada::NodeId profile_user_id_;
  // Set when a sign-out's login dialog was cancelled: the outgoing operator's
  // session is still built, so the next sign-in must rebuild it whoever it is.
  bool session_rebuild_pending_ = false;

  bool profile_loaded_ = false;
  scada::UInt64 profile_revision_ = 0;

  // The envelope last read from the server, so a save can put the Qt section
  // back into it without disturbing the web client's. Null when nothing was
  // read -- `profile_envelope::Wrap` takes that to mean "there was none" and
  // builds a fresh envelope.
  boost::json::value server_profile_envelope_;

  // Sets on `Quit` and never resets. Allows multiple `Quit` calls.
  bool quitting_ = false;
  scada::base::AsyncCompletion quit_completion_;

  // Must be the last member so it is destroyed first, running registered
  // teardown callbacks before the other members are torn down.
  ShutdownStack shutdown_stack_;
};
