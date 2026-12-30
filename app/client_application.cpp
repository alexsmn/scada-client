#include "app/client_application.h"

#include "administration/administration_module.h"
#include "aui/dialog_service.h"
#include "aui/prompt_dialog.h"
#include "aui/qt/dialog_service_impl_qt.h"
#include "aui/translation.h"
#include "base/any_executor.h"
#include "base/blinker.h"
#include "base/boost_log.h"
#include "base/program_options.h"
#include "base/u16format.h"
#include "common/audit.h"
#include "common/master_data_services.h"
#include "common/routing_data_services.h"
#include "configuration/tree/node_service_tree_impl.h"
#include "controller/command_registry.h"
#include "controller/command_ui_registry.h"
#include "controller/controller_factory_impl.h"
#include "controller/controller_registry.h"
#include "controller/qt/selection_panel_registry.h"
#include "core/core_module.h"
#include "core/global_command_context.h"
#include "device_diagnostics/qt/device_diagnostics_selection_panel.h"
#include "events/event_module.h"
#include "events/local_events.h"
#include "export/configuration/export_configuration_module.h"
#include "export/csv/csv_export_module.h"
#include "export/excel/excel_export_module.h"
#include "faceplate/qt/faceplate_selection_panel.h"
#include "favorites/favorites_module.h"
#include "filesystem/filesystem_component.h"
#include "main_window/main_window.h"
#include "main_window/main_window_manager.h"
#include "main_window/main_window_module.h"
#include "main_window/main_window_util.h"
#include "main_window/opened_view/opened_view_command_registry.h"
#include "metrics/otel_log_sink.h"
#include "metrics/otel_logs.h"
#include "metrics/otel_metrics.h"
#include "metrics/tracer.h"
#include "metrics/tracing.h"
#include "model/namespace_uris.h"
#include "model/node_id_util.h"
#include "model/security_node_ids.h"
#include "modules/limits/limits_module.h"
#include "modules/login/connections_dialog.h"
#include "modules/node_service_progress_tracker/node_service_progress_tracker.h"
#include "modules/write/write_module.h"
#include "modules/write/write_service_impl.h"
#include "node_service/node_service.h"
#include "node_service/node_service_factory.h"
#include "portfolio/portfolio_module.h"
#include "print/service/print_module.h"
#include "profile/profile.h"
#include "profile/profile_envelope.h"
#include "project.h"
#include "properties/property_service.h"
#include "remote/remote_services.h"
#include "resources/common_resources.h"
#include "scada/co_result.h"
#include "scada/service_context.h"
#include "services/alias_resolver_factory.h"
#include "services/app_nap_suppressor.h"
#include "services/connection_manager.h"
#include "services/connection_state_reporter.h"
#include "services/create_tree.h"
#include "services/legacy_event_severity.h"
#include "services/server_compatibility.h"
#include "services/server_kind.h"
#include "services/speech_service_impl.h"
#include "services/task_manager_impl.h"
#include "services/tracing_data_services.h"
#include "timed_data/timed_data_service_factory.h"
#include "transmission_rules/qt/transmission_rule_selection_panel.h"
#include "user_access/qt/user_access_selection_panel.h"

#include <QPointer>
#include <boost/json.hpp>

#include <transport/transport_factory_impl.h>

// Windows.h #defines ReportEvent to ReportEventA/W. Undo it.
#ifdef ReportEvent
#undef ReportEvent
#endif

using namespace std::chrono_literals;

namespace {

scada::ServiceLogParams ReadServiceLogParamsFromCommandLine() {
  return {.log_read = client::HasOption("log-service-read"),
          .log_browse = client::HasOption("log-service-browse"),
          .log_history = client::HasOption("log-service-history"),
          .log_event = client::HasOption("log-service-event"),
          .log_model_change_event =
              client::HasOption("log-service-model-change-event"),
          .log_node_semantics_change_event =
              client::HasOption("log-service-node-semantics-change-event")};
}

// OTLP/gRPC collector all three signals are exported to, from
// `--otlp-endpoint=<host:port>`: metrics, traces (CoreModule) and logs
// (ClientOtelLogExport). Empty (the default) means no export: an empty
// endpoint makes the OTLP gRPC metric exporter log "empty endpoint" and hand
// back a null channel, and the trace and log pipelines are not built at all,
// so nothing leaves the process. Point it at a local viewer
// (otel-desktop-viewer, an OTel Collector, Jaeger) to see client telemetry.
std::string ReadOtlpEndpointFromCommandLine() {
  return client::GetOptionValue("otlp-endpoint");
}

// Metric export period, from `--otlp-export-interval-ms`. The default suits a
// long-running desktop session, but it outlives short-lived runs entirely — an
// E2E case lasts well under a minute, so without shortening this the client
// exits before its first export and reports nothing. Malformed values fall
// back to the default rather than failing startup: telemetry cadence must
// never keep the client from running.
std::chrono::milliseconds ReadOtlpExportIntervalFromCommandLine() {
  constexpr std::chrono::milliseconds kDefaultInterval = 1min;
  const std::string value = client::GetOptionValue("otlp-export-interval-ms");
  if (value.empty())
    return kDefaultInterval;
  try {
    const long long parsed = std::stoll(value);
    if (parsed <= 0)
      return kDefaultInterval;
    return std::chrono::milliseconds{parsed};
  } catch (const std::exception&) {
    return kDefaultInterval;
  }
}

// The OTel `service.name` the client's metrics, traces and logs share.
constexpr char kOtelServiceName[] = "scada-client";

}  // namespace

// Owns the client's OTLP log pipeline: the OpenTelemetry logger provider plus
// the Boost.Log bridge sink on the global logging core — the client's copy of
// the server framework's ServerOtelLogExport (base/server.cpp). Declaration
// order matters: the sink must detach from the core before the provider
// flushes and shuts down. The floor is info, as the server's `log.otlp`
// default is: debug records stay in the local log files.
class ClientOtelLogExport {
 public:
  explicit ClientOtelLogExport(std::string endpoint)
      : runtime_{scada::metrics::OpenTelemetryLogsOptions{
            .service_name = kOtelServiceName,
            .endpoint = std::move(endpoint)}},
        sink_{runtime_.logger(), BoostLogSeverity::info} {}

 private:
  scada::metrics::OpenTelemetryLogs runtime_;
  scada::metrics::ScopedOtelLogSink sink_;
};

REGISTER_DATA_SERVICES("Scada",
                       u"Telecontrol",
                       CreateRemoteServices,
                       "localhost");

#if CLIENT_HAS_VIDICON_SERVICES
extern bool CreateVidiconServices(const DataServicesContext& context,
                                  DataServices& services);

REGISTER_DATA_SERVICES("Vidicon",
                       u"Vidicon",
                       CreateVidiconServices,
                       "localhost");
#endif

// Locals shared across the PostLogin() phase helpers.
struct ClientApplication::PostLoginContext {
  scada::services audited_scada_services;
  scada::client scada_client;
  std::shared_ptr<scada::HistoryService> coroutine_history_service;
  ClientAliases aliases;
};

ClientApplication::ClientApplication(ClientApplicationContext&& context)
    : ClientApplicationContext{std::move(context)},
      metrics_runtime_{std::make_unique<scada::metrics::OpenTelemetryMetrics>(
          scada::metrics::OpenTelemetryMetricsOptions{
              .service_name = kOtelServiceName,
              .export_interval = ReadOtlpExportIntervalFromCommandLine(),
              .endpoint = ReadOtlpEndpointFromCommandLine()})},
      controller_registry_{std::make_unique<ControllerRegistry>()},
      ui_command_registry_{std::make_unique<UiCommandRegistry>()},
      opened_view_command_registry_{
          std::make_unique<OpenedViewCommandRegistry>()},
      selection_panel_registry_{std::make_unique<SelectionPanelRegistry>()},
      local_events_{std::make_unique<LocalEvents>()},
      master_data_services_{std::make_shared<MasterDataServices>(executor_)},
      namespace_table_{std::make_shared<scada::ConnectionNamespaceTable>(
          scada::model::GetCanonicalNamespaceUris())},
      routing_data_services_{
          std::make_shared<RoutingDataServices>(executor_, namespace_table_)},
      quit_completion_{executor_} {
  logger_ = std::make_shared<BoostLogger>(LOG_NAME("client"));
  routing_data_services_->AddConnection(scada::kPrimaryConnection,
                                        master_data_services_->as_services());

  // Registration order is the order of the sections below the Inspector's
  // card. The faceplate comes first: it is the selected object itself.
  RegisterFaceplateSelectionPanel(*selection_panel_registry_);
  RegisterDeviceDiagnosticsSelectionPanel(*selection_panel_registry_);
  RegisterUserAccessSelectionPanel(*selection_panel_registry_);
  RegisterTransmissionRuleSelectionPanel(*selection_panel_registry_);

  transport_factory_ = transport::CreateTransportFactory();

  const std::string otlp_endpoint = ReadOtlpEndpointFromCommandLine();
  if (!otlp_endpoint.empty())
    otel_log_export_ = std::make_unique<ClientOtelLogExport>(otlp_endpoint);

  core_module_ = std::make_unique<CoreModule>(
      executor_, CoreTraceExportOptions{.service_name = kOtelServiceName,
                                        .endpoint = otlp_endpoint});

  shutdown_stack_.Push([this] { transport_factory_.reset(); });
  shutdown_stack_.Push([this] { core_module_.reset(); });
  shutdown_stack_.Push([this] { master_data_services_ = nullptr; });
}

ClientApplication::~ClientApplication() {
  // Save profile before shutdown_stack_ runs teardown callbacks (which
  // include resetting profile_ itself).
  if (profile_ && profile_loaded_) {
    profile_->Save();
  }
  // shutdown_stack_ is the last declared member: its destructor runs
  // registered teardown callbacks LIFO, then the remaining members
  // auto-destroy in reverse declaration order.
}

MainWindowManager& ClientApplication::main_window_manager() {
  return main_window_module_->main_window_manager();
}

NodeEventProvider& ClientApplication::node_event_provider() {
  return event_module_->node_event_provider();
}

Favourites& ClientApplication::favourites() {
  return favorites_module_->favourites();
}

LocalEvents& ClientApplication::local_events() {
  return *local_events_;
}

bool ClientApplication::HasSelectionCommandForTesting(
    unsigned command_id) const {
  return core_module_ &&
         core_module_->selection_commands().FindCommand(command_id) != nullptr;
}

const scada::SessionService* ClientApplication::SessionForTesting() const {
  return server_kind_session_.get();
}

bool ClientApplication::HasGlobalCommandForTesting(unsigned command_id) const {
  return core_module_ &&
         core_module_->global_commands().FindCommand(command_id) != nullptr;
}

bool ClientApplication::ExecuteGlobalCommandForTesting(
    unsigned command_id,
    const GlobalCommandContext& context) {
  if (!core_module_)
    return false;
  const auto* command = core_module_->global_commands().FindCommand(command_id);
  if (!command || !command->execute_handler)
    return false;
  command->execute_handler(context);
  return true;
}

namespace {

// The nested property nodes a server from before `GetProfile` kept the profile
// in, and which the web client still reads and writes under the same names.
constexpr std::string_view kProfileJsonProperty = "ProfileJson";
constexpr std::string_view kProfileRevisionProperty = "ProfileRevision";

// Copies where this machine's main windows stood -- position, size and
// maximized state -- and nothing else. The local file is one per OS user, so
// whatever else it holds belongs to whoever last signed in here (backlog 957);
// only the placement is a fact about this computer rather than about them.
// Each window's page and pane mode are left unset, since they name pages of a
// profile the account does not have.
void AdoptWindowPlacement(const Profile& local, Profile& profile) {
  for (const auto& [id, local_def] : local.main_windows) {
    MainWindowDef& def = profile.main_windows[id];
    def.id = local_def.id;
    def.bounds = local_def.bounds;
    def.state = local_def.state;
  }
}

}  // namespace

Awaitable<void> ClientApplication::LoadProfileAsync(
    scada::ServiceContext context) {
  profile_ = std::make_unique<Profile>();
  profile_loaded_ = true;
  shutdown_stack_.Push([this] { profile_.reset(); });
  // A saved workspace names a node outside the model's namespaces by URI, so
  // it reopens on the same node whatever index the next connection gives that
  // namespace (docs/product/foreign-node-references.md).
  if (master_data_services_) {
    profile_->SetNamespaceLookups(
        [services = master_data_services_](std::string_view uri) {
          return services->NamespaceIndexForUri(uri);
        },
        [services = master_data_services_](scada::NamespaceIndex index) {
          return services->NamespaceUriForIndex(index);
        });
  }
  // And a node of another server by that server's URI ("svu=",
  // docs/product/qt-client-multi-server.md, phase 4).
  profile_->SetServerLookups(
      [this](std::string_view server_uri, std::string_view uri) {
        return IndexForServerUri(server_uri, uri);
      },
      [this](scada::NamespaceIndex index) { return ServerUriForIndex(index); });

  const ServerProfileRead read =
      co_await ReadServerProfileAsync(std::move(context));
  const boost::json::value& server = read.document;

  // **The server wins only when it actually holds a Qt profile.** A document
  // written by the web client alone carries a `qt.profile` the web filled in;
  // one that has never been written carries nothing. Taking an empty section
  // over the local file would discard this machine's window layout on the
  // first server-backed sign-in, and the first save would then push that
  // emptiness back -- so an empty section means "fall back", and the save on
  // quit populates it from the file's content instead.
  const boost::json::value qt_section = profile_envelope::Unwrap(server);
  const bool server_has_profile =
      qt_section.is_object() && !qt_section.as_object().empty();

  if (server_has_profile) {
    server_profile_envelope_ = server;
    profile_->Load(server);
    LOG_INFO(*logger_) << "Profile loaded from server";
  } else {
    // Remembered even when empty: it is what the save must put the Qt section
    // back into, and it may already carry the web client's section.
    if (server.is_object())
      server_profile_envelope_ = server;

    if (read.account_backed) {
      // **An account the server answers for starts from a fresh default.** The
      // local file is one per OS user, not per account, so on a shared
      // workstation it holds the previous operator's pages, portfolios, alarm
      // tone and severity threshold -- and the first save on quit would write
      // them into this account (backlog 957). Only the window placement is
      // carried over, being a fact about the machine.
      Profile local;
      local.Load();
      AdoptWindowPlacement(local, *profile_);
      LOG_INFO(*logger_) << "No server profile for this account; starting from "
                            "the default profile";
    } else if (!read.local_account.is_null()) {
      // **A named account the server cannot hold a profile for keeps its own
      // local file** (backlog 1014). A 2.5.7 Server has no profile storage, so
      // the file is all the profile there is -- but the shared per-OS-user file
      // would hand the outgoing operator's alarm tone, severity threshold,
      // pages and the rest to whoever signs in next at a shift handover.
      // (Control confirmation is not among them: Profile never writes it to
      // the file, so it starts on in every session whatever the file holds.)
      //
      // Keyed by account rather than resetting those settings on sign-in,
      // because a reset cannot express "safe" for all of them: the tone's
      // default is off, so resetting it would hand over exactly the silence the
      // incoming operator must not inherit. Keying gives each operator their
      // own choices back, which is what a 2.6 Server's profile does. An account
      // with no file of its own yet starts from the default, carrying only the
      // machine's window placement -- the same start as a new account on a 2.6
      // Server (backlog 957). Nothing migrates from the shared file: it holds
      // whoever signed in last, which is the problem.
      profile_->SetAccountKey(read.local_account.ToString());
      if (profile_->HasFile()) {
        profile_->Load();
      } else {
        Profile local;
        local.Load();
        AdoptWindowPlacement(local, *profile_);
        LOG_INFO(*logger_) << "No local profile for this account yet; starting "
                              "from the default profile";
      }
    } else {
      profile_->Load();
    }
  }
  co_return;
}

Awaitable<ClientApplication::ServerProfileRead>
ClientApplication::ReadServerProfileAsync(scada::ServiceContext context) {
  if (!master_data_services_)
    co_return ServerProfileRead{};

  auto services = master_data_services_->as_services();
  if (!services.session_service ||
      (!services.method_service && !services.attribute_service)) {
    co_return ServerProfileRead{};
  }

  // Anonymous has no server identity to hang a profile on, so there is nothing
  // to read -- the same conclusion the web client reaches, by the same route.
  const scada::NodeId user_id = services.session_service->GetUserId();
  if (user_id.is_null())
    co_return ServerProfileRead{};

  // **A server that cannot answer means the local file, never a failed
  // startup.** A deployment whose users carry no profile at all is a supported
  // one -- it is what every build before server profiles talked to.
  std::optional<scada::String> json =
      co_await CallGetProfileAsync(services, user_id, context);
  if (!json)
    json = co_await ReadLegacyProfilePropertiesAsync(services, user_id,
                                                     std::move(context));
  if (!json) {
    LOG_INFO(*logger_) << "Server cannot answer for a profile; using the local "
                          "file for this account";
    co_return ServerProfileRead{.local_account = user_id};
  }
  // From here the server has answered for this account, so the account owns
  // its profile and the local file is no longer a stand-in for it.
  if (json->empty())
    co_return ServerProfileRead{.account_backed = true};

  boost::system::error_code ec;
  boost::json::value parsed = boost::json::parse(*json, ec);
  if (ec) {
    LOG_ERROR(*logger_) << "Server profile is not valid JSON: " << ec.message();
    co_return ServerProfileRead{.account_backed = true};
  }
  co_return ServerProfileRead{.document = std::move(parsed),
                              .account_backed = true};
}

Awaitable<std::optional<scada::String>> ClientApplication::CallGetProfileAsync(
    const scada::services& services,
    const scada::NodeId& user_id,
    scada::ServiceContext context) {
  if (!services.method_service)
    co_return std::nullopt;

  // `GetProfile` reads the account's UserExtensionType row, which is where
  // `SaveProfile` writes (backlog 743). It answers the JSON and the revision
  // the next save must quote.
  auto result = co_await services.method_service->Call(
      user_id, scada::security::id::UserType_GetProfile, {},
      std::move(context));
  if (!result.ok()) {
    LOG_INFO(*logger_) << "GetProfile unavailable ("
                       << static_cast<unsigned>(result.status().code())
                       << "); reading the legacy profile properties";
    co_return std::nullopt;
  }

  const std::vector<scada::Variant>& outputs = result->output_arguments;
  const scada::String* json =
      outputs.size() >= 1 ? outputs[0].get_if<scada::String>() : nullptr;
  const scada::UInt64* revision =
      outputs.size() >= 2 ? outputs[1].get_if<scada::UInt64>() : nullptr;
  if (!json || !revision) {
    // A server from before 2026-09-26 answers a native-protocol Call with no
    // output arguments at all (scada.proto had nowhere to put them), so an
    // empty answer means "cannot tell", not a malformed profile.
    LOG_INFO(*logger_) << "GetProfile answered no profile; reading the legacy "
                          "profile properties";
    co_return std::nullopt;
  }

  profile_revision_ = *revision;
  co_return *json;
}

Awaitable<std::optional<scada::String>>
ClientApplication::ReadLegacyProfilePropertiesAsync(
    const scada::services& services,
    const scada::NodeId& user_id,
    scada::ServiceContext context) {
  if (!services.attribute_service)
    co_return std::nullopt;

  // A server from before `GetProfile` kept the profile in the UserType row's
  // own properties. On a current server these are retired columns that
  // nothing writes, so this read answers Good and empty -- which is why it is
  // only the fallback.
  auto results = co_await services.attribute_service->Read(
      std::move(context),
      {scada::ReadValueId{
           .node_id = MakeNestedNodeId(user_id, kProfileJsonProperty),
           .attribute_id = scada::AttributeId::Value},
       scada::ReadValueId{
           .node_id = MakeNestedNodeId(user_id, kProfileRevisionProperty),
           .attribute_id = scada::AttributeId::Value}});
  if (!results.ok() || results->size() < 2)
    co_return std::nullopt;

  if (const scada::UInt64* revision =
          (*results)[1].value.get_if<scada::UInt64>()) {
    profile_revision_ = *revision;
  }
  const scada::String* json = (*results)[0].value.get_if<scada::String>();
  if (!json)
    co_return std::nullopt;
  co_return *json;
}

Awaitable<void> ClientApplication::SaveProfileToServerOnQuitAsync() {
  if (!profile_ || !profile_loaded_)
    co_return;

  auto services = master_data_services_ ? master_data_services_->as_services()
                                        : scada::services{};
  if (!services.session_service ||
      services.session_service->GetUserId().is_null()) {
    co_return;  // Anonymous, or no session: the local file is the whole of it.
  }

  for (;;) {
    const scada::Status status = co_await SaveProfileToServer();
    if (scada::IsGood(status.code()))
      co_return;

    // **A Server with no `SaveProfile` at all is not a failed save.** A 2.5.7
    // Server predates profiles on the server, refuses the method as unknown,
    // and has nothing a retry could change -- asking would put the same box
    // in front of every operator at every quit. The local file, written from
    // ~ClientApplication, is the whole of the profile there, exactly as it was
    // with the 2.5 Client.
    if (IsMissingOnServer(status)) {
      LOG_INFO(*logger_) << "Server has no SaveProfile; the profile is kept "
                            "in the local file only";
      co_return;
    }

    // **Reported, not swallowed.** A save that can fail silently is worse than
    // no save -- the operator would believe their layout was kept. The local
    // file is still written from ~ClientApplication, so nothing is lost on
    // THIS machine; what the failure costs is the copy that follows them to
    // another.
    LOG_ERROR(*logger_) << "Profile save to server failed: "
                        << static_cast<unsigned>(status.code());

    // **Asked, not posted.** A local event alone is invisible here: on quit
    // the event panel goes with the window, and on sign-out the next
    // operator's login dialog covers it. A modal box is the one report that
    // is still on screen, and it is also the last moment a retry is possible
    // -- one step later the session is closed (backlog 924).
    MessageBoxResult answer = MessageBoxResult::No;
    try {
      answer = co_await GetSessionEndDialogService().RunMessageBox(
          Translate("Failed to save the profile to the server; it is kept on "
                    "this computer only.\n\nTry again? Choose No to continue "
                    "without the server copy."),
          Translate("Profile Save"), MessageBoxMode::QuestionYesNo);
    } catch (...) {
      // A box that cannot run (shutdown) must not keep the client from
      // exiting: treat it as declining another attempt.
    }
    if (answer == MessageBoxResult::Yes)
      continue;
    break;
  }

  local_events_->ReportEvent(
      LocalEvents::SEV_ERROR,
      Translate("Failed to save the profile to the server; it is kept on "
                "this computer only"));
  co_return;
}

DialogService& ClientApplication::GetSessionEndDialogService() {
  if (session_end_dialog_service_)
    return *session_end_dialog_service_;
  if (main_window_module_) {
    auto main_windows =
        main_window_module_->main_window_manager().main_windows();
    if (!std::ranges::empty(main_windows))
      return main_windows.front().GetDialogService();
  }
  // The last main window has closed, which is the ordinary state on quit: a
  // parentless box is still a top-level modal window, and the event loop keeps
  // running because `main.cpp` turns off quit-on-last-window-closed.
  if (!unparented_dialog_service_)
    unparented_dialog_service_ = std::make_unique<DialogServiceImplQt>();
  return *unparented_dialog_service_;
}

scada::CoStatus ClientApplication::SaveProfileToServer(
    scada::NodeId target_user_id) {
  if (!profile_ || !master_data_services_) {
    co_return scada::StatusCode::Bad;
  }

  auto services = master_data_services_->as_services();
  if (!services.session_service || !services.method_service) {
    co_return scada::StatusCode::Bad;
  }

  auto user_id = services.session_service->GetUserId();
  if (!target_user_id.is_null()) {
    user_id = std::move(target_user_id);
  }
  // Wrapped, never the flat document: the variable is shared with the web
  // client, and writing this client's own shape over it silently destroys the
  // other's settings -- there is no error, the next read simply comes back
  // without them. `Wrap` replaces `qt.profile` and preserves everything else
  // in the envelope this session read at login.
  auto profile_json = boost::json::serialize(profile_envelope::Wrap(
      profile_->SaveToValue(), server_profile_envelope_));
  // The arguments are built before the co_await, not inline in it: GCC 14.2
  // crashes (internal compiler error `in is_this_parameter`,
  // cp/semantics.cc) on this coroutine when the awaited call's braced
  // argument list reads a member (`profile_revision_`) -- the client's Linux
  // CI leg, scada-client run 36301215089.
  std::vector<scada::Variant> arguments{scada::String{std::move(profile_json)},
                                        profile_revision_};
  // SaveProfile returns no output arguments; only its status matters here.
  auto call_result = co_await services.method_service->Call(
      user_id, scada::security::id::UserType_SaveProfile, std::move(arguments),
      scada::ServiceContext{});
  auto status = call_result.status();
  if (scada::IsGood(status.code())) {
    ++profile_revision_;
  }
  co_return status;
}

Awaitable<void> ClientApplication::Start() {
  return StartAsync();
}

Awaitable<void> ClientApplication::StartAsync() {
  RegisterClientApplicationModules();
  co_await LoginAsync(/*allow_auto_login=*/true);
  co_await PostLoginAsync();
  co_return;
}

Awaitable<void> ClientApplication::PostLoginAsync() {
  // The bootstrap is where a slow start hurts, so it is one span with a child
  // per phase. The spans live in this frame: an
  // abandoned bootstrap (the client quitting mid-login) ends them when the
  // frame is destroyed. No phase waits on the operator, so the hung-span
  // watchdog only fires on a genuinely stalled Server.
  TraceSpan post_login_span =
      core_module_->tracer().StartSpan("scada.client/PostLogin");

  // Everything pushed from here on is the session's, for `TearDownSession`.
  post_login_mark_ = shutdown_stack_.size();
  default_node_commands_before_login_ = default_node_commands_;
  profile_user_id_ =
      master_data_services_->as_services().session_service
          ? master_data_services_->as_services().session_service->GetUserId()
          : scada::NodeId{};

  // Ours or another vendor's: decided once, before the node service, the
  // modules and the window exist, so every SCADA-only surface is withheld up
  // front rather than failing into a node the server does not have
  // (docs/product/multi-server-and-distribution.md, "foreign server" item 1).
  if (server_kind_session_) {
    TraceSpan phase_span = post_login_span.StartSpan("ReadServerKind");
    const scada::model::ServerKind kind = co_await ReadServerKind(
        std::static_pointer_cast<scada::AttributeService>(
            master_data_services_),
        std::static_pointer_cast<scada::ViewService>(master_data_services_),
        ServiceContextUnder(phase_span));
    server_kind_session_->set_server_kind(kind);
    LOG_INFO(*logger_) << "Server kind: "
                       << (kind == scada::model::ServerKind::kOurs
                               ? "Telecontrol SCADA"
                               : "third-party OPC UA");
  }

  PostLoginContext ctx{
      .audited_scada_services = routing_data_services_->as_services(),
      .scada_client = scada::client{routing_data_services_->as_services()},
      .coroutine_history_service =
          std::static_pointer_cast<scada::HistoryService>(
              routing_data_services_),
      .aliases = {}};

  {
    TraceSpan phase_span = post_login_span.StartSpan("CreateNodeService");
    CreateNodeService(ctx);
  }
  ctx.aliases = CreateAliasResolver(executor_, ctx.scada_client, *node_service_,
                                    ctx.audited_scada_services.session_service);
  // The other servers are registered now, before any view or the event module
  // asks for their nodes, and sign in behind.
  StartOtherConnections();

  // Before anything reads the profile. `CreateEventAndDataServices` hands
  // `*profile_` to EventModule by reference and `CreateMainWindow` lays out
  // whatever it holds, so this is the last point at which the profile can
  // still be replaced wholesale.
  {
    TraceSpan phase_span = post_login_span.StartSpan("LoadProfile");
    co_await LoadProfileAsync(ServiceContextUnder(phase_span));
  }

  singletons_.emplace(std::make_shared<CsvExportModule>(CsvExportModuleContext{
      .ui_command_registry_ = *ui_command_registry_,
      .opened_view_commands_ = *opened_view_command_registry_}));
  singletons_.emplace(
      std::make_shared<ExcelExportModule>(ExcelExportModuleContext{
          .ui_command_registry_ = *ui_command_registry_,
          .opened_view_commands_ = *opened_view_command_registry_}));

  {
    TraceSpan phase_span = post_login_span.StartSpan("CreateModules");
    CreateEventAndDataServices(ctx);
    CreateUserServices(ctx);
    CreateFeatureComponents(ctx);
    RunModuleConfigurator(ctx);
    RegisterConnectionsCommand();
  }
  {
    TraceSpan phase_span = post_login_span.StartSpan("CreateMainWindow");
    CreateMainWindow(ctx);
  }

  // TODO: Move selection command registry out of `MainWindowModule`.
  filesystem_component_->set_selection_commands(
      &core_module_->selection_commands());

  filesystem_component_->StartUp();
  co_return;
}

void ClientApplication::RegisterConnectionsCommand() {
  if (!write_connections_ || !read_connections_)
    return;
  core_module_->global_commands().AddCommand(BasicCommand<GlobalCommandContext>{
      .command_id = ID_CONNECTIONS,
      .title = Translate("Connections..."),
      .execute_handler = [this](const GlobalCommandContext&) {
        CoSpawn(executor_, [this] { return EditConnectionsAsync(); });
      }});
  if (!connections_menu_item_added_) {
    ui_command_registry_->AddMenuItem({.menu_id = MainMenuId::Settings,
                                       .order = 410,
                                       .command_id = ID_CONNECTIONS});
    connections_menu_item_added_ = true;
  }
}

Awaitable<void> ClientApplication::EditConnectionsAsync() {
  std::optional<std::vector<ConnectionDefinition>> edited =
      co_await RunConnectionsDialog(GetSessionEndDialogService(),
                                    read_connections_());
  if (!edited)
    co_return;
  write_connections_(*edited);
  StartOtherConnections();
}

std::optional<scada::NamespaceIndex> ClientApplication::IndexForServerUri(
    std::string_view server_uri,
    std::string_view uri) {
  // A server no definition names still gets an id, so its references keep
  // resolving (and are saved back unchanged); its nodes are disconnected.
  return namespace_table_->GetOrAdd(
      EnsureConnectionManager().ConnectionIdFor(server_uri), uri);
}

std::optional<std::string> ClientApplication::ServerUriForIndex(
    scada::NamespaceIndex index) const {
  const std::optional<scada::ConnectionId> owner =
      namespace_table_->OwnerOf(index);
  if (!owner || *owner == scada::kPrimaryConnection ||
      *owner == RoutingDataServices::kServerRootsOwner ||
      !connection_manager_) {
    return std::nullopt;
  }
  return connection_manager_->ServerUriOf(*owner);
}

void ClientApplication::StartOtherConnections() {
  if (!read_connections_)
    return;
  std::vector<ConnectionDefinition> definitions = read_connections_();
  if (definitions.empty() &&
      (!connection_manager_ || connection_manager_->states().empty())) {
    return;
  }
  LOG_INFO(*logger_) << "Connecting to other servers"
                     << LOG_TAG("Count", definitions.size());
  ConnectionManager& manager = EnsureConnectionManager();
  manager.SetDefinitions(std::move(definitions));
  CoSpawn(executor_,
          [manager = &manager]() { return manager->SignInPending(); });
}

ConnectionManager& ClientApplication::EnsureConnectionManager() {
  if (!connection_manager_) {
    connection_manager_ =
        std::make_unique<ConnectionManager>(ConnectionManagerContext{
            .executor_ = executor_,
            .namespace_table_ = namespace_table_,
            .routing_ = *routing_data_services_,
            .create_services_ =
                [this](scada::ConnectionId id) -> std::optional<DataServices> {
              DataServices services;
              const DataServicesContext context{
                  logger_,
                  executor_,
                  *transport_factory_,
                  ReadServiceLogParamsFromCommandLine(),
                  namespace_table_,
                  id};
              if (!CreateDataServices("OpcUa", context, services))
                return std::nullopt;
              return TraceDataServices(std::move(services),
                                       core_module_->tracer());
            },
            .security_settings_ = connection_security_,
            // Decision C: a password is asked for at each sign-in, never
            // kept on disk.
            .ask_password_ =
                [this](const ConnectionDefinition& definition) {
                  return RunPasswordDialog(
                      GetSessionEndDialogService(),
                      u16format(Translate("Password for {} on {}:"),
                                definition.user_name, definition.display_name),
                      Translate("Connect to Server"));
                },
            // One event per drop, worded as the primary's
            // (ConnectionStateReporter) but naming the connection.
            .on_dropped_ =
                [this](const ConnectionDefinition& definition,
                       const scada::Status& status,
                       std::chrono::milliseconds reconnect_in) {
                  const auto delay_s = static_cast<unsigned>(
                      std::chrono::duration_cast<std::chrono::seconds>(
                          reconnect_in)
                          .count());
                  local_events_->ReportEvent(
                      LocalEvents::SEV_WARNING,
                      u16format(Translate("Connection to server {} lost. {}. "
                                          "Reconnecting in {} seconds."),
                                definition.display_name, ToString16(status),
                                delay_s));
                }});
  }
  return *connection_manager_;
}

void ClientApplication::CreateNodeService(const PostLoginContext& ctx) {
  if (node_service_override_) {
    // Copied, not moved: a session rebuild comes back here and must find the
    // same override.
    node_service_ = node_service_override_;
  } else {
    node_service_ = ::CreateNodeService(NodeServiceContext{
        .executor_ = executor_,
        .session_service_ = *ctx.audited_scada_services.session_service,
        .attribute_service_ = *ctx.audited_scada_services.attribute_service,
        .view_service_ = *ctx.audited_scada_services.view_service,
        .monitored_item_service_ =
            *ctx.audited_scada_services.monitored_item_service,
        .method_service_ = *ctx.audited_scada_services.method_service,
        .scada_client_ = ctx.scada_client});
  }
  shutdown_stack_.Push([this] { node_service_.reset(); });

  // A node of another server asked for before that server was up was parked,
  // not failed; it loads when the server connects.
  other_servers_changed_ =
      EnsureConnectionManager().SubscribeStateChanged([this] {
        if (node_service_)
          node_service_->RetryDisconnectedFetches();
      });
  shutdown_stack_.Push([this] { other_servers_changed_.disconnect(); });
}

void ClientApplication::CreateEventAndDataServices(
    const PostLoginContext& ctx) {
  // `profile_` is created and filled by LoadProfileAsync, which PostLoginAsync
  // runs before this: the profile has to be final before anything takes a
  // reference to it.
  event_module_ = std::make_unique<EventModule>(EventModuleContext{
      .executor_ = executor_,
      .logger_ = logger_,
      .profile_ = *profile_,
      .services_ = ctx.audited_scada_services,
      .controller_registry_ = *controller_registry_,
      .global_commands_ = core_module_->global_commands(),
      .selection_commands_ = core_module_->selection_commands(),
      .ui_command_registry_ = *ui_command_registry_,
      .local_events_ = *local_events_,
      // The other servers' alarms join the list as each signs in.
      .connection_manager_ = &EnsureConnectionManager()});

  if (timed_data_service_override_) {
    timed_data_service_ = std::move(timed_data_service_override_);
  } else {
    timed_data_service_ = CreateTimedDataService(CoroutineTimedDataContext{
        .executor_ = executor_,
        .alias_resolver_ = ctx.aliases.resolve,
        .node_service_ = *node_service_,
        .history_service_ = ctx.coroutine_history_service,
        .node_event_provider_ = event_module_->node_event_provider(),
        // A display binding or formula naming a node by namespace URI
        // (`{nsu=…;s=…}`) resolves through the connection signed in now
        // (docs/product/foreign-node-references.md).
        .namespace_index_for_uri_ =
            [services = master_data_services_](std::string_view uri) {
              return services->NamespaceIndexForUri(uri);
            },
        .namespace_index_for_server_uri_ =
            [this](std::string_view server_uri, std::string_view uri) {
              return IndexForServerUri(server_uri, uri);
            },
        .expand_short_names_ = ctx.aliases.expand_short_names});
  }
  shutdown_stack_.Push([this] { timed_data_service_.reset(); });
}

void ClientApplication::CreateUserServices(const PostLoginContext& ctx) {
  task_manager_ = std::make_shared<TaskManagerImpl>(TaskManagerImplContext{
      .executor_ = executor_,
      .node_service_ = *node_service_,
      .attribute_service_ = *ctx.audited_scada_services.attribute_service,
      .node_management_service_ =
          *ctx.audited_scada_services.node_management_service,
      .local_events_ = *local_events_,
      .profile_ = *profile_,
      .progress_host_ = core_module_->progress_host()});
  shutdown_stack_.Push([this] { task_manager_.reset(); });

  speech_ = std::make_unique<Speech>();
  shutdown_stack_.Push([this] { speech_.reset(); });

  blinker_manager_ = std::make_unique<BlinkerManagerImpl>(executor_);
  shutdown_stack_.Push([this] { blinker_manager_.reset(); });

  connection_state_reporter_ =
      std::make_unique<ConnectionStateReporter>(ConnectionStateReporterContext{
          .executor_ = executor_,
          .session_service_ = *ctx.audited_scada_services.session_service,
          .local_events_ = *local_events_});
  shutdown_stack_.Push([this] { connection_state_reporter_.reset(); });

  // Held for the whole logged-in lifetime rather than only while
  // `IsConnected()` — the reconnect backoff in `ConnectionStateReporter` runs
  // on the same stallable timer, so releasing the assertion on a dropped
  // session would leave the client unable to reconnect until someone raised its
  // window. No-op off macOS; see services/app_nap_suppressor.h.
  app_nap_suppressor_ = std::make_unique<AppNapSuppressor>();
  shutdown_stack_.Push([this] { app_nap_suppressor_.reset(); });

  write_service_ = std::make_unique<WriteServiceImpl>(
      WriteServiceImplContext{.executor_ = executor_,
                              .timed_data_service_ = *timed_data_service_,
                              .profile_ = *profile_,
                              .local_events_ = local_events_.get()});

  singletons_.emplace(std::make_shared<WriteModule>(WriteModuleContext{
      .executor_ = executor_,
      .timed_data_service_ = *timed_data_service_,
      .session_service_ = *ctx.audited_scada_services.session_service,
      .profile_ = *profile_,
      .local_events_ = *local_events_,
      .selection_commands_ = core_module_->selection_commands(),
      .ui_command_registry_ = *ui_command_registry_}));

  create_tree_ = std::make_unique<CreateTree>();
  shutdown_stack_.Push([this] { create_tree_.reset(); });

  singletons_.emplace(std::make_shared<LimitsModule>(LimitsModuleContext{
      .executor_ = executor_,
      .session_service_ = *ctx.audited_scada_services.session_service,
      .task_manager_ = *task_manager_,
      .selection_commands_ = core_module_->selection_commands(),
      .ui_command_registry_ = *ui_command_registry_}));
}

void ClientApplication::CreateFeatureComponents(const PostLoginContext& ctx) {
  filesystem_component_ =
      std::make_unique<FileSystemComponent>(FileSystemComponentContext{
          .executor_ = executor_,
          .node_service_ = *node_service_,
          .task_manager_ = *task_manager_,
          .create_tree_ = *create_tree_,
          .default_node_commands_ = default_node_commands_,
          .global_commands_ = core_module_->global_commands(),
          .ui_command_registry_ = *ui_command_registry_,
          .scada_client_ = ctx.scada_client});

  favorites_module_ = std::make_unique<FavoritesModule>(FavoritesModuleContext{
      .executor_ = executor_,
      .profile_ = *profile_,
      .global_commands_ = core_module_->global_commands(),
      .controller_registry_ = *controller_registry_,
      .ui_command_registry_ = *ui_command_registry_});
  shutdown_stack_.Push([this] { favorites_module_.reset(); });

  // The rail's Administration mode pane. Registered unconditionally; the
  // WIN_REQUIRES_ADMIN flag on its WindowInfo is what hides the mode from a
  // session without the Configure right.
  administration_module_ =
      std::make_unique<AdministrationModule>(AdministrationModuleContext{
          .controller_registry_ = *controller_registry_});
  shutdown_stack_.Push([this] { administration_module_.reset(); });

  portfolio_module_ = std::make_unique<PortfolioModule>(PortfolioModuleContext{
      *node_service_, *profile_, *controller_registry_, *ui_command_registry_});
  shutdown_stack_.Push([this] { portfolio_module_.reset(); });

  property_service_ = std::make_unique<PropertyService>(executor_);
}

ClientApplicationModuleContext ClientApplication::BuildModuleContext(
    const PostLoginContext& ctx) {
  return ClientApplicationModuleContext{
      .executor_ = executor_,
      .scada_services_ = ctx.audited_scada_services,
      .alias_resolver_ = ctx.aliases.resolve,
      .controller_registry_ = *controller_registry_,
      .profile_ = *profile_,
      .node_service_ = *node_service_,
      .task_manager_ = *task_manager_,
      .timed_data_service_ = *timed_data_service_,
      .local_events_ = *local_events_,
      .write_service_ = *write_service_,
      .print_module_ = print_module_,
      .node_service_tree_factory_ =
          node_service_tree_factory_
              ? node_service_tree_factory_
              : NodeServiceTreeFactory{[](NodeServiceTreeImplContext&& inner) {
                  return std::make_unique<NodeServiceTreeImpl>(
                      std::move(inner));
                }},
      .filesystem_component_ = *filesystem_component_,
      .blinker_manager_ = *blinker_manager_,
      .progress_host_ = core_module_->progress_host(),
      .global_commands_ = core_module_->global_commands(),
      .selection_commands_ = core_module_->selection_commands(),
      .ui_command_registry_ = *ui_command_registry_,
      .opened_view_commands_ = *opened_view_command_registry_,
      .singletons_ = singletons_};
}

void ClientApplication::RunModuleConfigurator(const PostLoginContext& ctx) {
  if (!module_configurator_) {
    return;
  }
  auto module_context = BuildModuleContext(ctx);
  module_configurator_(module_context);
  shutdown_stack_.Push([this] { print_module_.reset(); });
  shutdown_stack_.Push([this] { node_service_progress_tracker_.reset(); });
}

void ClientApplication::CreateMainWindow(const PostLoginContext& ctx) {
  auto controller_factory =
      std::make_shared<ControllerFactoryImpl>(ControllerFactoryImpl{
          .executor_ = executor_,
          .profile_ = *profile_,
          .scada_services_ = ctx.audited_scada_services,
          .task_manager_ = *task_manager_,
          .node_event_provider_ = event_module_->node_event_provider(),
          .timed_data_service_ = *timed_data_service_,
          .node_service_ = *node_service_,
          .file_cache_ = filesystem_component_->file_cache(),
          .blinker_manager_ = *blinker_manager_,
          .property_service_ = *property_service_,
          .create_tree_ = *create_tree_,
          .frame_capture_registry_ = frame_capture_registry_,
          .display_selection_registry_ = display_selection_registry_});

  main_window_module_ =
      std::make_unique<MainWindowModule>(MainWindowModuleContext{
          .executor_ = executor_,
          .profile_ = *profile_,
          .quit_handler_ =
              [this] { CoSpawn(executor_, [this] { return Quit(); }); },
          .scada_services_ = ctx.audited_scada_services,
          .login_handler_ =
              [this] {
                CoSpawn(executor_, [this]() -> Awaitable<void> {
                  try {
                    co_await Login();
                  } catch (const LoginCanceled&) {
                    // The user closed the dialog; the session stays as it was.
                  }
                });
              },
          .sign_out_handler_ =
              [this] { CoSpawn(executor_, [this] { return SignOut(); }); },
          .task_manager_ = *task_manager_,
          .node_event_provider_ = event_module_->node_event_provider(),
          .timed_data_service_ = *timed_data_service_,
          .node_service_ = *node_service_,
          .print_service_ =
              print_module_ ? &print_module_->print_service() : nullptr,
          .portfolio_manager_ = portfolio_module_->portfolio_manager(),
          .local_events_ = *local_events_,
          .frame_capture_registry_ = frame_capture_registry_,
          .display_selection_registry_ = display_selection_registry_,
          .favourites_ = favorites_module_->favourites(),
          .file_cache_ = filesystem_component_->file_cache(),
          .file_manager_ = filesystem_component_->file_manager(),
          .speech_service_ = *speech_,
          .node_command_handler_ = std::bind_front(
              &DefaultNodeCommandRegistry::Execute, &default_node_commands_),
          .default_node_commands_ = default_node_commands_,
          .progress_host_ = core_module_->progress_host(),
          .create_tree_ = *create_tree_,
          .global_commands_ = core_module_->global_commands(),
          .selection_commands_ = core_module_->selection_commands(),
          .ui_command_registry_ = *ui_command_registry_,
          .opened_view_commands_ = *opened_view_command_registry_,
          .controller_factory_ = std::bind_front(
              &ControllerFactoryImpl::CreateController, controller_factory),
          .selection_panel_registry_ = selection_panel_registry_.get(),
          .other_servers_ =
              [this] {
                SessionStatusProvider::OtherServers others;
                if (!connection_manager_)
                  return others;
                for (const ConnectionManager::State& state :
                     connection_manager_->states()) {
                  ++others.total;
                  if (state.connected)
                    ++others.connected;
                }
                return others;
              }});
  shutdown_stack_.Push([this] { main_window_module_.reset(); });
}

// «Подключиться к серверу...»: the operator asked for the dialog, so it waits
// for them even when automatic login is set.
//
// Usually this reconnects the same operator after a dropped session, and the
// windows they had open stay as they were. When the dialog signs in somebody
// else -- or follows a sign-out whose own dialog was cancelled -- the session
// is rebuilt for them, exactly as a completed sign-out would have.
Awaitable<void> ClientApplication::Login() {
  co_await LoginAsync(/*allow_auto_login=*/false);
  if (session_rebuild_pending_ || SignedInAccountChanged())
    co_await RebuildSessionAsync();
  co_return;
}

bool ClientApplication::SignedInAccountChanged() const {
  auto services = master_data_services_ ? master_data_services_->as_services()
                                        : scada::services{};
  const scada::NodeId user_id = services.session_service
                                    ? services.session_service->GetUserId()
                                    : scada::NodeId{};
  return user_id != profile_user_id_;
}

Awaitable<void> ClientApplication::LoginAsync(bool allow_auto_login) {
  LOG_INFO(*logger_) << ("Login");

  DataServicesContext services_context{logger_,
                                       executor_,
                                       *transport_factory_,
                                       ReadServiceLogParamsFromCommandLine(),
                                       namespace_table_,
                                       scada::kPrimaryConnection};

  auto services =
      co_await login_handler_(std::move(services_context), allow_auto_login);
  if (!services) {
    throw LoginCanceled{};
  }
  OnLoginCompleted(std::move(*services));
  co_return;
}

void ClientApplication::OnLoginCompleted(const DataServices& data_services) {
  LOG_INFO(*logger_) << ("Login completed");

  // A Server from before 2.6 sends event severities on its 0-100 scale; every
  // consumer below bands on 1-1000, so they are rescaled here, at the one
  // boundary all events cross (backlog 1026). The CLIENT spans go innermost,
  // next to the transport, so a span times the round trip and nothing else.
  auto audited_services =
      *AuditDataServices(RescaleLegacyEventSeverities(TraceDataServices(
                             data_services, core_module_->tracer())),
                         core_module_->tracer(), executor_);
  // Every surface that asks `IsScada()` reaches the session through here.
  // PostLoginAsync decides the answer before it builds any of them.
  if (audited_services.session_service_) {
    server_kind_session_ = std::make_shared<ServerKindSessionService>(
        std::move(audited_services.session_service_));
    audited_services.session_service_ = server_kind_session_;
  } else {
    server_kind_session_.reset();
  }
  master_data_services_->SetServices(std::move(audited_services));
}

Awaitable<void> ClientApplication::SignOut() {
  return SignOutAsync();
}

/**
 * End the session, then offer the login dialog again.
 *
 * The order matters and mirrors the web client's sign out. The profile is
 * written back while the session that owns it still exists -- afterwards there
 * is nothing to write through -- and only then is the session closed, so the
 * server is told rather than left to time it out. An account configured
 * `MultiSessions = 0` is refused a second logon while one is outstanding, so
 * skipping the close would lock the next operator out for the rest of the
 * session timeout.
 *
 * Cancelling the dialog is not an error. It leaves the client connected to
 * nothing, which is a state it already handles because sessions drop on their
 * own, and `ID_LOGIN` is enabled exactly then so the operator can return.
 */
Awaitable<void> ClientApplication::SignOutAsync() {
  LOG_INFO(*logger_) << ("Sign out");

  // The session rebuild destroys every main window, and the Properties
  // window's staged edits with it, so they are settled before anything else:
  // a Cancel abandons the sign-out with the session untouched (backlog 1077).
  if (!co_await ResolvePendingChangesInAllWindowsAsync()) {
    LOG_INFO(*logger_) << ("Sign out cancelled: staged edits kept");
    co_return;
  }

  co_await SaveProfileToServerOnQuitAsync();

  if (connection_manager_)
    co_await connection_manager_->DisconnectAll();

  auto services = master_data_services_ ? master_data_services_->as_services()
                                        : scada::services{};
  if (services.session_service) {
    co_await services.session_service->Disconnect();
  }

  // Never an automatic login here: signing out is how one operator hands the
  // workstation to the next (backlog 934).
  try {
    co_await LoginAsync(/*allow_auto_login=*/false);
  } catch (const LoginCanceled&) {
    LOG_INFO(*logger_) << ("Sign out: login dialog cancelled");
    session_rebuild_pending_ = true;
    co_return;
  }

  // Always, even when the same account signs back in: the profile was just
  // saved, so reading it again costs a round trip and loses nothing.
  co_await RebuildSessionAsync();
  co_return;
}

Awaitable<bool> ClientApplication::ResolvePendingChangesInAllWindowsAsync() {
  if (!main_window_module_)
    co_return true;

  // Guarded pointers taken up front: a window can close while another
  // window's prompt is up, and the manager's list changes with it.
  std::vector<QPointer<MainWindow>> windows;
  for (MainWindow& window :
       main_window_module_->main_window_manager().main_windows()) {
    windows.emplace_back(&window);
  }

  for (const QPointer<MainWindow>& window : windows) {
    if (!window)
      continue;
    if (!co_await window->ResolvePendingChanges())
      co_return false;
  }
  co_return true;
}

Awaitable<void> ClientApplication::RebuildSessionAsync() {
  LOG_INFO(*logger_) << ("Rebuilding the session for the signed-in account");
  session_rebuild_pending_ = false;
  TearDownSession();
  co_await PostLoginAsync();
  co_return;
}

void ClientApplication::TearDownSession() {
  // The local file is written here as ~ClientApplication writes it, so this
  // machine keeps the outgoing operator's window placement.
  if (profile_ && profile_loaded_)
    profile_->Save();

  shutdown_stack_.UnwindTo(post_login_mark_);

  // The post-login objects nothing pushed a teardown for, reset in reverse
  // declaration order -- which is exactly when ~ClientApplication destroys
  // them, after the stack has run, so this order is the one already proven.
  singletons_ = {};
  filesystem_component_.reset();
  write_service_.reset();
  property_service_.reset();
  event_module_.reset();

  profile_loaded_ = false;
  profile_revision_ = 0;
  server_profile_envelope_ = nullptr;
  profile_user_id_ = scada::NodeId{};

  // **Fresh registries, or every command is registered twice.** The modules
  // just destroyed registered commands, menu items, window types and default
  // node handlers into these, and none of them unregisters. Everything in them
  // came from the post-login modules -- `selection_panel_registry_`, filled in
  // the constructor, is the one that did not, and it is left alone.
  core_module_->ClearCommands();
  controller_registry_.reset();  // A process-wide singleton: one at a time.
  controller_registry_ = std::make_unique<ControllerRegistry>();
  ui_command_registry_ = std::make_unique<UiCommandRegistry>();
  opened_view_command_registry_ = std::make_unique<OpenedViewCommandRegistry>();
  default_node_commands_ = default_node_commands_before_login_;
}

Awaitable<void> ClientApplication::Quit() {
  if (quitting_) {
    co_await RunAsync();
    co_return;
  }

  quitting_ = true;
  CoSpawn(executor_, [this]() -> Awaitable<void> {
    try {
      co_await QuitAsync();
      quit_completion_.Complete();
    } catch (...) {
      quit_completion_.Fail(std::current_exception());
    }
  });
  co_await RunAsync();
}

Awaitable<void> ClientApplication::Run() {
  return RunAsync();
}

Awaitable<void> ClientApplication::RunAsync() {
  co_await quit_completion_.Wait();
}

Awaitable<void> ClientApplication::QuitAsync() {
  LOG_INFO(*logger_) << ("Quit");

  if (!master_data_services_) {
    co_return;
  }

  // **Here, and not in ~ClientApplication.** The destructor is where the local
  // file is written, and it cannot host this one: a destructor cannot
  // `co_await`. This runs while the session and the services are still alive,
  // which is the whole requirement -- one step later, after Disconnect, there
  // is nothing to write to.
  co_await SaveProfileToServerOnQuitAsync();

  LOG_INFO(*logger_) << ("Disconnect");

  // **Informational, not an error.** Quitting is the operator's own request,
  // and a local `SEV_ERROR` is a critical event: with the alarm tone on it
  // would sound one critical tone as the Client closes (backlog 1044).
  local_events_->ReportEvent(LocalEvents::SEV_INFO,
                             Translate("Disconnecting from server..."));

  if (connection_manager_) {
    try {
      co_await connection_manager_->DisconnectAll();
    } catch (...) {
      // As below: a failed sign-out must not keep the client open.
    }
  }

  try {
    co_await master_data_services_->Disconnect();
  } catch (...) {
    // Matches the prior IgnoreResult(): disconnect errors must not prevent
    // the application from quitting.
  }
  co_return;
}
