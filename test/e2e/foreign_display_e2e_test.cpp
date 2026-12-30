// A display bound in the Designer against a third-party OPC UA server, opened
// by the client against that server and against a scada-proxy aggregating it
// (docs/product/foreign-node-references.md, "What ends this plan").
//
// Three products meet here, and none of them as source. Each one is named by
// path, the way this directory already names tier binaries and the IEC 61850
// device (ADR 0011, backlog 801):
//
//   SCADA_E2E_FOREIGN_SERVER_EXE   open62541, built by the superproject
//                                  (target scada_e2e_open62541_server)
//   SCADA_E2E_DESIGNER_PROBE_EXE   the Designer's designer_server_probe, whose
//                                  --bind writes a display through the
//                                  Designer's own binding and save code
//   SCADA_E2E_PROXY_EXE            scada-proxy
//   SCADA_DISPLAY_RUNTIME_LIBRARY  the display runtime the client loads
//
// Two cases. The first runs the client half in this process: the OpcUa
// backend's services (CreateRemappingClientDataServices, as
// client/modules/opcua_services/opcua_services_module.cpp builds them), the
// node service and timed-data service ClientApplication builds over them, the
// runtime-backed DisplayWidget a Vidicon display view opens, and the
// DisplayLiveData that feeds it, wired as VidiconDisplayNativeView wires them.
//
// The second runs the client itself, `client_qt` (SCADA_E2E_CLIENT_EXE),
// offscreen, signed in to open62541 through its own login: the display is
// copied into the public folder before sign-in (decision B), and the client's
// --test-display-menu-file hook (client/app/qt/e2e_test_support.cpp) opens the
// main window's Display menu, chooses the file's row and reports what the
// schematic it opened was given. The third runs the same client signed in to
// a scada-proxy aggregating open62541 instead, so the foreign namespace sits
// at whatever index the proxy gave it.

#include "test/e2e/e2e_cluster.h"
#include "test/e2e/e2e_port_reservation.h"
#include "test/e2e/e2e_process.h"
#include "test/e2e/e2e_server_process.h"
#include "test/e2e/e2e_wait.h"

#include "aui/test/app_environment.h"
#include "base/awaitable.h"
#include "base/utf_convert.h"
#include "common/master_data_services.h"
#include "common/routing_data_services.h"
#include "common/test/scoped_temp_dir.h"
#include "events/event_fetcher.h"
#include "events/event_fetcher_builder.h"
#include "events/multi_node_event_provider.h"
#include "events/node_event_provider_mock.h"
#include "model/namespace_uris.h"
#include "model/node_id_util.h"
#include "modules/display_view/display_live_data.h"
#include "modules/display_view/qt/display_widget.h"
#include "node_service/node_service.h"
#include "node_service/node_service_factory.h"
#include "opcua/client/application_pki.h"
#include "opcua/client/client_session.h"
#include "opcua_bridge/client_adapters.h"
#include "scada/attribute_service.h"
#include "scada/client.h"
#include "scada/data_services.h"
#include "scada/legacy_monitored_item_adapter.h"
#include "scada/session_service.h"
#include "scada/standard_node_ids.h"
#include "scada/status.h"
#include "services/alias_resolver_factory.h"
#include "services/connection_manager.h"
#include "timed_data/timed_data_context.h"
#include "timed_data/timed_data_service.h"
#include "timed_data/timed_data_service_factory.h"
#include "transport/transport_factory_impl.h"

#include <boost/asio/io_context.hpp>
#include <boost/json.hpp>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <regex>
#include <sstream>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace client::test {
namespace {

using namespace std::chrono_literals;

// The object the engineer drags onto the display: the fixture's writable
// Plant.Setpoint, in a namespace the client's model does not know
// (test/e2e/foreign_server/open62541_test_server.h in the superproject).
constexpr std::string_view kBoundObjectPath = "Plant/Setpoint";
constexpr std::string_view kForeignNamespaceUri =
    "urn:telecontrol:test:foreign-server";

// What the test writes, so the value the display shows can only have come
// from this run's server.
constexpr double kLiveValue = 73.25;

// The name the display is copied into the public folder under, and so the
// Display menu's row for it: FileCache lists a file by its stem.
constexpr std::string_view kPublicFileStem = "Foreign plant";

// What a build was configured without, as the -D flags that would supply it.
std::string MissingPaths() {
  std::string missing;
  const auto need = [&](std::string_view value, std::string_view flag) {
    if (value.empty())
      missing += std::string{"\n  -D"} + std::string{flag} + "=<path>";
  };
  need(SCADA_E2E_FOREIGN_SERVER_EXE, "SCADA_E2E_FOREIGN_SERVER_EXE");
  need(SCADA_E2E_DESIGNER_PROBE_EXE, "SCADA_E2E_DESIGNER_PROBE_EXE");
  need(SCADA_E2E_FOREIGN_DISPLAY_PROXY_EXE, "SCADA_E2E_PROXY_EXE");
  need(SCADA_DISPLAY_RUNTIME_UNDER_TEST, "SCADA_DISPLAY_RUNTIME_LIBRARY");
  return missing;
}

// The licence the proxy runs under, as for every tier this suite launches.
// Why a case that runs our Server skips: like every tier suite here, it runs
// under a signed licence the run names, and none is checked in that verifies
// on any host (docs/ops/e2e-client-server.md).
constexpr std::string_view kNoLicenceForTheProxy =
    "set SCADA_SERVER_LICENSE_FILE to the signed licence scada-proxy runs "
    "under";

std::filesystem::path LicensePath() {
  const char* env = std::getenv("SCADA_SERVER_LICENSE_FILE");
  return env && *env ? std::filesystem::path{env} : std::filesystem::path{};
}

// The whole of `path`, or empty when it cannot be read.
std::string ReadTextFile(const std::filesystem::path& path) {
  std::ifstream input{path, std::ios::binary};
  std::stringstream text;
  text << input.rdbuf();
  return text.str();
}

// The SecurityPolicy URI the Designer's session must have negotiated, the
// one designer/server_link/server_session.cpp asks for.
constexpr std::string_view kBasic256Sha256 =
    "http://opcfoundation.org/UA/SecurityPolicy#Basic256Sha256";

// The fixture's login beside anonymous (Open62541TestServer::kUser /
// kPassword): what the engineer types into the Designer's Connect dialog.
constexpr std::string_view kFixtureUser = "engineer";
constexpr std::string_view kFixturePassword = "secret";

// The open62541 fixture as a child process: `--port=<n> --encrypted=<dir>`, so
// it serves a Basic256Sha256 SignAndEncrypt endpoint and a login besides
// Security None to anonymous sessions. Ready once the port accepts a
// connection and the certificate's fingerprint file is in `<dir>`.
class ForeignServer {
 public:
  // `alarm_file`, when given, lets the test raise the fixture's alarm by
  // writing it (see test/e2e/foreign_server/main.cpp, --alarm-file).
  ForeignServer(const std::filesystem::path& exe,
                int port,
                const std::filesystem::path& workdir,
                const std::filesystem::path& alarm_file = {})
      : port_{port},
        certificate_dir_{workdir / "certificate"},
        stdout_log_{workdir / "process.stdout.log"},
        alarm_file_{alarm_file} {
    std::vector<std::string> args = {
        "--port=" + std::to_string(port),
        "--encrypted=" + certificate_dir_.string()};
    if (!alarm_file.empty())
      args.push_back("--alarm-file=" + alarm_file.string());
    LaunchProcess(exe, args, workdir, job_, child_, {}, workdir);
    const auto ready = [this] {
      return CanConnectTcp(port_) &&
             std::filesystem::exists(certificate_dir_ /
                                     "server-certificate.sha256");
    };
    WaitUntil([&] { return ready() || !child_.IsRunning(); }, Timeout(30s));
    started_ = ready() && child_.IsRunning();
  }

  // The server certificate's SHA-256 fingerprint, as the fixture published
  // it -- what an operator reads out to the engineer who is asked to trust it.
  std::string fingerprint() const {
    std::string text =
        ReadTextFile(certificate_dir_ / "server-certificate.sha256");
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
      text.pop_back();
    return text;
  }

  // The server certificate, PEM, for a client's trusted/ folder.
  std::filesystem::path certificate_pem() const {
    return certificate_dir_ / "server-certificate.pem";
  }

  // Every session the server has activated so far, as it reported each one:
  // `<mode> <policy URI> <anonymous|username>`, the security of the channel
  // the session ran over as open62541 saw it.
  std::vector<std::string> activated_sessions() const {
    constexpr std::string_view kMarker = "session activated ";
    std::vector<std::string> sessions;
    std::istringstream lines{ReadTextFile(stdout_log_)};
    for (std::string line; std::getline(lines, line);) {
      if (const size_t at = line.find(kMarker); at != std::string::npos)
        sessions.push_back(line.substr(at + kMarker.size()));
    }
    return sessions;
  }

  ~ForeignServer() {
    if (child_.IsRunning())
      ForceTerminate(child_);
    job_.Terminate();
  }

  ForeignServer(const ForeignServer&) = delete;
  ForeignServer& operator=(const ForeignServer&) = delete;

  bool started() const { return started_; }
  std::string endpoint_url() const {
    return "opc.tcp://127.0.0.1:" + std::to_string(port_);
  }

  // Raises the fixture's HighTemperature alarm with `message`. Written to a
  // scratch name and renamed, so the server never reads half of it.
  void RaiseAlarm(const std::string& message) const {
    const std::filesystem::path scratch = alarm_file_.string() + ".tmp";
    {
      std::ofstream out{scratch};
      out << message << "\n";
    }
    std::error_code ec;
    std::filesystem::rename(scratch, alarm_file_, ec);
  }

  // Stops the server process, as a crash or a cut cable would end it.
  void Stop() {
    if (child_.IsRunning())
      ForceTerminate(child_);
    job_.Terminate();
  }

  // Whether a raise is still waiting for the server to pick it up.
  bool AlarmPending() const { return std::filesystem::exists(alarm_file_); }

  // How many acknowledgements the server has applied to the alarm.
  std::size_t AcknowledgementCount() const {
    std::ifstream in{alarm_file_.string() + ".acked"};
    std::size_t count = 0;
    for (std::string line; std::getline(in, line);)
      ++count;
    return count;
  }

 private:
  const int port_;
  const std::filesystem::path certificate_dir_;
  const std::filesystem::path stdout_log_;
  const std::filesystem::path alarm_file_;
  JobObject job_;
  ChildProcess child_;
  bool started_ = false;
};

// Runs the Designer's probe to bind `object_path` on the server at `url` into
// the first shape of `template_vds`, saving `out_vds`. Returns the probe's
// output; `exit_code` receives its exit status.
std::string RunDesignerBind(const std::string& url,
                            std::string_view object_path,
                            const std::filesystem::path& template_vds,
                            const std::filesystem::path& out_vds,
                            const std::filesystem::path& workdir,
                            int& exit_code,
                            std::vector<std::string> extra_args = {}) {
  JobObject job;
  ChildProcess child;
  // The session the Tags dock opens (ServerSession::Connect): Basic256Sha256
  // SignAndEncrypt with the engineer's user and password. The certificate is
  // new to this PKI, so the probe prints its fingerprint and, with --trust,
  // trusts it, as the engineer does after comparing it.
  std::vector<std::string> args = {url,
                                   std::string{kFixtureUser},
                                   std::string{kFixturePassword},
                                   "--trust",
                                   "--pki",
                                   (workdir / "designer-pki").string(),
                                   "--depth",
                                   "0",
                                   "--bind",
                                   std::string{object_path},
                                   "--into",
                                   template_vds.string(),
                                   "--save",
                                   out_vds.string()};
  args.insert(args.end(), extra_args.begin(), extra_args.end());
  LaunchProcess(std::filesystem::path{SCADA_E2E_DESIGNER_PROBE_EXE}, args,
                workdir, job, child, {}, workdir);
  WaitForExit(child, 30000);
  exit_code = child.ExitCode().value_or(-1);
  std::ifstream out{workdir / "process.stdout.log"};
  std::ifstream err{workdir / "process.stderr.log"};
  std::stringstream text;
  text << out.rdbuf() << err.rdbuf();
  return text.str();
}

// The security a session asks for to reach a server over SignAndEncrypt
// only, authenticating it against `trusted_certificate` (PEM): its own
// certificate generated in `pki_root` on first use (opcua::ApplicationPki,
// the client's own PKI), the server's copied into its trusted/ folder, as an
// operator who answered the trust prompt would have. Empty paths on failure.
scada::SessionSecuritySettings EncryptedSecurity(
    const std::filesystem::path& pki_root,
    std::string_view application_uri,
    const std::filesystem::path& trusted_certificate) {
  opcua::ApplicationPki pki{pki_root};
  if (!pki.EnsureOwnCertificate(application_uri, "localhost").good())
    return {.mode = scada::SessionSecuritySettings::Mode::SignAndEncrypt};
  std::filesystem::create_directories(pki.trusted_dir());
  std::filesystem::copy_file(trusted_certificate,
                             pki.trusted_dir() / "ServerCertificate.pem",
                             std::filesystem::copy_options::overwrite_existing);
  return {.mode = scada::SessionSecuritySettings::Mode::SignAndEncrypt,
          .client_certificate_path = pki.own_certificate().string(),
          .client_private_key_path = pki.own_private_key().string(),
          .trusted_certificates_dir = pki.trusted_dir().string(),
          .rejected_certificates_dir = pki.rejected_dir().string()};
}

// The client's OpcUa backend and the services ClientApplication builds over
// it, on one io_context the test drives.
class ClientConnection {
 public:
  ClientConnection()
      : transport_factory_{transport::CreateTransportFactory()},
        session_{std::make_shared<opcua::ClientSession>(io_.get_executor(),
                                                        *transport_factory_)},
        services_{scada::opcua_bridge::CreateRemappingClientDataServices(
            session_,
            scada::model::GetCanonicalNamespaceUris())} {}

  ~ClientConnection() {
    timed_data_service_.reset();
    node_service_.reset();
    if (connected_) {
      RunAwaitable(io_,
                   [this] { return services_.session_service_->Disconnect(); });
    }
  }

  ClientConnection(const ClientConnection&) = delete;
  ClientConnection& operator=(const ClientConnection&) = delete;

  // Signs in to `url` as `user` (anonymous when empty; else a fixture account,
  // with its FixturePassword) with `security`;
  // SignAndEncrypt accepts only a SignAndEncrypt endpoint whose certificate
  // the trust store holds.
  scada::Status Connect(const std::string& url,
                        std::u16string user,
                        scada::SessionSecuritySettings security) {
    scada::Status status{scada::StatusCode::Bad};
    RunAwaitable(io_, [&]() -> Awaitable<void> {
      status = co_await services_.session_service_->ConnectStatus(
          scada::SessionConnectParams{
              .connection_string = url,
              .user_name = user,
              .password = UtfConvert<char16_t>(
                  client::test::FixturePassword(UtfConvert<char>(user))),
              .security = security});
    });
    connected_ = static_cast<bool>(status);
    if (!connected_)
      return status;

    const AnyExecutor executor{io_.get_executor()};
    // As MasterDataServices::as_services hands them on: the executor the
    // client-side monitored item drives its subscription on.
    scada::services services = services_.as_services();
    services.monitored_item_executor = executor;
    node_service_ = CreateNodeService(NodeServiceContext{
        .executor_ = executor,
        .session_service_ = *services_.session_service_,
        .attribute_service_ = *services_.attribute_service_,
        .view_service_ = *services_.view_service_,
        .monitored_item_service_ = *services_.monitored_item_service_,
        .method_service_ = *services_.method_service_,
        .scada_client_ = scada::client{services}});
    ClientAliases aliases =
        CreateAliasResolver(executor, scada::client{services}, *node_service_,
                            services.session_service);
    timed_data_service_ = CreateTimedDataService(CoroutineTimedDataContext{
        .executor_ = executor,
        .alias_resolver_ = std::move(aliases.resolve),
        .node_service_ = *node_service_,
        .history_service_ = services_.history_service_,
        .node_event_provider_ = node_event_provider_,
        .namespace_index_for_uri_ = services_.namespace_index_for_uri_,
        .expand_short_names_ = std::move(aliases.expand_short_names)});
    return status;
  }

  // The node a stored reference names, through this connection.
  scada::NodeId Resolve(std::string_view reference) {
    return scada::NodeIdFromStoredString(reference,
                                         services_.namespace_index_for_uri_);
  }

  scada::Status Write(const scada::NodeId& node_id, scada::Variant value) {
    scada::Status status{scada::StatusCode::Bad};
    RunAwaitable(io_, [&]() -> Awaitable<void> {
      status = co_await scada::Write(
          *services_.attribute_service_, scada::ServiceContext{},
          scada::WriteValue{.node_id = node_id, .value = std::move(value)});
    });
    return status;
  }

  TimedDataService& timed_data_service() { return *timed_data_service_; }

  // Runs the client's executor until `done` holds or `timeout` passes.
  template <class Done>
  bool RunUntil(Done done, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!done()) {
      if (std::chrono::steady_clock::now() >= deadline)
        return false;
      io_.restart();
      io_.run_for(20ms);
    }
    return true;
  }

 private:
  boost::asio::io_context io_;
  std::shared_ptr<transport::TransportFactory> transport_factory_;
  std::shared_ptr<opcua::ClientSession> session_;
  DataServices services_;
  bool connected_ = false;
  // The alarm side is not what this check is about; events through a proxy
  // and from a foreign server have suites of their own.
  testing::NiceMock<MockNodeEventProvider> node_event_provider_;
  std::shared_ptr<NodeService> node_service_;
  std::unique_ptr<TimedDataService> timed_data_service_;
};

// What a Vidicon display view shows for one binding.
struct Shown {
  std::vector<std::string> data_sources;
  bool shape_found = false;
  std::optional<DisplayDataSourceReading> reading;
};

// Opens `vds` as a Vidicon display view does and waits for a good reading of
// `binding` through `connection`: anything with the client's
// timed_data_service() and a RunUntil that drives its executor.
template <class Connection>
Shown OpenDisplay(Connection& connection,
                  const std::filesystem::path& vds,
                  const std::string& binding) {
  Shown shown;
  DisplayWidget widget;
  if (!widget.Open(vds, DisplayDocumentKind::kVds)) {
    ADD_FAILURE() << "the client could not open " << vds << ": "
                  << widget.error_message().toStdString();
    return shown;
  }
  shown.data_sources = widget.DataSources();
  shown.shape_found = widget.SelectDataSourceElement(binding);

  std::optional<DisplayDataSourceReading> latest;
  DisplayLiveData live_data{connection.timed_data_service(), shown.data_sources,
                            [&](const DisplayDataSourceReading& reading) {
                              widget.ShowReading(reading);
                              if (reading.data_source == binding)
                                latest = reading;
                            }};
  connection.RunUntil(
      [&] { return latest && latest->value && latest->quality == 0; },
      Timeout(30s));
  shown.reading = latest;
  return shown;
}

std::string Describe(const std::optional<DisplayDataSourceReading>& reading) {
  if (!reading)
    return "no reading";
  std::ostringstream text;
  text << "text '" << reading->text << "', quality 0x" << std::hex
       << reading->quality << ", value "
       << (reading->value ? std::to_string(*reading->value) : "none");
  return text.str();
}

// The values of every `<key>=` line of the client's Display menu report.
std::vector<std::string> ReportValues(std::string_view report,
                                      std::string_view key) {
  std::vector<std::string> values;
  const std::string prefix = std::string{key} + "=";
  std::istringstream lines{std::string{report}};
  for (std::string line; std::getline(lines, line);) {
    if (line.starts_with(prefix))
      values.push_back(line.substr(prefix.size()));
  }
  return values;
}

// A `reading=` line: the data source, the text, the quality, the value.
struct ReportedReading {
  std::string data_source;
  std::string text;
  int32_t quality = -1;
  std::optional<double> value;
};

std::optional<ReportedReading> ParseReportedReading(std::string_view line) {
  std::vector<std::string> fields;
  std::istringstream input{std::string{line}};
  for (std::string field; std::getline(input, field, '\t');)
    fields.push_back(field);
  if (fields.size() != 4)
    return std::nullopt;
  ReportedReading reading{.data_source = fields[0], .text = fields[1]};
  try {
    reading.quality = std::stoi(fields[2]);
    if (!fields[3].empty())
      reading.value = std::stod(fields[3]);
  } catch (const std::exception&) {
    return std::nullopt;
  }
  return reading;
}

// The client_qt process, signed in to `opcua_host` as `user` (empty:
// anonymously) over a SignAndEncrypt endpoint, having trusted
// `server_certificate` (PEM) as an operator who answered the client's trust
// prompt would have; its data directory -- and so its public folder -- at
// `data_dir`.
class GuiClient {
 public:
  // `connections` is the Connections list (services/connection_manager.h)
  // the client reads at sign-in, `also_trusted` the certificates of the
  // servers it names, `readings` how many of the schematic's bindings the
  // Display menu check waits to read, `table_rows` how many rows of the
  // Table views the client restored it waits to read, and `alarms`, when not
  // zero, how many events its alarms check waits to hold and acknowledge
  // (--test-alarms-file; read with alarms()).
  GuiClient(const std::filesystem::path& workdir,
            const std::filesystem::path& data_dir,
            const std::string& opcua_host,
            const std::string& user,
            const std::filesystem::path& server_certificate,
            boost::json::array connections = {},
            const std::vector<std::filesystem::path>& also_trusted = {},
            size_t readings = 1,
            size_t table_rows = 0,
            size_t alarms = 0)
      : workdir_{workdir},
        report_file_{workdir / "display-menu.txt"},
        alarms_file_{workdir / "alarms.txt"},
        status_file_{workdir / "client-status.txt"} {
    std::filesystem::create_directories(workdir_ / "ClientProcess");
    std::filesystem::create_directories(workdir_ / "ClientPki" / "trusted");
    std::filesystem::copy_file(
        server_certificate,
        workdir_ / "ClientPki" / "trusted" / "ServerCertificate.pem");
    for (size_t i = 0; i < also_trusted.size(); ++i) {
      std::filesystem::copy_file(
          also_trusted[i], workdir_ / "ClientPki" / "trusted" /
                               ("OtherServer" + std::to_string(i) + ".pem"));
    }
    boost::json::object settings{
        {"ServerType", "OpcUa"},
        {"Host:OpcUa", opcua_host},
        {"User", user},
        {"Password", std::string{client::test::FixturePassword(user)}},
        {"AutoLogin", true},
        // SignAndEncrypt only: the client refuses a None endpoint and an
        // untrusted certificate (docs/ops/e2e-client-server.md,
        // Connect_UntrustedServerCertificateIsRefused), so signing in at all
        // proves the session was encrypted to this server.
        {"SecurityMode", "SignAndEncrypt"},
        {"OpcUaPkiDirectory", (workdir_ / "ClientPki").string()},
    };
    if (!connections.empty()) {
      // The settings store keeps the list as JSON text (kConnectionsSetting).
      settings["Connections"] = boost::json::serialize(connections);
    }
    std::ofstream{workdir_ / "client-settings.json"}
        << boost::json::serialize(settings);

    const std::filesystem::path exe{SCADA_E2E_CLIENT_EXE};
    std::vector<std::string> args = {
        "--test-settings-file=" + (workdir_ / "client-settings.json").string(),
        "--test-status-file=" + status_file_.string(),
        "--test-log-dir=" + (workdir_ / "ClientLogs").string(),
        "--test-data-dir=" + data_dir.string(),
        "--test-display-menu-file=" + report_file_.string(),
        "--test-display-menu-readings=" + std::to_string(readings),
        "--test-display-menu-table-rows=" + std::to_string(table_rows)};
    if (alarms != 0) {
      args.push_back("--test-alarms-file=" + alarms_file_.string());
      args.push_back("--test-alarms-count=" + std::to_string(alarms));
    }
    // SCADA_DISPLAY_RUNTIME, set by the fixture, is inherited.
    LaunchProcess(exe, args, exe.parent_path(), job_, child_,
                  {{"QT_QPA_PLATFORM", "offscreen"}},
                  workdir_ / "ClientProcess");
  }

  ~GuiClient() {
    if (child_.IsRunning())
      ForceTerminate(child_);
    job_.Terminate();
  }

  GuiClient(const GuiClient&) = delete;
  GuiClient& operator=(const GuiClient&) = delete;

  // Waits for the Display menu report; empty if the client wrote none.
  std::string WaitForReport(std::chrono::milliseconds timeout) {
    WaitUntil(
        [this] {
          return std::filesystem::exists(report_file_) || !child_.IsRunning();
        },
        timeout);
    return ReadTextFile(report_file_);
  }

  std::string status() const { return ReadTextFile(status_file_); }

  // The alarms check's latest report: "running", "done" or "timeout", then
  // one `event<TAB>server<TAB>acked|unacked<TAB>message` line per event.
  std::string alarms() const { return ReadTextFile(alarms_file_); }

  bool running() const { return child_.IsRunning(); }

  // The last `max_chars` of everything the client logged and printed.
  std::string LogTail(size_t max_chars) const {
    std::string text;
    for (const std::filesystem::path dir :
         {workdir_ / "ClientLogs", workdir_ / "ClientProcess"}) {
      std::error_code ec;
      for (const auto& entry : std::filesystem::directory_iterator{dir, ec}) {
        if (entry.is_regular_file())
          text += "== " + entry.path().filename().string() + "\n" +
                  ReadTextFile(entry.path());
      }
    }
    return text.size() > max_chars ? text.substr(text.size() - max_chars)
                                   : text;
  }

 private:
  const std::filesystem::path workdir_;
  const std::filesystem::path report_file_;
  const std::filesystem::path alarms_file_;
  const std::filesystem::path status_file_;
  JobObject job_;
  ChildProcess child_;
};

class ForeignDisplayE2eTest : public ::testing::Test {
 protected:
  void SetUp() override {
    if (const std::string missing = MissingPaths(); !missing.empty()) {
      GTEST_SKIP() << "this build cannot run the foreign display check; "
                      "re-configure naming:"
                   << missing;
    }
    // The library the configure named, before the first display opens:
    // DisplayRuntime loads once per process.
#ifdef _WIN32
    _putenv_s("SCADA_DISPLAY_RUNTIME", SCADA_DISPLAY_RUNTIME_UNDER_TEST);
#else
    ::setenv("SCADA_DISPLAY_RUNTIME", SCADA_DISPLAY_RUNTIME_UNDER_TEST,
             /*overwrite=*/1);
#endif
    workdir_ = temp_dir_.path();
    std::filesystem::create_directories(workdir_ / "server");
    std::filesystem::create_directories(workdir_ / "designer");
  }

  // Steps 1 and 2 of both cases: the Designer binds Plant.Setpoint on
  // `server` into the first shape of the client's fixture display and saves
  // it as `vds`, and the binding it stored is checked to name the node by its
  // namespace URI; then a write moves the value to kLiveValue. Leaves the
  // braced binding in `binding`.
  void BindAndMoveTheValue(const ForeignServer& server,
                           const std::filesystem::path& vds,
                           std::string& binding) {
    int probe_exit = -1;
    const std::string probe_output =
        RunDesignerBind(server.endpoint_url(), kBoundObjectPath,
                        std::filesystem::path{SCADA_E2E_DISPLAY_TEMPLATE}, vds,
                        workdir_ / "designer", probe_exit);
    ASSERT_EQ(probe_exit, 0) << probe_output;
    ASSERT_TRUE(std::filesystem::exists(vds)) << probe_output;

    // The trust question showed the fixture's own certificate, so trusting
    // it trusted this server and no other.
    const std::string fingerprint = server.fingerprint();
    ASSERT_FALSE(fingerprint.empty());
    EXPECT_NE(probe_output.find("new certificate for 127.0.0.1\nSHA-256 " +
                                fingerprint + "\n"),
              std::string::npos)
        << "expected the fingerprint " << fingerprint << ":\n"
        << probe_output;
    // The binding ran over the session the Tags dock opens: the secure
    // channel open62541 negotiated is Basic256Sha256 SignAndEncrypt.
    EXPECT_NE(probe_output.find("security SignAndEncrypt " +
                                std::string{kBasic256Sha256} + "\n"),
              std::string::npos)
        << probe_output;

    // The reference the Designer stored names the node by its namespace URI,
    // never by an index one session handed out.
    std::smatch bound;
    ASSERT_TRUE(
        std::regex_search(probe_output, bound, std::regex{R"(bound (\S+))"}))
        << probe_output;
    binding = bound[1];
    EXPECT_NE(binding.find(std::string{"nsu="} +
                           std::string{kForeignNamespaceUri} + ";"),
              std::string::npos)
        << binding;
    EXPECT_FALSE(std::regex_search(binding, std::regex{R"(\bNS\d+\.)"}))
        << binding;
    EXPECT_EQ(binding.find("ns="), std::string::npos) << binding;

    // Something on the plant moves the value, over the encrypted endpoint.
    ClientConnection writer;
    ASSERT_TRUE(writer.Connect(server.endpoint_url(), {},
                               ServerSecurity(server, "writer")));
    const scada::NodeId node =
        writer.Resolve(std::string_view{binding}.substr(1, binding.size() - 2));
    ASSERT_FALSE(node.is_null()) << binding;
    ASSERT_TRUE(writer.Write(node, scada::Variant{kLiveValue}));
  }

  // EncryptedSecurity for a client of `server` named `name`, its PKI in the
  // scratch directory.
  scada::SessionSecuritySettings ServerSecurity(const ForeignServer& server,
                                                std::string_view name) {
    return EncryptedSecurity(workdir_ / (std::string{name} + "-pki"),
                             "urn:telecontrol:scada:e2e",
                             server.certificate_pem());
  }

  // Checks that open62541 activated at least `minimum` sessions and every
  // one of them over SignAndEncrypt, the Designer's with its user name over
  // Basic256Sha256 -- so no leg of the check fell back to Security None.
  void ExpectEveryActivatedSessionEncrypted(const ForeignServer& server,
                                            size_t minimum) {
    const std::vector<std::string> sessions = server.activated_sessions();
    std::string listed;
    for (const std::string& session : sessions)
      listed += "\n  " + session;
    RecordProperty("activated_sessions", listed);
    EXPECT_GE(sessions.size(), minimum) << "sessions:" << listed;
    for (const std::string& session : sessions) {
      EXPECT_TRUE(session.starts_with("SignAndEncrypt "))
          << "an unencrypted session:" << listed;
    }
    EXPECT_THAT(sessions,
                testing::Contains("SignAndEncrypt " +
                                  std::string{kBasic256Sha256} + " username"))
        << "the Designer's session:" << listed;
  }

  // The certificate the server fixture gives every tier, which a proxy
  // launched from it presents on its own endpoint.
  static std::filesystem::path TierCertificate() {
    return std::filesystem::path{SCADA_E2E_SERVER_FIXTURE_DIR} /
           "Certificates" / "ServerCertificate.pem";
  }

  // A scada-proxy whose only downstream is `server`, configured as a
  // deployment names a foreign downstream: an endpoint, and the security the
  // link must have -- SignAndEncrypt, the proxy's own certificate, and
  // open62541's certificate trusted
  // (scada::server::ReadSessionSecuritySettings). Its own endpoint presents
  // TierCertificate() and offers Basic256Sha256 SignAndEncrypt. Null, with a
  // failure recorded, if it does not listen.
  std::unique_ptr<ServerTier> LaunchProxy(const ForeignServer& server) {
    auto proxy = std::make_unique<ServerTier>(ServerProcessContext{
        .server_exe =
            std::filesystem::path{SCADA_E2E_FOREIGN_DISPLAY_PROXY_EXE},
        .fixture_dir = SCADA_E2E_SERVER_FIXTURE_DIR,
        .settings_template = SCADA_E2E_SERVER_SETTINGS_TEMPLATE,
        .configuration_base_sql = SCADA_E2E_CONFIGURATION_BASE_SQL,
        .configuration_fixture_sql = SCADA_E2E_CONFIGURATION_FIXTURE_SQL,
        .sqlite_exe =
            std::filesystem::path{SCADA_E2E_FOREIGN_DISPLAY_SQLITE3_EXE},
        .configure_license =
            [](boost::json::object& server_json, const std::filesystem::path&) {
              ConfigureSignedLicenseFromEnv(server_json);
            },
    });
    proxy->AllocatePorts(ports_);
    const scada::SessionSecuritySettings link = EncryptedSecurity(
        workdir_ / "proxy-link-pki", "urn:telecontrol:scada:e2e:proxy",
        server.certificate_pem());
    if (link.client_certificate_path.empty()) {
      ADD_FAILURE() << "no certificate for the proxy's link";
      return nullptr;
    }
    boost::json::array servers{boost::json::object{
        {"endpoint", server.endpoint_url()},
        {"security",
         boost::json::object{
             {"mode", "signAndEncrypt"},
             {"client_certificate", link.client_certificate_path},
             {"client_private_key", link.client_private_key_path},
             {"trusted_certificates_dir", link.trusted_certificates_dir},
             {"rejected_certificates_dir", link.rejected_certificates_dir},
         }}}};
    proxy->Launch(ServerTier::Options{
        .configure =
            [&servers](boost::json::object& json) {
              ConfigureProxyRole(
                  json, ProxyRoleOptions{
                            .aggregation_servers = &servers,
                            .service_name = "scada-e2e-foreign-display",
                        });
            },
        .extra_config_sql = std::string{kStripDataItemRowsSql},
    });
    if (!proxy->WaitListening()) {
      ADD_FAILURE() << "the proxy did not listen; see " << proxy->LogDir();
      proxy->PreserveWorkspace();
      return nullptr;
    }
    return proxy;
  }

  // What the operator does by hand for decision B: copy the display into the
  // public folder. With --test-data-dir the public folder is that directory.
  std::filesystem::path PublishToThePublicFolder(
      const std::filesystem::path& vds) {
    const std::filesystem::path data_dir = workdir_ / "ClientData";
    std::filesystem::create_directories(data_dir);
    std::filesystem::copy_file(
        vds, data_dir / (std::string{kPublicFileStem} + ".vds"));
    return data_dir;
  }

  // Steps 4 to 7 of the client_qt cases: the report says the client listed
  // the public file, opened it as a Vidicon display, and its schematic was
  // given `binding` = kLiveValue with Good quality, from a session to
  // `expected_session` ("<host:port>\t<scada | foreign>").
  void ExpectTheDisplayMenuShowsTheValue(GuiClient& client,
                                         const std::string& binding,
                                         const std::string& expected_session) {
    const std::string report = client.WaitForReport(Timeout(120s));
    RecordProperty("report", report);
    // The scratch directory goes with the test, so a failure carries the
    // client's own account of the run.
    const auto context = [&] {
      return "client status '" + client.status() + "'; report:\n" + report +
             "\nclient log tail:\n" + client.LogTail(4000);
    };

    ASSERT_FALSE(report.empty()) << context();
    EXPECT_THAT(ReportValues(report, "session"),
                testing::ElementsAre(expected_session))
        << context();
    EXPECT_THAT(ReportValues(report, "row"),
                testing::Contains(std::string{kPublicFileStem}))
        << context();
    EXPECT_THAT(ReportValues(report, "opened-view"),
                testing::ElementsAre("VidiconDisplay"))
        << context();
    EXPECT_THAT(ReportValues(report, "data-source"), testing::Contains(binding))
        << context();

    const std::vector<std::string> readings = ReportValues(report, "reading");
    ASSERT_EQ(readings.size(), 1u) << context();
    const std::optional<ReportedReading> reading =
        ParseReportedReading(readings.front());
    ASSERT_TRUE(reading) << readings.front();
    EXPECT_EQ(reading->data_source, binding);
    EXPECT_EQ(reading->quality, 0) << context();
    ASSERT_TRUE(reading->value) << context();
    EXPECT_DOUBLE_EQ(*reading->value, kLiveValue) << context();
    EXPECT_NE(report.find("display-menu: ok"), std::string::npos) << context();
  }

  AppEnvironment app_env_;
  scada::ScopedTempDir temp_dir_{"client_foreign_display_e2e"};
  PortPool ports_;
  std::filesystem::path workdir_;
};

// The plan's end-to-end check. The Designer binds Plant.Setpoint on open62541
// into a display and saves it; the client opens that file against open62541
// and against a scada-proxy aggregating it, and shows the value this test
// wrote both times.
TEST_F(ForeignDisplayE2eTest,
       ADesignerBoundDisplayShowsTheSameValueDirectAndThroughTheProxy) {
  ForeignServer server{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                       ports_.Allocate(), workdir_ / "server"};
  ASSERT_TRUE(server.started())
      << "open62541 did not start; see " << workdir_ / "server";

  if (LicensePath().empty())
    GTEST_SKIP() << kNoLicenceForTheProxy;
  ASSERT_TRUE(std::filesystem::exists(LicensePath()))
      << "SCADA_SERVER_LICENSE_FILE names no file: " << LicensePath();

  // 1, 2. The Designer binds the object and saves the display; the value
  // moves.
  const std::filesystem::path vds = workdir_ / "foreign.vds";
  std::string binding;
  BindAndMoveTheValue(server, vds, binding);
  ASSERT_FALSE(HasFatalFailure());

  // 3. The client opens the display against open62541.
  Shown direct;
  {
    ClientConnection client;
    const scada::Status connected = client.Connect(
        server.endpoint_url(), {}, ServerSecurity(server, "direct"));
    ASSERT_TRUE(connected) << ::ToString(connected);
    direct = OpenDisplay(client, vds, binding);
  }
  EXPECT_THAT(direct.data_sources, testing::Contains(binding));
  EXPECT_TRUE(direct.shape_found)
      << "no shape in the opened display is bound to " << binding;
  ASSERT_TRUE(direct.reading && direct.reading->value)
      << "direct: " << Describe(direct.reading);
  EXPECT_DOUBLE_EQ(*direct.reading->value, kLiveValue)
      << "direct: " << Describe(direct.reading);

  // 4. And against a scada-proxy aggregating it.
  std::unique_ptr<ServerTier> proxy = LaunchProxy(server);
  ASSERT_TRUE(proxy);

  Shown proxied;
  {
    ClientConnection client;
    // Over the proxy's own SignAndEncrypt endpoint, trusting the certificate
    // the server fixture gives every tier.
    const scada::Status connected = client.Connect(
        proxy->OpcUaUrl(), u"root",
        EncryptedSecurity(workdir_ / "proxy-client-pki",
                          "urn:telecontrol:scada:e2e", TierCertificate()));
    ASSERT_TRUE(connected) << ::ToString(connected);
    // The downstream link comes up after the proxy listens; the binding
    // resolving is the condition, which OpenDisplay waits for.
    proxied = OpenDisplay(client, vds, binding);
  }
  // A reading without a value is a failure too: keep the proxy's logs.
  if (HasFailure() || !proxied.reading || !proxied.reading->value)
    proxy->PreserveWorkspace();
  EXPECT_THAT(proxied.data_sources, testing::Contains(binding));
  EXPECT_TRUE(proxied.shape_found);
  ASSERT_TRUE(proxied.reading && proxied.reading->value)
      << "through the proxy: " << Describe(proxied.reading) << "; see "
      << proxy->LogDir();

  // The same live value both times.
  RecordProperty("binding", binding);
  RecordProperty("direct", Describe(direct.reading));
  RecordProperty("proxied", Describe(proxied.reading));
  EXPECT_DOUBLE_EQ(*proxied.reading->value, *direct.reading->value);
  EXPECT_EQ(proxied.reading->text, direct.reading->text);
  proxy->Terminate();

  // Every session open62541 saw ran over SignAndEncrypt: the Designer's, the
  // writer's, the direct client's and the proxy's link -- at least four.
  ExpectEveryActivatedSessionEncrypted(server, 4);
}

// Decision B, through the client itself. The Designer-bound display is
// copied into the client's public folder before sign-in; client_qt signs in
// to open62541 through its own login, lists the file in the main window's
// Display menu, and opening that row shows the live value on the schematic,
// quality Good.
TEST_F(ForeignDisplayE2eTest,
       TheDisplayMenuOpensADesignerBoundDisplayInTheClient) {
  ForeignServer server{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                       ports_.Allocate(), workdir_ / "server"};
  ASSERT_TRUE(server.started())
      << "open62541 did not start; see " << workdir_ / "server";

  const std::filesystem::path vds = workdir_ / "foreign.vds";
  std::string binding;
  BindAndMoveTheValue(server, vds, binding);
  ASSERT_FALSE(HasFatalFailure());

  const std::filesystem::path data_dir = PublishToThePublicFolder(vds);

  const std::string host =
      server.endpoint_url().substr(std::string_view{"opc.tcp://"}.size());
  GuiClient client{workdir_ / "client", data_dir, host, /*user=*/"",
                   server.certificate_pem()};
  // Signed in to open62541 itself: its NamespaceArray is not ours.
  ExpectTheDisplayMenuShowsTheValue(client, binding, host + "\tforeign");

  // The Designer's, the writer's and client_qt's sessions, all encrypted.
  ExpectEveryActivatedSessionEncrypted(server, 3);
}

// The same, signed in to a scada-proxy aggregating open62541: what an
// operator whose workstation points at the deployment's proxy does. The
// public folder is the workstation's own on every backend (FileCache scans
// it; the Files tier reaches it only by a download from the Files pane), so
// the operator copies the display in exactly as on a direct session. The
// proxy appends the foreign namespace after its own, so the index the
// Designer's session saw is not the one this session sees -- the stored
// `nsu=` is what still finds the node.
TEST_F(ForeignDisplayE2eTest,
       TheDisplayMenuOpensADesignerBoundDisplayThroughTheProxy) {
  ForeignServer server{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                       ports_.Allocate(), workdir_ / "server"};
  ASSERT_TRUE(server.started())
      << "open62541 did not start; see " << workdir_ / "server";
  if (LicensePath().empty())
    GTEST_SKIP() << kNoLicenceForTheProxy;
  ASSERT_TRUE(std::filesystem::exists(LicensePath()))
      << "SCADA_SERVER_LICENSE_FILE names no file: " << LicensePath();

  const std::filesystem::path vds = workdir_ / "foreign.vds";
  std::string binding;
  BindAndMoveTheValue(server, vds, binding);
  ASSERT_FALSE(HasFatalFailure());

  std::unique_ptr<ServerTier> proxy = LaunchProxy(server);
  ASSERT_TRUE(proxy);

  const std::filesystem::path data_dir = PublishToThePublicFolder(vds);

  // The client is given the proxy's endpoint and nothing else, signs in as
  // the fixture's administrator over SignAndEncrypt, and trusts only the
  // proxy's certificate -- open62541's is a different one, so the session
  // cannot have been to open62541.
  const std::string host =
      proxy->OpcUaUrl().substr(std::string_view{"opc.tcp://"}.size());
  GuiClient client{workdir_ / "client", data_dir, host, /*user=*/"root",
                   TierCertificate()};
  // The session is to the proxy's port, and its NamespaceArray is ours.
  // Only a third-party server is behind this proxy, so to the client it is a
  // foreign server too (scada::model::ClassifyServer).
  ExpectTheDisplayMenuShowsTheValue(client, binding, host + "\tforeign");
  if (HasFailure())
    proxy->PreserveWorkspace();
  proxy->Terminate();

  // open62541 saw the Designer's, the writer's and the proxy link's
  // sessions, all encrypted; client_qt never reached it directly.
  ExpectEveryActivatedSessionEncrypted(server, 3);
}

// The client's data path with two server connections, as ClientApplication
// builds it for multi-server (docs/product/qt-client-multi-server.md, phase
// 3): one namespace table every connection shares, the router in front, the
// primary signed in directly and the other through the ConnectionManager.
class TwoServerClient {
 public:
  TwoServerClient()
      : transport_factory_{transport::CreateTransportFactory()},
        primary_{std::make_shared<MasterDataServices>(io_.get_executor())} {
    routing_.AddConnection(scada::kPrimaryConnection, primary_->as_services());
  }

  ~TwoServerClient() {
    timed_data_service_.reset();
    node_service_.reset();
    events_.reset();
    fetchers_.clear();
    if (manager_)
      RunAwaitable(io_, [this] { return manager_->DisconnectAll(); });
    RunAwaitable(io_, [this] { return primary_->Disconnect(); });
  }

  TwoServerClient(const TwoServerClient&) = delete;
  TwoServerClient& operator=(const TwoServerClient&) = delete;

  // Signs the primary in to `primary_url`, then the ConnectionManager in to
  // `second`. Returns the primary's status; the second's is in states().
  // With `second_later`, the second is only registered here and signed in by
  // ConnectSecond, as client_qt signs its other servers in after its views
  // may have asked for their nodes.
  scada::Status Connect(const std::string& primary_url,
                        scada::SessionSecuritySettings primary_security,
                        ConnectionDefinition second,
                        scada::SessionSecuritySettings second_security,
                        bool second_later = false) {
    primary_->SetServices(CreateServices(scada::kPrimaryConnection));
    scada::Status status{scada::StatusCode::Bad};
    RunAwaitable(io_, [&]() -> Awaitable<void> {
      status = co_await primary_->ConnectStatus(scada::SessionConnectParams{
          .connection_string = primary_url, .security = primary_security});
    });
    manager_ = std::make_unique<ConnectionManager>(ConnectionManagerContext{
        .executor_ = io_.get_executor(),
        .namespace_table_ = table_,
        .routing_ = routing_,
        .create_services_ = [this](scada::ConnectionId id)
            -> std::optional<DataServices> { return CreateServices(id); },
        .security_settings_ =
            [second_security](const ConnectionDefinition&) {
              return second_security;
            }});
    // As ClientApplication does: a node asked for before its server was up
    // loads when it connects.
    retry_connection_ = manager_->SubscribeStateChanged([this] {
      if (node_service_)
        node_service_->RetryDisconnectedFetches();
    });
    if (second_later) {
      // Registered now, signed in by ConnectSecond, as ClientApplication does.
      manager_->SetDefinitions({std::move(second)});
      return status;
    }
    RunAwaitable(io_,
                 [&] { return manager_->ConnectAll({std::move(second)}); });
    return status;
  }

  // Signs in the second server that Connect(..., second_later) held back,
  // without waiting for it: its sign-in runs on the client's executor.
  void ConnectSecond() {
    CoSpawn(io_.get_executor(), [this]() -> Awaitable<void> {
      co_await manager_->SignInPending();
    });
  }

  // The alarm list as EventModule builds it: the primary's fetcher, then one
  // per other server once it is ready, its event ids tagged by its id.
  // Returns whether every server's fetcher is in.
  bool SyncEvents() {
    if (!events_) {
      events_ = std::make_unique<MultiNodeEventProvider>();
      AddFetcher(scada::kPrimaryConnection, primary_->as_services());
    }
    bool all = true;
    for (const ConnectionManager::State& state : manager_->states()) {
      if (fetchers_.contains(state.id))
        continue;
      if (!state.ready) {
        all = false;
        continue;
      }
      AddFetcher(state.id, manager_->ServicesOf(state.id));
    }
    return all;
  }

  MultiNodeEventProvider& events() { return *events_; }

  // The node and timed-data services over the router, as ClientApplication
  // builds them: a `{nsu=…}` reference resolves on the primary, a
  // `{svu=…;nsu=…}` one on the server it names (phase 4).
  TimedDataService& timed_data_service() {
    if (!timed_data_service_) {
      const AnyExecutor executor{io_.get_executor()};
      scada::services services = routing_.as_services();
      services.monitored_item_executor = executor;
      node_service_ = CreateNodeService(NodeServiceContext{
          .executor_ = executor,
          .session_service_ = *services.session_service,
          .attribute_service_ = *services.attribute_service,
          .view_service_ = *services.view_service,
          .monitored_item_service_ = *services.monitored_item_service,
          .method_service_ = *services.method_service,
          .scada_client_ = scada::client{services}});
      ClientAliases aliases =
          CreateAliasResolver(executor, scada::client{services}, *node_service_,
                              services.session_service);
      timed_data_service_ = CreateTimedDataService(CoroutineTimedDataContext{
          .executor_ = executor,
          .alias_resolver_ = std::move(aliases.resolve),
          .node_service_ = *node_service_,
          .history_service_ =
              std::shared_ptr<scada::HistoryService>{std::shared_ptr<void>{},
                                                     &routing_},
          .node_event_provider_ = node_event_provider_,
          .namespace_index_for_uri_ = [this](std::string_view uri)
              -> std::optional<scada::NamespaceIndex> {
            return table_->GetOrAdd(scada::kPrimaryConnection, uri);
          },
          .namespace_index_for_server_uri_ = [this](std::string_view server_uri,
                                                    std::string_view uri)
              -> std::optional<scada::NamespaceIndex> {
            return table_->GetOrAdd(manager_->ConnectionIdFor(server_uri), uri);
          },
          .expand_short_names_ = std::move(aliases.expand_short_names)});
    }
    return *timed_data_service_;
  }

  ConnectionManager& manager() { return *manager_; }
  AnyExecutor executor() { return io_.get_executor(); }
  RoutingDataServices& routing() { return routing_; }
  scada::ConnectionNamespaceTable& table() { return *table_; }

  std::vector<scada::DataValue> Read(std::vector<scada::ReadValueId> inputs) {
    std::vector<scada::DataValue> values;
    RunAwaitable(io_, [&]() -> Awaitable<void> {
      auto result = co_await routing_.Read({}, std::move(inputs));
      if (result.ok())
        values = std::move(*result);
    });
    return values;
  }

  std::vector<scada::ReferenceDescription> Browse(const scada::NodeId& node) {
    std::vector<scada::ReferenceDescription> references;
    RunAwaitable(io_, [&]() -> Awaitable<void> {
      auto result = co_await routing_.Browse(
          {},
          {{.node_id = node, .direction = scada::BrowseDirection::Forward}});
      if (result.ok() && !result->empty())
        references = std::move(result->front().references);
    });
    return references;
  }

  // Subscribes to `node`'s value through the router and runs until it reads
  // `expected` or the time is up; returns the last value seen.
  std::optional<double> Watch(const scada::NodeId& node, double expected) {
    scada::LegacyMonitoredItemAdapter adapter{io_.get_executor(), routing_};
    std::optional<double> latest;
    auto item = adapter.CreateMonitoredItem({.node_id = node}, {});
    if (!item)
      return std::nullopt;
    item->Subscribe(
        scada::DataChangeHandler{[&](const scada::DataValue& value) {
          if (value.status_code == scada::StatusCode::Good)
            latest = value.value.get_or(0.0);
        }});
    RunUntil([&] { return latest == expected; }, Timeout(30s));
    return latest;
  }

  template <class Done>
  bool RunUntil(Done done, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!done()) {
      if (std::chrono::steady_clock::now() >= deadline)
        return false;
      io_.restart();
      io_.run_for(20ms);
    }
    return true;
  }

 private:
  void AddFetcher(scada::ConnectionId id, scada::services services) {
    services.monitored_item_executor = io_.get_executor();
    std::shared_ptr<EventFetcher> fetcher =
        EventFetcherBuilder{
            .executor_ = io_.get_executor(),
            .logger_ = std::make_shared<BoostLogger>(LOG_NAME("E2eEvents")),
            .services_ = services,
            .event_id_tag_ = static_cast<scada::EventId>(id) << 56}
            .Build();
    if (!fetcher)
      return;
    fetchers_[id] = fetcher;
    events_->AddProvider(id, std::move(fetcher));
  }

  DataServices CreateServices(scada::ConnectionId id) {
    return scada::opcua_bridge::CreateRemappingClientDataServices(
        std::make_shared<opcua::ClientSession>(io_.get_executor(),
                                               *transport_factory_),
        table_, id);
  }

  boost::asio::io_context io_;
  std::shared_ptr<transport::TransportFactory> transport_factory_;
  std::shared_ptr<scada::ConnectionNamespaceTable> table_ =
      std::make_shared<scada::ConnectionNamespaceTable>(
          scada::model::GetCanonicalNamespaceUris());
  RoutingDataServices routing_{io_.get_executor(), table_};
  std::shared_ptr<MasterDataServices> primary_;
  std::unique_ptr<ConnectionManager> manager_;
  boost::signals2::scoped_connection retry_connection_;
  std::map<scada::ConnectionId, std::shared_ptr<EventFetcher>> fetchers_;
  std::unique_ptr<MultiNodeEventProvider> events_;
  testing::NiceMock<MockNodeEventProvider> node_event_provider_;
  std::shared_ptr<NodeService> node_service_;
  std::unique_ptr<TimedDataService> timed_data_service_;
};

// Two installs of one vendor's server: the same namespace URIs, the same
// ApplicationUri, the same NodeIds. Through one client each is still itself.
TEST_F(ForeignDisplayE2eTest, TwoServersWithTheSameNamespacesEachKeepTheirOwn) {
  std::filesystem::create_directories(workdir_ / "server-b");
  ForeignServer a{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server"};
  ForeignServer b{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server-b"};
  ASSERT_TRUE(a.started()) << "see " << workdir_ / "server";
  ASSERT_TRUE(b.started()) << "see " << workdir_ / "server-b";

  // A different value on each, written straight to each server.
  const std::string setpoint = std::string{"nsu="} +
                               std::string{kForeignNamespaceUri} +
                               ";s=Plant.Setpoint";
  for (auto [server, value, name] :
       {std::tuple{&a, 11.0, "writer-a"}, std::tuple{&b, 22.0, "writer-b"}}) {
    ClientConnection writer;
    ASSERT_TRUE(writer.Connect(server->endpoint_url(), {},
                               ServerSecurity(*server, name)));
    const scada::NodeId node = writer.Resolve(setpoint);
    ASSERT_FALSE(node.is_null());
    ASSERT_TRUE(writer.Write(node, scada::Variant{value}));
  }

  TwoServerClient client;
  ASSERT_TRUE(
      client.Connect(a.endpoint_url(), ServerSecurity(a, "client-a"),
                     ConnectionDefinition{.display_name = u"Plant B",
                                          .server_uri = "urn:e2e:plant-b",
                                          .endpoint = b.endpoint_url()},
                     ServerSecurity(b, "client-b")));
  const std::optional<scada::ConnectionId> second =
      client.manager().FindByServerUri("urn:e2e:plant-b");
  ASSERT_TRUE(second.has_value());
  ASSERT_TRUE(client.RunUntil(
      [&] {
        const auto states = client.manager().states();
        return !states.empty() && states[0].connected;
      },
      Timeout(30s)))
      << "the second server did not sign in";

  // The same URI is two local namespaces, one per server.
  const std::optional<scada::NamespaceIndex> a_ns =
      client.table().Find(scada::kPrimaryConnection, kForeignNamespaceUri);
  const std::optional<scada::NamespaceIndex> b_ns =
      client.table().Find(*second, kForeignNamespaceUri);
  ASSERT_TRUE(a_ns && b_ns);
  EXPECT_NE(*a_ns, *b_ns);
  const scada::NodeId a_node{scada::String{"Plant.Setpoint"}, *a_ns};
  const scada::NodeId b_node{scada::String{"Plant.Setpoint"}, *b_ns};

  // One Read, split between the servers, each value its own server's.
  const std::vector<scada::DataValue> values =
      client.Read({{.node_id = a_node}, {.node_id = b_node}});
  ASSERT_EQ(values.size(), 2u);
  EXPECT_DOUBLE_EQ(values[0].value.get_or(0.0), 11.0);
  EXPECT_DOUBLE_EQ(values[1].value.get_or(0.0), 22.0);

  // A subscription through the router reaches the second server.
  EXPECT_EQ(client.Watch(b_node, 22.0), 22.0);

  // The second server is a root, and browsing it browses that server.
  const std::vector<scada::ReferenceDescription> roots =
      client.Browse(scada::NodeId{scada::id::RootFolder});
  const scada::NodeId root = client.routing().ServerRootOf(*second);
  EXPECT_TRUE(std::ranges::any_of(
      roots, [&](const auto& reference) { return reference.node_id == root; }));
  const std::vector<scada::ReferenceDescription> below = client.Browse(root);
  EXPECT_TRUE(std::ranges::any_of(below, [&](const auto& reference) {
    return reference.node_id.namespace_index() == *b_ns;
  })) << "Plant should be under the second server's root";
  EXPECT_TRUE(std::ranges::none_of(below, [&](const auto& reference) {
    return reference.node_id.namespace_index() == *a_ns;
  }));
}

// Each server's alarm reaches the one alarm list, and acknowledging each
// there acknowledges it on its own server and on no other
// (docs/product/qt-client-multi-server.md, phase 5).
TEST_F(ForeignDisplayE2eTest, TwoServersAlarmsJoinOneListEachAckedOnItsOwn) {
  std::filesystem::create_directories(workdir_ / "server-b");
  ForeignServer a{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server", workdir_ / "alarm-a"};
  ForeignServer b{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server-b",
                  workdir_ / "alarm-b"};
  ASSERT_TRUE(a.started()) << "see " << workdir_ / "server";
  ASSERT_TRUE(b.started()) << "see " << workdir_ / "server-b";

  TwoServerClient client;
  ASSERT_TRUE(
      client.Connect(a.endpoint_url(), ServerSecurity(a, "client-a"),
                     ConnectionDefinition{.display_name = u"Plant B",
                                          .server_uri = "urn:e2e:plant-b",
                                          .endpoint = b.endpoint_url()},
                     ServerSecurity(b, "client-b")));
  ASSERT_TRUE(
      client.RunUntil([&] { return client.SyncEvents(); }, Timeout(30s)))
      << "the second server's alarms never started";

  // The event with `message` in the merged list, if any.
  const auto find = [&](std::u16string_view message) -> const scada::Event* {
    for (const auto& [id, event] : client.events().current_events()) {
      if (event.message.text == message)
        return &event;
    }
    return nullptr;
  };

  // A fetcher subscribes after it is built. A condition raised before then
  // reaches it through the ConditionRefresh2 its event item asks for (backlog
  // 1055); each alarm is still raised again until it shows, which predates
  // that -- paced, since every raise gives the condition a new EventId, and
  // an acknowledgement carrying a superseded one is refused.
  const auto paced = [](std::chrono::steady_clock::time_point& last) {
    const auto now = std::chrono::steady_clock::now();
    if (now - last < 3s)
      return false;
    last = now;
    return true;
  };
  std::chrono::steady_clock::time_point a_raised{}, b_raised{};
  ASSERT_TRUE(client.RunUntil(
      [&] {
        if (!find(u"alarm on A") && paced(a_raised))
          a.RaiseAlarm("alarm on A");
        if (!find(u"alarm on B") && paced(b_raised))
          b.RaiseAlarm("alarm on B");
        return find(u"alarm on A") && find(u"alarm on B");
      },
      Timeout(30s)))
      << "the merged list did not get both alarms";
  const scada::EventId a_id = find(u"alarm on A")->event_id;
  const scada::EventId b_id = find(u"alarm on B")->event_id;
  EXPECT_NE(a_id, b_id);
  EXPECT_EQ(CountUnackedEvents(client.events()), 2u);

  // Acknowledged as an operator would: again if a late raise superseded the
  // EventId the first one carried.
  std::chrono::steady_clock::time_point acked_at{};
  ASSERT_TRUE(client.RunUntil(
      [&] {
        if (paced(acked_at))
          client.events().AcknowledgeEvent(b_id);
        return b.AcknowledgementCount() >= 1;
      },
      Timeout(30s)))
      << "B's alarm was not acknowledged on B";
  EXPECT_EQ(a.AcknowledgementCount(), 0u) << "acknowledging B's reached A";

  acked_at = {};
  ASSERT_TRUE(client.RunUntil(
      [&] {
        if (paced(acked_at))
          client.events().AcknowledgeEvent(a_id);
        return a.AcknowledgementCount() >= 1;
      },
      Timeout(30s)))
      << "A's alarm was not acknowledged on A";
  EXPECT_EQ(b.AcknowledgementCount(), 1u) << "acknowledging A's reached B";
  ASSERT_TRUE(client.RunUntil(
      [&] { return CountUnackedEvents(client.events()) == 0; }, Timeout(30s)));
}

// Phase 6's end check (docs/product/qt-client-multi-server.md, "What ends
// this plan", without the third server): the Designer binds one shape on
// server A and another on server B, as a second connection, into one
// display; the client signed in to both shows each shape its own server's
// value. The two servers have identical namespaces, so only the "svu=" the
// Designer wrote can tell the bindings apart.
TEST_F(ForeignDisplayE2eTest, OneDisplayBoundToTwoServersShowsBothValues) {
  std::filesystem::create_directories(workdir_ / "server-b");
  std::filesystem::create_directories(workdir_ / "designer-b");
  ForeignServer a{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server"};
  ForeignServer b{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server-b"};
  ASSERT_TRUE(a.started()) << "see " << workdir_ / "server";
  ASSERT_TRUE(b.started()) << "see " << workdir_ / "server-b";

  // Shape 0 on A, as the first connection binds it.
  const std::filesystem::path half = workdir_ / "half.vds";
  const std::filesystem::path vds = workdir_ / "two-servers.vds";
  int exit_code = -1;
  std::string output =
      RunDesignerBind(a.endpoint_url(), kBoundObjectPath,
                      std::filesystem::path{SCADA_E2E_DISPLAY_TEMPLATE}, half,
                      workdir_ / "designer", exit_code);
  ASSERT_EQ(exit_code, 0) << output;
  std::smatch bound;
  ASSERT_TRUE(std::regex_search(output, bound, std::regex{R"(bound (\S+))"}))
      << output;
  const std::string a_binding = bound[1];
  // Shape 1 on B, as another connection binds it.
  output = RunDesignerBind(b.endpoint_url(), kBoundObjectPath, half, vds,
                           workdir_ / "designer-b", exit_code,
                           {"--server-uri", "urn:e2e:plant-b", "--shape", "1"});
  ASSERT_EQ(exit_code, 0) << output;
  ASSERT_TRUE(std::regex_search(output, bound, std::regex{R"(bound (\S+))"}))
      << output;
  const std::string b_binding = bound[1];
  EXPECT_EQ(a_binding.find("svu="), std::string::npos) << a_binding;
  EXPECT_NE(b_binding.find("{svu=urn:e2e:plant-b;nsu="), std::string::npos)
      << b_binding;

  // A different value on each server.
  for (auto [server, value, name] :
       {std::tuple{&a, 11.0, "writer-a"}, std::tuple{&b, 22.0, "writer-b"}}) {
    ClientConnection writer;
    ASSERT_TRUE(writer.Connect(server->endpoint_url(), {},
                               ServerSecurity(*server, name)));
    const scada::NodeId node =
        writer.Resolve(std::string{"nsu="} + std::string{kForeignNamespaceUri} +
                       ";s=Plant.Setpoint");
    ASSERT_TRUE(writer.Write(node, scada::Variant{value}));
  }

  TwoServerClient client;
  ASSERT_TRUE(
      client.Connect(a.endpoint_url(), ServerSecurity(a, "client-a"),
                     ConnectionDefinition{.display_name = u"Plant B",
                                          .server_uri = "urn:e2e:plant-b",
                                          .endpoint = b.endpoint_url()},
                     ServerSecurity(b, "client-b")));
  ASSERT_TRUE(client.RunUntil(
      [&] {
        const auto states = client.manager().states();
        return !states.empty() && states[0].connected;
      },
      Timeout(30s)));

  const Shown on_a = OpenDisplay(client, vds, a_binding);
  ASSERT_TRUE(on_a.reading) << Describe(on_a.reading);
  ASSERT_TRUE(on_a.reading->value) << Describe(on_a.reading);
  EXPECT_DOUBLE_EQ(*on_a.reading->value, 11.0) << Describe(on_a.reading);
  const Shown on_b = OpenDisplay(client, vds, b_binding);
  ASSERT_TRUE(on_b.reading) << Describe(on_b.reading);
  ASSERT_TRUE(on_b.reading->value) << Describe(on_b.reading);
  EXPECT_DOUBLE_EQ(*on_b.reading->value, 22.0) << Describe(on_b.reading);
}

// The client itself, client_qt, signed in to one of our Servers -- a
// scada-proxy aggregating server A -- with server B in its Connections list
// (docs/product/qt-client-multi-server.md, "What ends this plan"). From the
// Display menu it opens one display whose shape 0 the Designer bound on A and
// shape 1 on B, as a second connection, and shows each its own server's value:
// A's through our Server, B's straight from B.
TEST_F(ForeignDisplayE2eTest, TheClientOnOurServerShowsAnotherServersValueToo) {
  std::filesystem::create_directories(workdir_ / "server-b");
  std::filesystem::create_directories(workdir_ / "designer-b");
  ForeignServer a{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server"};
  ForeignServer b{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server-b"};
  ASSERT_TRUE(a.started()) << "see " << workdir_ / "server";
  ASSERT_TRUE(b.started()) << "see " << workdir_ / "server-b";
  if (LicensePath().empty())
    GTEST_SKIP() << kNoLicenceForTheProxy;
  ASSERT_TRUE(std::filesystem::exists(LicensePath()))
      << "SCADA_SERVER_LICENSE_FILE names no file: " << LicensePath();

  // Shape 0 on A (its value kLiveValue), shape 1 on B as a second
  // connection, into the file the Display menu will list.
  const std::filesystem::path half = workdir_ / "half.vds";
  std::string a_binding;
  BindAndMoveTheValue(a, half, a_binding);
  ASSERT_FALSE(HasFatalFailure());
  const std::filesystem::path vds = workdir_ / "foreign.vds";
  int exit_code = -1;
  const std::string output = RunDesignerBind(
      b.endpoint_url(), kBoundObjectPath, half, vds, workdir_ / "designer-b",
      exit_code, {"--server-uri", "urn:e2e:plant-b", "--shape", "1"});
  ASSERT_EQ(exit_code, 0) << output;
  std::smatch bound;
  ASSERT_TRUE(std::regex_search(output, bound, std::regex{R"(bound (\S+))"}))
      << output;
  const std::string b_binding = bound[1];
  {
    ClientConnection writer;
    ASSERT_TRUE(
        writer.Connect(b.endpoint_url(), {}, ServerSecurity(b, "writer-b")));
    const scada::NodeId node =
        writer.Resolve(std::string{"nsu="} + std::string{kForeignNamespaceUri} +
                       ";s=Plant.Setpoint");
    ASSERT_TRUE(writer.Write(node, scada::Variant{22.0}));
  }

  std::unique_ptr<ServerTier> proxy = LaunchProxy(a);
  ASSERT_TRUE(proxy);
  const std::filesystem::path data_dir = PublishToThePublicFolder(vds);
  const std::string host =
      proxy->OpcUaUrl().substr(std::string_view{"opc.tcp://"}.size());
  GuiClient client{
      workdir_ / "client",
      data_dir,
      host,
      /*user=*/"root",
      TierCertificate(),
      boost::json::array{boost::json::object{{"name", "Plant B"},
                                             {"server_uri", "urn:e2e:plant-b"},
                                             {"endpoint", b.endpoint_url()},
                                             {"security", "sign-and-encrypt"},
                                             {"user", ""}}},
      {b.certificate_pem()},
      /*readings=*/2};

  const std::string report = client.WaitForReport(Timeout(120s));
  const auto context = [&] {
    return "client status '" + client.status() + "'; report:\n" + report +
           "\nclient log tail:\n" + client.LogTail(6000);
  };
  ASSERT_FALSE(report.empty()) << context();
  // Signed in to our Server: the proxy's port. It counts as foreign, since only
  // a third-party server is behind it (scada::model::ClassifyServer).
  EXPECT_THAT(ReportValues(report, "session"),
              testing::ElementsAre(host + "\tforeign"))
      << context();
  std::map<std::string, double> values;
  for (const std::string& line : ReportValues(report, "reading")) {
    if (const std::optional<ReportedReading> reading =
            ParseReportedReading(line);
        reading && reading->value) {
      values[reading->data_source] = *reading->value;
    }
  }
  ASSERT_TRUE(values.contains(a_binding)) << context();
  ASSERT_TRUE(values.contains(b_binding)) << context();
  EXPECT_DOUBLE_EQ(values[a_binding], kLiveValue) << context();
  EXPECT_DOUBLE_EQ(values[b_binding], 22.0) << context();
  EXPECT_NE(report.find("display-menu: ok"), std::string::npos) << context();
  if (HasFailure())
    proxy->PreserveWorkspace();
  proxy->Terminate();
}

// A server that goes away takes only its own values with it: the other
// server's keep updating (docs/product/qt-client-multi-server.md, "What ends
// this plan").
TEST_F(ForeignDisplayE2eTest, ADroppedServerTakesOnlyItsOwnValues) {
  std::filesystem::create_directories(workdir_ / "server-b");
  ForeignServer a{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server"};
  ForeignServer b{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server-b"};
  ASSERT_TRUE(a.started()) << "see " << workdir_ / "server";
  ASSERT_TRUE(b.started()) << "see " << workdir_ / "server-b";

  TwoServerClient client;
  ASSERT_TRUE(
      client.Connect(a.endpoint_url(), ServerSecurity(a, "client-a"),
                     ConnectionDefinition{.display_name = u"Plant B",
                                          .server_uri = "urn:e2e:plant-b",
                                          .endpoint = b.endpoint_url()},
                     ServerSecurity(b, "client-b")));
  const std::optional<scada::ConnectionId> second =
      client.manager().FindByServerUri("urn:e2e:plant-b");
  ASSERT_TRUE(second);
  ASSERT_TRUE(client.RunUntil(
      [&] {
        const auto states = client.manager().states();
        return !states.empty() && states[0].connected;
      },
      Timeout(30s)));
  const std::optional<scada::NamespaceIndex> a_ns =
      client.table().Find(scada::kPrimaryConnection, kForeignNamespaceUri);
  const std::optional<scada::NamespaceIndex> b_ns =
      client.table().Find(*second, kForeignNamespaceUri);
  ASSERT_TRUE(a_ns && b_ns);
  const scada::NodeId a_node{scada::String{"Plant.Setpoint"}, *a_ns};
  const scada::NodeId b_node{scada::String{"Plant.Setpoint"}, *b_ns};

  // Both watched through the router.
  scada::LegacyMonitoredItemAdapter adapter{client.executor(),
                                            client.routing()};
  std::map<std::string, scada::DataValue> latest;
  auto watch = [&](const scada::NodeId& node, std::string name) {
    auto item = adapter.CreateMonitoredItem({.node_id = node}, {});
    if (item) {
      item->Subscribe(scada::DataChangeHandler{
          [&latest, name](const scada::DataValue& value) {
            latest[name] = value;
          }});
    }
    return item;
  };
  auto a_item = watch(a_node, "a");
  auto b_item = watch(b_node, "b");
  ASSERT_TRUE(a_item && b_item);
  ASSERT_TRUE(client.RunUntil(
      [&] {
        return latest.contains("a") && latest.contains("b") &&
               latest["a"].status_code == scada::StatusCode::Good &&
               latest["b"].status_code == scada::StatusCode::Good;
      },
      Timeout(30s)))
      << "both servers' values did not arrive";

  b.Stop();
  // The client notices B is gone...
  ASSERT_TRUE(client.RunUntil(
      [&] {
        const auto states = client.manager().states();
        return !states.empty() && !states[0].connected;
      },
      Timeout(60s)))
      << "the client did not notice B stopped";
  // ...and B's value says so.
  ASSERT_TRUE(client.RunUntil(
      [&] { return !scada::IsGood(latest["b"].status_code); }, Timeout(60s)))
      << "B's value stayed good after B stopped";

  // A keeps updating.
  {
    ClientConnection writer;
    ASSERT_TRUE(
        writer.Connect(a.endpoint_url(), {}, ServerSecurity(a, "writer-a")));
    const scada::NodeId node =
        writer.Resolve(std::string{"nsu="} + std::string{kForeignNamespaceUri} +
                       ";s=Plant.Setpoint");
    ASSERT_TRUE(writer.Write(node, scada::Variant{33.0}));
  }
  EXPECT_TRUE(client.RunUntil(
      [&] {
        return latest["a"].status_code == scada::StatusCode::Good &&
               latest["a"].value.get_or(0.0) == 33.0;
      },
      Timeout(30s)))
      << "A stopped updating when B went away";
  EXPECT_FALSE(scada::IsGood(latest["b"].status_code));
  a_item.reset();
  b_item.reset();
}

// A display open before another server signs in, as client_qt opens a
// restored or chosen display while its other servers are still connecting:
// that server's binding gets its value once it connects.
TEST_F(ForeignDisplayE2eTest, ABindingWaitsForItsServerToSignIn) {
  std::filesystem::create_directories(workdir_ / "server-b");
  std::filesystem::create_directories(workdir_ / "designer-b");
  ForeignServer a{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server"};
  ForeignServer b{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server-b"};
  ASSERT_TRUE(a.started()) << "see " << workdir_ / "server";
  ASSERT_TRUE(b.started()) << "see " << workdir_ / "server-b";

  const std::filesystem::path vds = workdir_ / "b.vds";
  int exit_code = -1;
  const std::string output = RunDesignerBind(
      b.endpoint_url(), kBoundObjectPath,
      std::filesystem::path{SCADA_E2E_DISPLAY_TEMPLATE}, vds,
      workdir_ / "designer-b", exit_code, {"--server-uri", "urn:e2e:plant-b"});
  ASSERT_EQ(exit_code, 0) << output;
  std::smatch bound;
  ASSERT_TRUE(std::regex_search(output, bound, std::regex{R"(bound (\S+))"}))
      << output;
  const std::string b_binding = bound[1];
  {
    ClientConnection writer;
    ASSERT_TRUE(
        writer.Connect(b.endpoint_url(), {}, ServerSecurity(b, "writer-b")));
    ASSERT_TRUE(writer.Write(
        writer.Resolve(std::string{"nsu="} + std::string{kForeignNamespaceUri} +
                       ";s=Plant.Setpoint"),
        scada::Variant{22.0}));
  }

  TwoServerClient client;
  ASSERT_TRUE(
      client.Connect(a.endpoint_url(), ServerSecurity(a, "client-a"),
                     ConnectionDefinition{.display_name = u"Plant B",
                                          .server_uri = "urn:e2e:plant-b",
                                          .endpoint = b.endpoint_url()},
                     ServerSecurity(b, "client-b"), /*second_later=*/true));

  DisplayWidget widget;
  ASSERT_TRUE(widget.Open(vds, DisplayDocumentKind::kVds));
  std::optional<DisplayDataSourceReading> latest;
  DisplayLiveData live_data{client.timed_data_service(), widget.DataSources(),
                            [&](const DisplayDataSourceReading& reading) {
                              if (reading.data_source == b_binding)
                                latest = reading;
                            }};
  // Asked for, and parked, while B is not signed in.
  client.RunUntil([] { return false; }, 500ms);
  client.ConnectSecond();
  EXPECT_TRUE(client.RunUntil(
      [&] { return latest && latest->value && latest->quality == 0; },
      Timeout(30s)))
      << Describe(latest);
  if (latest && latest->value)
    EXPECT_DOUBLE_EQ(*latest->value, 22.0);
}

// The plan's whole end check in client_qt
// (docs/product/qt-client-multi-server.md, "What ends this plan"): signed in to
// an open62541 server as the primary, with a second open62541 server and one of
// our Servers as connections of their own -- all three publishing the same
// plant namespace and NodeIds -- one display shows a value from each, and a
// table the profile restores holds a row on each and a formula adding two of
// them.
TEST_F(ForeignDisplayE2eTest, ThreeServersOneDisplayAndOneTable) {
  if (LicensePath().empty())
    GTEST_SKIP() << kNoLicenceForTheProxy;
  ASSERT_TRUE(std::filesystem::exists(LicensePath()))
      << "SCADA_SERVER_LICENSE_FILE names no file: " << LicensePath();
  for (const char* dir : {"server-b", "server-c", "designer-b", "designer-c"})
    std::filesystem::create_directories(workdir_ / dir);
  ForeignServer a{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server"};
  ForeignServer b{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server-b"};
  // The plant behind our Server, which the client reaches only through it.
  ForeignServer c{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server-c"};
  ASSERT_TRUE(a.started()) << "see " << workdir_ / "server";
  ASSERT_TRUE(b.started()) << "see " << workdir_ / "server-b";
  ASSERT_TRUE(c.started()) << "see " << workdir_ / "server-c";

  constexpr std::string_view kPlantB = "urn:e2e:plant-b";
  constexpr std::string_view kOurServer = "urn:e2e:our-server";
  constexpr double kBValue = 22.0;
  constexpr double kOurValue = 11.0;

  // Shape 0 on A (kLiveValue), shape 1 on B, shape 2 on the plant our Server
  // aggregates, named as our Server's. The proxy keeps the plant's namespace
  // URI and NodeIds (test/e2e/foreign_proxy/), so the reference is the one the
  // Designer would have made signed in to our Server.
  const std::filesystem::path first = workdir_ / "first.vds";
  std::string a_binding;
  BindAndMoveTheValue(a, first, a_binding);
  ASSERT_FALSE(HasFatalFailure());
  const auto bind = [&](const ForeignServer& server, std::string_view uri,
                        int shape, const std::filesystem::path& into,
                        const std::filesystem::path& save,
                        std::string_view designer_dir, double value,
                        std::string_view writer_name) -> std::string {
    int exit_code = -1;
    const std::string output = RunDesignerBind(
        server.endpoint_url(), kBoundObjectPath, into, save,
        workdir_ / designer_dir, exit_code,
        {"--server-uri", std::string{uri}, "--shape", std::to_string(shape)});
    EXPECT_EQ(exit_code, 0) << output;
    std::smatch bound;
    if (!std::regex_search(output, bound, std::regex{R"(bound (\S+))"})) {
      ADD_FAILURE() << output;
      return {};
    }
    ClientConnection writer;
    EXPECT_TRUE(writer.Connect(server.endpoint_url(), {},
                               ServerSecurity(server, writer_name)));
    EXPECT_TRUE(writer.Write(
        writer.Resolve(std::string{"nsu="} + std::string{kForeignNamespaceUri} +
                       ";s=Plant.Setpoint"),
        scada::Variant{value}));
    return bound[1];
  };
  const std::filesystem::path second = workdir_ / "second.vds";
  const std::string b_binding =
      bind(b, kPlantB, 1, first, second, "designer-b", kBValue, "writer-b");
  const std::filesystem::path vds = workdir_ / "foreign.vds";
  const std::string our_binding =
      bind(c, kOurServer, 2, second, vds, "designer-c", kOurValue, "writer-c");
  ASSERT_FALSE(HasFailure());
  EXPECT_NE(our_binding.find(std::string{"svu="} + std::string{kOurServer}),
            std::string::npos)
      << our_binding;

  std::unique_ptr<ServerTier> proxy = LaunchProxy(c);
  ASSERT_TRUE(proxy);
  const std::filesystem::path data_dir = PublishToThePublicFolder(vds);

  // A page the operator saved: one table, a row on each server and a formula
  // over two of them, stored as the profile stores references.
  boost::json::array items;
  for (const std::string& path :
       {a_binding, b_binding, our_binding, b_binding + " + " + our_binding}) {
    items.push_back(boost::json::object{{"name", "Item"}, {"path", path}});
  }
  boost::json::object profile{
      {"windows", boost::json::array{boost::json::object{{"page", 1}}}},
      {"pages", boost::json::array{boost::json::object{
                    {"id", 1},
                    {"title", "Three servers"},
                    {"windows",
                     boost::json::array{boost::json::object{
                         {"id", 1}, {"type", "Table"}, {"items", items}}}}}}}};
  std::ofstream{data_dir / "profile.json"} << boost::json::serialize(profile);

  const std::string host =
      a.endpoint_url().substr(std::string_view{"opc.tcp://"}.size());
  GuiClient client{
      workdir_ / "client",
      data_dir,
      host,
      /*user=*/"",
      a.certificate_pem(),
      boost::json::array{
          boost::json::object{{"name", "Plant B"},
                              {"server_uri", kPlantB},
                              {"endpoint", b.endpoint_url()},
                              {"security", "sign-and-encrypt"},
                              {"user", ""}},
          // Anonymous: our Server lets an anonymous session browse and read
          // (scada-server-framework/docs/opcua_module.md, allow_anonymous),
          // and a named user would be asked for a password at sign-in.
          boost::json::object{{"name", "Our Server"},
                              {"server_uri", kOurServer},
                              {"endpoint", proxy->OpcUaUrl()},
                              {"security", "sign-and-encrypt"},
                              {"user", ""}}},
      {b.certificate_pem(), TierCertificate()},
      /*readings=*/3,
      /*table_rows=*/4};

  const std::string report = client.WaitForReport(Timeout(120s));
  RecordProperty("report", report);
  const auto context = [&] {
    return "client status '" + client.status() + "'; report:\n" + report +
           "\nclient log tail:\n" + client.LogTail(6000);
  };
  ASSERT_FALSE(report.empty()) << context();
  // The primary is the foreign server, not ours.
  EXPECT_THAT(ReportValues(report, "session"),
              testing::ElementsAre(host + "\tforeign"))
      << context();

  // The display: each shape its own server's value.
  std::map<std::string, double> values;
  for (const std::string& line : ReportValues(report, "reading")) {
    if (const std::optional<ReportedReading> reading =
            ParseReportedReading(line);
        reading && reading->value) {
      values[reading->data_source] = *reading->value;
    }
  }
  ASSERT_TRUE(values.contains(a_binding)) << context();
  ASSERT_TRUE(values.contains(b_binding)) << context();
  ASSERT_TRUE(values.contains(our_binding)) << context();
  EXPECT_DOUBLE_EQ(values[a_binding], kLiveValue) << context();
  EXPECT_DOUBLE_EQ(values[b_binding], kBValue) << context();
  EXPECT_DOUBLE_EQ(values[our_binding], kOurValue) << context();

  // The table: the rows in the order the page stored them.
  std::vector<std::string> expected_rows;
  for (double value : {kLiveValue, kBValue, kOurValue, kBValue + kOurValue}) {
    expected_rows.push_back(std::to_string(expected_rows.size()) + "\t" +
                            std::to_string(value) + "\tgood");
  }
  EXPECT_THAT(ReportValues(report, "table-row"),
              testing::ElementsAreArray(expected_rows))
      << context();
  EXPECT_NE(report.find("display-menu: ok"), std::string::npos) << context();
  if (HasFailure())
    proxy->PreserveWorkspace();
  proxy->Terminate();
}

// The end check's alarm half in client_qt itself
// (docs/product/qt-client-multi-server.md, "What ends this plan"): signed in
// to one open62541 server, with a second one that publishes the same
// namespaces as a connection of its own, the client's one alarm list holds an
// alarm from each, and acknowledging each reaches its own server. The
// in-process TwoServersAlarmsJoinOneListEachAckedOnItsOwn proves the parts;
// this proves EventModule builds the second server's fetcher once that
// connection is signed in and asked what kind of server it is.
TEST_F(ForeignDisplayE2eTest, TheClientAcknowledgesEachServersAlarmOnItsOwn) {
  std::filesystem::create_directories(workdir_ / "server-b");
  ForeignServer a{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server", workdir_ / "alarm-a"};
  ForeignServer b{std::filesystem::path{SCADA_E2E_FOREIGN_SERVER_EXE},
                  ports_.Allocate(), workdir_ / "server-b",
                  workdir_ / "alarm-b"};
  ASSERT_TRUE(a.started()) << "see " << workdir_ / "server";
  ASSERT_TRUE(b.started()) << "see " << workdir_ / "server-b";

  // No display: the Display menu check finds no file and the alarms check
  // runs after it.
  const std::filesystem::path data_dir = workdir_ / "client-data";
  std::filesystem::create_directories(data_dir);
  const std::string host =
      a.endpoint_url().substr(std::string_view{"opc.tcp://"}.size());
  GuiClient client{
      workdir_ / "client",
      data_dir,
      host,
      /*user=*/"",
      a.certificate_pem(),
      boost::json::array{boost::json::object{{"name", "Plant B"},
                                             {"server_uri", "urn:e2e:plant-b"},
                                             {"endpoint", b.endpoint_url()},
                                             {"security", "sign-and-encrypt"},
                                             {"user", ""}}},
      {b.certificate_pem()},
      /*readings=*/1,
      /*table_rows=*/0,
      /*alarms=*/2};
  const auto context = [&] {
    return "client status '" + client.status() + "'; alarms:\n" +
           client.alarms() + "\nclient log tail:\n" + client.LogTail(6000);
  };

  // The server each message's event came from, per the report; nullopt
  // while the client does not hold it.
  const auto server_of =
      [&](std::string_view message) -> std::optional<std::string> {
    std::istringstream lines{client.alarms()};
    for (std::string line; std::getline(lines, line);) {
      std::vector<std::string> fields;
      std::istringstream input{line};
      for (std::string field; std::getline(input, field, '\t');)
        fields.push_back(field);
      if (fields.size() == 4 && fields[0] == "event" && fields[3] == message)
        return fields[1];
    }
    return std::nullopt;
  };

  // Raised until the client holds it, as the in-process case does (a raise
  // before the fetcher subscribed now arrives by ConditionRefresh2, backlog
  // 1055; the retry predates that). Paced, since every raise gives the
  // condition a new EventId.
  const auto paced = [](std::chrono::steady_clock::time_point& last) {
    const auto now = std::chrono::steady_clock::now();
    if (now - last < 3s)
      return false;
    last = now;
    return true;
  };
  std::chrono::steady_clock::time_point a_raised{}, b_raised{};
  ASSERT_TRUE(WaitUntil(
      [&] {
        if (!client.running())
          return true;
        if (!server_of("alarm on A") && paced(a_raised))
          a.RaiseAlarm("alarm on A");
        if (!server_of("alarm on B") && paced(b_raised))
          b.RaiseAlarm("alarm on B");
        return server_of("alarm on A") && server_of("alarm on B");
      },
      Timeout(120s)))
      << context();
  ASSERT_TRUE(client.running()) << context();
  // No assertion on the ids' top byte: a foreign server's EventId is opaque
  // bytes, so the primary's untagged id has any top byte, and B's tag is XORed
  // into bytes just as arbitrary. Which server applies each acknowledgement is
  // the observable proof of the routing.

  // The client acknowledges each; each server applies its own.
  EXPECT_TRUE(WaitUntil(
      [&] {
        return !client.running() ||
               (a.AcknowledgementCount() >= 1 && b.AcknowledgementCount() >= 1);
      },
      Timeout(60s)))
      << "A acknowledged " << a.AcknowledgementCount() << ", B "
      << b.AcknowledgementCount() << "; " << context();
  ASSERT_TRUE(client.running()) << "the client exited; " << context();
  EXPECT_GE(a.AcknowledgementCount(), 1) << context();
  EXPECT_GE(b.AcknowledgementCount(), 1) << context();
  EXPECT_TRUE(WaitUntil([&] { return client.alarms().starts_with("done\n"); },
                        Timeout(60s)))
      << context();
}

}  // namespace
}  // namespace client::test
