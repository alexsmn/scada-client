#pragma once

#include "test/e2e/e2e_cluster.h"
#include "test/e2e/e2e_file_helpers.h"
#include "test/e2e/e2e_process.h"
#include "test/e2e/e2e_server_process.h"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace boost::json {
class object;
}

namespace client::test {

class Iec61850Device;

enum class E2eProtocol {
  Remote,
  OpcUa,
};

// Which server topology the client is exercised against:
//   SingleTier — one device tier process (scada-iec104) plays the whole server.
//                Covers the framework login/browse/profile flows plus one live
//                protocol; it cannot serve the multi-protocol hardware tree or
//                historian-backed history (a single device tier owns neither).
//   Cluster    — the real tier split (ADR 0001): a config tier owning the
//                configuration namespace, the three device edges (scada-iec104
//                / -modbus / -iec61850, each a config client running one
//                driver), a scada-historian, the file-store scada-filesystem
//                (exclusively claimed by the proxy's aggregation for the
//                FileSystem subtree), and a client-facing aggregating
//                scada-proxy. The client connects only to the proxy, which
//                re-exposes the downstream address spaces through OPC UA
//                aggregation. Verifies the client behaves identically whether
//                the server is one process or a multi-process cluster behind a
//                northbound proxy.
enum class ServerTopology {
  SingleTier,
  Cluster,
};

std::string_view ToString(E2eProtocol protocol);
std::string_view ToString(ServerTopology topology);

// One point in the E2E parameter space: protocol × server topology.
struct E2eParam {
  E2eProtocol protocol;
  ServerTopology topology;
};

// Test-name suffix for a parameter, e.g. "Remote_SingleTier" /
// "OpcUa_Cluster".
std::string E2eParamName(const E2eParam& param);

extern const std::chrono::seconds kPostConnectStabilityTimeout;
extern const std::string_view kStartupCompletedLog;

// An already-running deployment the suite points the client at instead of
// launching its own server processes — e.g. the GCP demo cluster. Configured
// entirely through the environment (see GetExternalServerTarget); unset — the
// default — leaves the suite hermetic and self-launching.
struct ExternalServerTarget {
  // "host:port" (or an opc.tcp:// URL) of the client-facing session endpoint
  // per protocol. An empty one means the deployment does not expose that
  // protocol, and its parameters skip: the GCP demo publishes no named-account
  // OPC UA endpoint, and a hosted customer Server publishes no gRPC port.
  std::string remote_host;
  std::string opcua_host;
  // Credentials substituted for the suite's own root/"" login.
  std::string user;
  std::string password;
  // PEM of the server certificate to provision as trusted, as an operator who
  // compared its fingerprint and answered the Client's trust prompt would
  // have. Empty leaves the PKI untrusted, so a secured login is refused.
  std::string trusted_certificate;
  // OPC UA security mode for logins whose test asks for none ("None" / "Auto"
  // / "SignAndEncrypt"). A hosted Server refuses an unsecured session, so the
  // suite's default would fail every login there. Empty keeps the default.
  std::string security_mode;
};

// The external target when SCADA_E2E_EXTERNAL_HOST or
// SCADA_E2E_EXTERNAL_OPCUA_HOST is set, else nullptr:
//
//   SCADA_E2E_EXTERNAL_HOST          host:port of the native (gRPC) endpoint
//   SCADA_E2E_EXTERNAL_OPCUA_HOST    host:port or URL of the OPC UA endpoint
//   SCADA_E2E_EXTERNAL_USER          login user, default "root"
//   SCADA_E2E_EXTERNAL_PASSWORD      password for that user, default empty
//   SCADA_E2E_EXTERNAL_TRUSTED_CERT  path of the server certificate PEM the
//                                    client trusts, optional
//   SCADA_E2E_EXTERNAL_SECURITY_MODE OPC UA security mode for tests that set
//                                    none, optional
//
// In this mode the suite launches no server, so every assertion that reads
// server-side state (process liveness, server logs, the config SQLite DB, tier
// workspaces) is unavailable; the affected tests skip. What remains is the
// genuine client-against-a-real-deployment coverage: login, object tree,
// hardware tree, operator surfaces, and credential rejection.
const ExternalServerTarget* GetExternalServerTarget();

class ClientServerE2eTest : public ::testing::TestWithParam<E2eParam> {
 protected:
  ClientServerE2eTest();
  ~ClientServerE2eTest() override;

  void SetUp() override;
  void TearDown() override;

  E2eProtocol Protocol() const { return GetParam().protocol; }
  ServerTopology Topology() const { return GetParam().topology; }

  // True when the run targets an already-running external deployment instead of
  // launching its own tiers. Tests whose assertions need server-side state must
  // GTEST_SKIP() on this from their own body (a skip issued inside a helper
  // does not stop the caller).
  bool UsesExternalServer() const {
    return GetExternalServerTarget() != nullptr;
  }

  void PrepareWorkspace();
  // Writes the client settings file. `security_mode`, when non-empty, sets the
  // OPC UA endpoint security selection ("None" / "Auto" / "SignAndEncrypt");
  // it is ignored by the Scada (gRPC) backend. A secured mode authenticates the
  // server against the client's PKI directory (`pki_dir_`); `trust_server`
  // provisions the fixture server's certificate there as already trusted, as an
  // operator who had answered the client's trust prompt would have.
  void WriteClientSettings(std::string_view password,
                           std::string_view user = "root",
                           std::string_view security_mode = {},
                           bool trust_server = true);
  // Historizes + simulates the analog item TIT.4 so the server collects a
  // steady stream of samples the client's timed-data view can read back. Call
  // before StartServer(); applies to the single tier's config DB, or — in
  // Cluster mode — to the config tier (which the edges read) plus the historian
  // (which owns the node→DB historization the pushed samples are filed under).
  void EnableSimulatedHistory();
  // Appends `sql` to the configuration every data-item owner loads: the single
  // tier's config DB, or — in Cluster mode — the config tier's, which the
  // edges read. Call before StartServer(); how a test gives a fixture item the
  // limits or settings it drives.
  void AddConfigurationSql(std::string_view sql);
  // Cluster topology: each data item lives on the one tier that owns it — the
  // iec104 edge for the items no device produces (ClusterOptions::
  // single_owner, ADR 0006 Phase 2) — instead of on every edge, so a write
  // and the events it raises have one route. Call before StartServer().
  void EnableSingleOwnerItems();
  void StartServer();
  void StartClient(std::vector<std::string> extra_args = {});

  std::string WaitForStatus();
  bool WaitForStartupOrStatus();
  bool WaitForObjectTreeReady();
  std::string WaitForObjectViewValuesReport();
  std::string WaitForObjectTreeLabelsReport();
  std::string WaitForHardwareTreeDevicesReport();
  std::string WaitForOperatorUseCasesReport();
  std::string WaitForProfileSaveReport();
  std::string WaitForHistoricalTimedDataReport();
  std::string ReadUserProfileJsonFromServerDatabase(int user_id);
  std::string ReadUserProfileRevisionFromServerDatabase(int user_id);

  std::string DescribeProcessExit(const ChildProcess& process,
                                  std::string_view name) const;
  void ExpectProcessesRemainRunningFor(std::chrono::milliseconds timeout,
                                       std::string_view context);
  void ExpectServerRemainsRunningFor(std::chrono::milliseconds timeout,
                                     std::string_view context);
  void ExpectServerAuthLog();

  TempWorkspace workspace_;
  std::unique_ptr<JobObject> job_;
  int remote_port_ = 0;
  int opcua_port_ = 0;
  int iec61850_port_ = 0;
  // A child process since backlog 801: the client compiles no libiec61850, and
  // a build given no device binary simply has none (the parameters that need
  // one skip, like those that need a tier binary).
  std::unique_ptr<Iec61850Device> iec61850_device_;

  std::filesystem::path status_file_;
  std::filesystem::path object_view_values_file_;
  std::filesystem::path object_tree_labels_file_;
  std::filesystem::path hardware_tree_devices_file_;
  std::filesystem::path operator_use_cases_file_;
  std::filesystem::path profile_save_file_;
  std::filesystem::path historical_timed_data_file_;
  std::filesystem::path settings_file_;
  // The client's OPC UA PKI directory (own certificate, trusted/, rejected/),
  // inside the workspace so a failed run keeps it.
  std::filesystem::path pki_dir_;
  std::filesystem::path server_log_dir_;
  std::filesystem::path client_log_dir_;
  // The client's isolated profile / file-cache directory for this run. Kept
  // inside the workspace so it is preserved with the logs on failure.
  std::filesystem::path client_data_dir_;

  ChildProcess server_;
  ChildProcess client_;

  // Cluster topology only: the downstream tiers, launched through the shared
  // ServerCluster harness (common/test/e2e/e2e_cluster.h) on ports drawn from
  // `ports_`. The client-facing proxy is NOT part of the cluster — it reuses
  // the built-in server_/workspace_/remote_port_/opcua_port_ slot (workspace_
  // also holds the Qt client's scratch files), so every existing assertion
  // (auth logs, stability, profile DB reads) targets the process the client
  // actually connects to.
  PortPool ports_;
  std::unique_ptr<ServerCluster> cluster_;
  // Shorthand for the two cluster tiers individual tests reach into: the config
  // tier owns the aggregated configuration (and therefore the client's saved
  // profile), and the file store owns the on-disk FileSystem subtree. Owned by
  // `cluster_`; null outside the Cluster topology.
  ServerTier* config_tier_ = nullptr;
  ServerTier* filesystem_tier_ = nullptr;

  // Set by EnableSimulatedHistory(); consumed at server launch to historize a
  // simulated item in whichever tier owns the data items.
  bool historize_simulated_item_ = false;

  // Set by AddConfigurationSql(); consumed at server launch.
  std::string extra_config_sql_;
  // Set by EnableSingleOwnerItems(); consumed at cluster launch.
  bool single_owner_items_ = false;

 private:
  int GetProtocolPort() const;

  // Path of the configuration SQLite DB that backs the server nodes the client
  // sees. In SingleTier mode that is the single server's DB; in Cluster mode
  // the client talks to the proxy but the config (users/profiles) it aggregates
  // is owned by the config tier, so profile writes land in the config tier's
  // DB.
  std::filesystem::path ServerConfigDatabasePath() const;

  // Copies the server fixture into `ws` and generates its config DB (with the
  // shared IEC 61850 test-server port).
  void PrepareServerFilesystem(const std::filesystem::path& ws,
                               int iec61850_port);
  // Writes `ws`/server.json from the shared template with the given session and
  // OPC UA ports and the signed license, then applies `configure` (when set) to
  // shape the process role (e.g. turn it into an aggregating proxy).
  // `service_name` is the process's OTel resource identity, used only when
  // SCADA_E2E_OTLP_ENDPOINT opts the run into telemetry export.
  void WriteServerJson(
      const std::filesystem::path& ws,
      int remote_port,
      int opcua_port,
      std::string_view service_name,
      const std::function<void(boost::json::object&)>& configure = {});
  // Launches the tier-split cluster: a config tier, the three device edges, a
  // historian, and an aggregating proxy in front of them on the client-facing
  // ports. Waits for the proxy to listen on the active protocol's port.
  void StartCluster();
};

}  // namespace client::test
