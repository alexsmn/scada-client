#include "base/time/time_wire_codec.h"
#include "test/e2e/client_server_e2e_test_support.h"

#include "base/awaitable.h"
#include "base/time/time.h"
#include "base/utf_convert.h"
#include "common/report_table.h"
#include "export/configuration/configuration_transfer_client.h"
#include "model/data_items_node_ids.h"
#include "model/history_node_ids.h"
#include "model/namespace_uris.h"
#include "model/namespaces.h"
#include "model/node_id_util.h"
#include "modules/summary/report_result_model.h"
#include "opcua/client/application_pki.h"
#include "opcua/client/client_session.h"
#include "opcua_bridge/client_adapters.h"
#include "remote/remote_services.h"
#include "scada/attribute_service.h"
#include "scada/data_services_factory.h"
#include "scada/date_time.h"
#include "scada/event.h"
#include "scada/event_filter.h"
#include "scada/history_service.h"
#include "scada/identity_mapping_rule_encoding.h"
#include "scada/method_service.h"
#include "scada/monitored_item_subscription_pump.h"
#include "scada/node_management_service.h"
#include "scada/read_value_id.h"
#include "scada/session_service.h"
#include "scada/view_service.h"
#include "transport/transport_factory_impl.h"

#include <boost/asio/io_context.hpp>
#include <boost/json.hpp>
#include <gmock/gmock.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <vector>

namespace client::test {
namespace {

bool HasActiveHardwareTreeDevice(std::string_view report,
                                 std::string_view protocol) {
  std::istringstream stream{std::string{report}};
  std::string line;
  bool in_matching_device = false;
  while (std::getline(stream, line)) {
    if (line.starts_with("device[") &&
        line.find(".protocol=") != std::string::npos) {
      in_matching_device =
          line.find(std::string{".protocol="} + std::string{protocol}) !=
          std::string::npos;
      continue;
    }
    if (in_matching_device && line.find(".active=true") != std::string::npos)
      return true;
  }
  return false;
}

// True if the report lists at least one device and NO device is left in
// state=Unknown. A device whose runtime status never routes through the proxy
// reads Unknown (the device-online regression); a device that is genuinely not
// connected reports Offline — a real value that DID route. So "no Unknown"
// catches the routing gap for EVERY device, a stricter guard than "one active
// device per protocol", without asserting connectivity the loopback fixture
// does not give every device (e.g. the IEC60870 server-side device settles
// Offline).
bool NoHardwareTreeDeviceUnknown(std::string_view report) {
  static constexpr std::string_view kStateMarker = ".state=";
  std::istringstream stream{std::string{report}};
  std::string line;
  int device_count = 0;
  while (std::getline(stream, line)) {
    const auto pos = line.find(kStateMarker);
    if (!line.starts_with("device[") || pos == std::string::npos)
      continue;
    ++device_count;
    if (line.substr(pos + kStateMarker.size()) == "Unknown")
      return false;
  }
  return device_count > 0;
}

// How many tree levels the report settled, counting `label[0]`, `label[1]`, ...
// from the top and stopping at the first index that is absent or empty.
//
// This is the structural half of the object-tree assertion. The named-label
// check below is a *fixture* assertion: it pins the labels the hermetic
// fixture's own dataset produces, which is exactly what makes it the
// regression guard there. Against an already-running deployment those names
// are someone else's data -- the GCP demo settles four levels ending in
// `Дорасчеты / БСК-10 Сумма фаз` -- so the property worth asserting is that
// the tree expanded to depth at all, which is what this counts. Each level is
// a round trip whose result the next level needs, so depth is still the
// throughput signal the case was written for.
int CountSettledObjectTreeLabels(std::string_view report) {
  std::istringstream stream{std::string{report}};
  std::vector<std::string> lines;
  std::string line;
  while (std::getline(stream, line))
    lines.push_back(std::move(line));

  int depth = 0;
  for (;; ++depth) {
    const std::string prefix = "label[" + std::to_string(depth) + "]=";
    auto it = std::find_if(lines.begin(), lines.end(),
                           [&prefix](const std::string& candidate) {
                             return candidate.starts_with(prefix);
                           });
    // Absent, or present but empty: the tree stopped settling here.
    if (it == lines.end() || it->size() == prefix.size())
      return depth;
  }
}

// The depth the object tree is expected to reach. Four levels is what both the
// hermetic fixture and the GCP demo settle, and it is deep enough that the
// round-trip throughput the case guards is actually exercised.
constexpr int kExpectedObjectTreeDepth = 4;

// These need no server, so they run in a build configured without tier
// binaries -- which is the point of that mode existing.
TEST(ObjectTreeLabelsReportTest, CountsConsecutiveSettledLevels) {
  EXPECT_EQ(CountSettledObjectTreeLabels("object-tree-labels: ok\n"
                                         "detail\n"
                                         "label[0]=All objects\n"
                                         "label[1]=Substation\n"
                                         "label[2]=Group\n"
                                         "label[3]=Breaker\n"),
            4);
}

// The regression this case exists for: a deployment's own dataset settles the
// same four levels under entirely different names. Asserting the fixture's
// names failed here on data, not on behaviour.
TEST(ObjectTreeLabelsReportTest, CountsDepthRegardlessOfLabelText) {
  EXPECT_EQ(CountSettledObjectTreeLabels("label[0]=Root\n"
                                         "label[1]=Feeder 110\n"
                                         "label[2]=Derived\n"
                                         "label[3]=BSK-10 phase sum\n"),
            4);
}

// "A report with label[0] and nothing below it means the tree never expanded
// at all" -- the failure mode the case was written to catch must still fail.
TEST(ObjectTreeLabelsReportTest, StopsAtTheFirstUnsettledLevel) {
  EXPECT_EQ(CountSettledObjectTreeLabels("label[0]=All objects\n"), 1);
  EXPECT_EQ(CountSettledObjectTreeLabels("label[0]=All objects\n"
                                         "label[1]=\n"
                                         "label[2]=Group\n"),
            1);
  // A gap is not settled either, however much follows it.
  EXPECT_EQ(CountSettledObjectTreeLabels("label[0]=All objects\n"
                                         "label[2]=Group\n"
                                         "label[3]=Breaker\n"),
            1);
}

TEST(ObjectTreeLabelsReportTest, CountsNothingInAReportWithNoLabels) {
  EXPECT_EQ(CountSettledObjectTreeLabels(""), 0);
  EXPECT_EQ(CountSettledObjectTreeLabels("object-tree-labels: failure\n"
                                         "no tree\n"),
            0);
}

// The `qt.profile` section of the stored document.
//
// What the client writes to the server is the shared ENVELOPE, not its own flat
// document -- the variable is shared with the web client, and writing the flat
// shape over it destroys the web section (backlog 743). So this unwraps rather
// than reading `pages` at the root, and the separate assertion below pins the
// envelope itself: reading through a shape the writer no longer produces is how
// a test goes quietly green about the wrong document.
const boost::json::value* QtProfileSection(const boost::json::value& value) {
  if (!value.is_object())
    return nullptr;
  const boost::json::value* qt = value.as_object().if_contains("qt");
  if (!qt || !qt->is_object())
    return nullptr;
  const boost::json::value* profile = qt->as_object().if_contains("profile");
  return profile && profile->is_object() ? profile : nullptr;
}

// True when the stored document is the shared envelope: a `qt.profile` object,
// and nothing of the Qt client's own document at the root.
bool ProfileJsonIsEnvelope(std::string_view profile_json) {
  const auto value = boost::json::parse(profile_json);
  if (!QtProfileSection(value))
    return false;
  // The flat document's own keys must NOT be at the root; finding them there
  // means the client wrote its own shape over the shared variable.
  return !value.as_object().if_contains("pages") &&
         !value.as_object().if_contains("showWriteOk");
}

int CountProfilePagesTitled(std::string_view profile_json,
                            std::string_view page_title) {
  const auto value = boost::json::parse(profile_json);
  const boost::json::value* section = QtProfileSection(value);
  if (!section)
    return 0;
  auto* pages = section->as_object().if_contains("pages");
  if (!pages || !pages->is_array())
    return 0;

  int count = 0;
  for (const auto& page : pages->as_array()) {
    if (!page.is_object())
      continue;
    auto* title = page.as_object().if_contains("title");
    if (title && title->is_string() && title->as_string() == page_title)
      ++count;
  }
  return count;
}

bool ProfileJsonContainsPageTitle(std::string_view profile_json,
                                  std::string_view page_title) {
  return CountProfilePagesTitled(profile_json, page_title) > 0;
}

// The FileSystem subtree served by the dedicated filesystem tier, addressed
// through the proxy. The root object and FileType live in the shared SCADA
// model namespace; file/directory instances carry string ids in the
// file-instance namespace the proxy claims to the filesystem tier.
const scada::NodeId kFileSystemRoot{304, 7};

// The hardware tree root — `Devices` in common/model/nodesets/devices.xml, at
// the runtime SCADA namespace. Written as a literal for the same reason
// kFileSystemRoot is: the generated model headers are not on this target's
// include path, and adding them for one constant would grow the E2E target's
// dependencies to reach a number the nodeset fixes.
const scada::NodeId kDevicesRoot{30, 7};
const scada::NodeId kFileTypeId{306, 7};
constexpr scada::NamespaceIndex kFileInstanceNs = 24;

// A direct OPC UA session to the cluster proxy. The FileSystem tests assert
// the aggregation seam itself — fan-out Browse merging the filesystem tier's
// children, Read of file contents, and AddNodes/DeleteNodes routed by the
// proxy's exclusive claim — without driving the Qt client UI.
class ProxyOpcUaSession {
 private:
  // Defined before its callers: a deduced-return-type member cannot be used
  // above its definition. Non-void results are captured through an optional —
  // co_spawn's future path requires a default-constructible result, which
  // Status/StatusOr are not.
  template <class Fn>
  auto Run(Fn&& fn) {
    using Result = typename std::invoke_result_t<Fn>::value_type;
    if constexpr (std::is_void_v<Result>) {
      RunAwaitable(io_, std::forward<Fn>(fn));
    } else {
      std::optional<Result> result;
      RunAwaitable(io_,
                   [&]() -> Awaitable<void> { result.emplace(co_await fn()); });
      return std::move(*result);
    }
  }

 public:
  ProxyOpcUaSession()
      : transport_factory_{transport::CreateTransportFactory()},
        session_{std::make_shared<opcua::ClientSession>(io_.get_executor(),
                                                        *transport_factory_)},
        // The remapping variant, which the Qt client uses
        // (modules/opcua_services): a tier publishes only the namespaces it
        // serves, so its indexes differ from the canonical ones this suite
        // writes NodeIds in. The plain variant happened to work against the
        // proxy, whose array is the full canonical one, and sent a single
        // tier every canonical index untranslated.
        services_{scada::opcua_bridge::CreateRemappingClientDataServices(
            session_,
            scada::model::GetCanonicalNamespaceUris())} {}

  ~ProxyOpcUaSession() {
    if (connected_) {
      Run([this] { return services_.session_service_->Disconnect(); });
    }
  }

  // Signs in as `user` with `password`, or with its FixturePassword when that
  // is empty; the default is the administrator the rest of the suite uses.
  scada::Status Connect(int opcua_port,
                        std::u16string user = u"root",
                        std::u16string password = {}) {
    if (password.empty())
      password = UtfConvert<char16_t>(FixturePassword(UtfConvert<char>(user)));
    auto status = Run([this, opcua_port, &user, &password] {
      return services_.session_service_->ConnectStatus(
          scada::SessionConnectParams{
              .connection_string =
                  "opc.tcp://127.0.0.1:" + std::to_string(opcua_port),
              .user_name = user,
              .password = password});
    });
    connected_ = static_cast<bool>(status);
    return status;
  }

  // Signs in to `host` ("host:port") over a SignAndEncrypt endpoint, as the
  // Qt client does against a hosted Server: its own certificate generated in
  // `pki_root` on first use (opcua::ApplicationPki, the Client's own PKI), the
  // server authenticated against `trusted_certificate`.
  scada::Status ConnectSecured(
      const std::string& host,
      std::u16string user,
      std::u16string password,
      const std::filesystem::path& pki_root,
      const std::filesystem::path& trusted_certificate) {
    opcua::ApplicationPki pki{pki_root};
    if (!pki.EnsureOwnCertificate("urn:telecontrol:scada:e2e", "localhost")
             .good()) {
      return scada::StatusCode::Bad;
    }
    std::filesystem::create_directories(pki.trusted_dir());
    std::filesystem::copy_file(
        trusted_certificate, pki.trusted_dir() / "ServerCertificate.pem",
        std::filesystem::copy_options::overwrite_existing);
    auto status = Run([&] {
      return services_.session_service_->ConnectStatus(
          scada::SessionConnectParams{
              .host = host,
              .user_name = user,
              .password = password,
              .security = {
                  .mode = scada::SessionSecuritySettings::Mode::SignAndEncrypt,
                  .client_certificate_path = pki.own_certificate().string(),
                  .client_private_key_path = pki.own_private_key().string(),
                  .trusted_certificates_dir = pki.trusted_dir().string(),
                  .rejected_certificates_dir = pki.rejected_dir().string()}});
    });
    connected_ = static_cast<bool>(status);
    return status;
  }

  scada::StatusOr<std::vector<scada::BrowseResult>> BrowseChildren(
      const scada::NodeId& node_id) {
    return Run([this, &node_id] {
      // A concrete reference type is required — the node managers match
      // requested-vs-actual via IsSubtypeOf, and a null request type matches
      // nothing (real clients browse with Organizes/HierarchicalReferences).
      return services_.view_service_->Browse(
          scada::ServiceContext{},
          {scada::BrowseDescription{
              .node_id = node_id,
              .direction = scada::BrowseDirection::Forward,
              .reference_type_id =
                  scada::NodeId{scada::id::HierarchicalReferences}}});
    });
  }

  scada::DataValue ReadValue(const scada::NodeId& node_id) {
    return Run([this, &node_id] {
      return scada::Read(*services_.attribute_service_, scada::ServiceContext{},
                         scada::ReadValueId{node_id});
    });
  }

  // Mirrors the Qt client's event journal read (HistoricalEventModel):
  // HistoryReadEvents rooted at the Server object. An unset filter (types=0)
  // matches every stored event regardless of type or ack state.
  scada::StatusOr<scada::HistoryReadEventsResult> ReadEventHistory(
      scada::Time from,
      scada::Time to,
      scada::EventFilter filter = {}) {
    return Run([this, from, to, &filter] {
      return services_.history_service_->HistoryReadEvents(
          scada::ServiceContext{}, scada::NodeId{scada::id::Server}, from, to,
          filter);
    });
  }

  // Subscribes to the Server object's events that pass `filter` — by default
  // its audit events. Received events accumulate in received_events() while
  // PumpUntil runs this session's I/O. The audit default keeps the process tree
  // out: a burst of device events would push an audit event out of the item's
  // queue before a Publish collects it.
  scada::Status SubscribeServerEvents(
      scada::EventFilter filter = scada::EventFilter{
          .of_type = {scada::id::AuditEventType}}) {
    event_pump_ = std::make_unique<scada::MonitoredItemSubscriptionPump>(
        io_.get_executor(), *services_.monitored_item_service_,
        scada::MonitoredItemSubscriptionOptions{},
        [this](std::vector<scada::MonitoredItemNotification> notifications) {
          for (const scada::MonitoredItemNotification& notification :
               notifications) {
            const auto* event_notification =
                std::get_if<scada::EventNotification>(&notification);
            if (!event_notification)
              continue;
            if (const auto* event =
                    std::any_cast<scada::Event>(&event_notification->event)) {
              received_events_.push_back(*event);
            }
          }
        },
        [](scada::Status) {});
    if (scada::Status status = event_pump_->Start(); !status)
      return status;
    const std::vector<scada::MonitoredItemCreateResult> results =
        Run([this, &filter] {
          return event_pump_->AddItems({scada::MonitoredItemCreateRequest{
              .item_to_monitor = {scada::NodeId{scada::id::Server},
                                  scada::AttributeId::EventNotifier},
              .parameters = {.filter = filter},
              .client_handle = 1}});
        });
    return results.empty() ? scada::Status{scada::StatusCode::Bad}
                           : results.front().status;
  }

  // Runs every one of `sessions`' I/O, in turn, until `done()` holds or
  // `timeout` passes; false on the timeout. Each session's I/O runs only when
  // driven, so sessions that must stay alive together are pumped together.
  static bool PumpUntil(std::initializer_list<ProxyOpcUaSession*> sessions,
                        std::chrono::milliseconds timeout,
                        const std::function<bool()>& done) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!done()) {
      if (std::chrono::steady_clock::now() >= deadline)
        return false;
      for (ProxyOpcUaSession* session : sessions) {
        session->io_.restart();
        session->io_.run_for(std::chrono::milliseconds{50});
      }
    }
    return true;
  }

  const std::vector<scada::Event>& received_events() const {
    return received_events_;
  }

  scada::StatusOr<std::vector<scada::AddNodesResult>> AddNode(
      scada::AddNodesItem item) {
    return Run([this, &item] {
      std::vector<scada::AddNodesItem> items;
      items.push_back(std::move(item));
      return services_.node_management_service_->AddNodes(
          scada::ServiceContext{}, std::move(items));
    });
  }

  scada::StatusOr<std::vector<scada::StatusCode>> DeleteNode(
      const scada::NodeId& node_id) {
    return Run([this, &node_id] {
      return services_.node_management_service_->DeleteNodes(
          scada::ServiceContext{},
          {scada::DeleteNodesItem{.node_id = node_id}});
    });
  }

  scada::StatusOr<std::vector<scada::StatusCode>> Write(
      std::vector<scada::WriteValue> inputs) {
    return Run([this, &inputs] {
      return services_.attribute_service_->Write(scada::ServiceContext{},
                                                 std::move(inputs));
    });
  }

  scada::StatusOr<scada::CallResult> Call(const scada::NodeId& node_id,
                                          const scada::NodeId& method_id) {
    return Run([this, &node_id, &method_id] {
      return services_.method_service_->Call(node_id, method_id, {},
                                             scada::ServiceContext{});
    });
  }

  // The results of a scheduled report, by the Client's own read.
  scada::StatusOr<ReportResults> ReadReport(const scada::NodeId& report_id) {
    return Run([this, &report_id] {
      return ReadReportResults(*services_.history_service_, report_id);
    });
  }

  scada::DataValue ReadAttribute(const scada::NodeId& node_id,
                                 scada::AttributeId attribute_id) {
    return Run([this, &node_id, attribute_id] {
      return scada::Read(
          *services_.attribute_service_, scada::ServiceContext{},
          scada::ReadValueId{.node_id = node_id, .attribute_id = attribute_id});
    });
  }

  // Calls `method_id` on `object_id` — the Call service the Qt client's
  // commands use (Set Password..., Roles...).
  scada::Status Call(const scada::NodeId& object_id,
                     const scada::NodeId& method_id,
                     std::vector<scada::Variant> arguments) {
    auto result = Run([this, &object_id, &method_id, &arguments] {
      return services_.method_service_->Call(
          object_id, method_id, std::move(arguments), scada::ServiceContext{});
    });
    return result.ok() ? scada::Status{scada::StatusCode::Good}
                       : result.status();
  }

  // Renames `node_id` the way the Qt client does: a Write of its DisplayName
  // (TaskManagerImpl::PostUpdateTask).
  scada::Status WriteDisplayName(const scada::NodeId& node_id,
                                 std::u16string name) {
    auto result = Run([this, &node_id, &name] {
      return services_.attribute_service_->Write(
          scada::ServiceContext{},
          {scada::WriteValue{.node_id = node_id,
                             .attribute_id = scada::AttributeId::DisplayName,
                             .value = scada::LocalizedText{name}}});
    });
    if (!result.ok())
      return result.status();
    return result->empty() ? scada::Status{scada::StatusCode::Bad}
                           : scada::Status{result->front()};
  }

  // Replaces a file's contents in place: a Write of its Value, which the
  // filesystem tier accepts since backlog 1147.
  scada::Status WriteValue(const scada::NodeId& node_id, scada::Variant value) {
    auto result = Run([this, &node_id, &value] {
      return services_.attribute_service_->Write(
          scada::ServiceContext{},
          {scada::WriteValue{.node_id = node_id,
                             .attribute_id = scada::AttributeId::Value,
                             .value = value}});
    });
    if (!result.ok())
      return result.status();
    return result->empty() ? scada::Status{scada::StatusCode::Bad}
                           : scada::Status{result->front()};
  }

  // The Qt client's configuration transfer (ADR 0014), over this session's
  // Call service — the production client code, not a stand-in for it.
  scada::StatusOr<std::string> ExportConfiguration() {
    const ConfigurationTransferClient client{TransferCall()};
    return Run([&client] { return client.Export(); });
  }

  ConfigurationTransferClient::ImportOutcome ImportConfiguration(
      std::string contents,
      ConfigurationTransferClient::ImportOptions options) {
    const ConfigurationTransferClient client{TransferCall()};
    return Run([&] { return client.Import(std::move(contents), options); });
  }

 private:
  ConfigurationTransferCall TransferCall() {
    return [this](scada::NodeId object_id, scada::NodeId method_id,
                  std::vector<scada::Variant> arguments) {
      return services_.method_service_->Call(
          std::move(object_id), std::move(method_id), std::move(arguments),
          scada::ServiceContext{});
    };
  }

  boost::asio::io_context io_;
  std::shared_ptr<transport::TransportFactory> transport_factory_;
  std::shared_ptr<opcua::ClientSession> session_;
  ::DataServices services_;
  bool connected_ = false;
  std::unique_ptr<scada::MonitoredItemSubscriptionPump> event_pump_;
  std::vector<scada::Event> received_events_;
};

// The same in-process client stack over the NATIVE (gRPC) session instead of
// OPC UA — `CreateRemoteServices`, which is what `REGISTER_DATA_SERVICES
// ("Scada", ...)` gives the running client. It exists so a service can be
// exercised over BOTH transports in one test: the two endpoints are wired to
// the same `root_node_management_service()` in the framework's
// `module_install_common.cpp`, and the only way to keep that true is to check
// it rather than to read it.
class ProxyRemoteSession {
 private:
  template <class Fn>
  auto Run(Fn&& fn) {
    using Result = typename std::invoke_result_t<Fn>::value_type;
    if constexpr (std::is_void_v<Result>) {
      RunAwaitable(io_, std::forward<Fn>(fn));
    } else {
      std::optional<Result> result;
      RunAwaitable(io_,
                   [&]() -> Awaitable<void> { result.emplace(co_await fn()); });
      return std::move(*result);
    }
  }

 public:
  ProxyRemoteSession()
      : transport_factory_{transport::CreateTransportFactory()} {
    CreateRemoteServices(
        DataServicesContext{
            .logger = std::make_shared<BoostLogger>(LOG_NAME("E2eRemote")),
            .executor = io_.get_executor(),
            .transport_factory = *transport_factory_},
        services_);
  }

  ~ProxyRemoteSession() {
    if (connected_)
      Run([this] { return services_.session_service_->Disconnect(); });
  }

  // Signs in as `user` with `password`, or with its FixturePassword when that
  // is empty; the default is the administrator the rest of the suite uses.
  scada::Status Connect(int remote_port,
                        std::u16string user = u"root",
                        std::u16string password = {}) {
    if (password.empty())
      password = UtfConvert<char16_t>(FixturePassword(UtfConvert<char>(user)));
    auto status = Run([this, remote_port, &user, &password] {
      return services_.session_service_->ConnectStatus(
          scada::SessionConnectParams{
              // A native connection string is a transport::TransportString,
              // not host:port -- the client composes one from its `Host:Scada`
              // setting. Loopback is pinned to 127.0.0.1 for the reason
              // network_test_environment.h records: an unresolved empty host
              // never connects on macOS.
              .connection_string = "TCP;Active;Host=127.0.0.1;Port=" +
                                   std::to_string(remote_port),
              .user_name = user,
              .password = password});
    });
    connected_ = static_cast<bool>(status);
    return status;
  }

  scada::StatusOr<std::vector<scada::AddNodesResult>> AddNode(
      scada::AddNodesItem item) {
    return Run([this, &item] {
      std::vector<scada::AddNodesItem> items;
      items.push_back(std::move(item));
      return services_.node_management_service_->AddNodes(
          scada::ServiceContext{}, std::move(items));
    });
  }

  scada::StatusOr<std::vector<scada::StatusCode>> DeleteNode(
      const scada::NodeId& node_id) {
    return Run([this, &node_id] {
      return services_.node_management_service_->DeleteNodes(
          scada::ServiceContext{},
          {scada::DeleteNodesItem{.node_id = node_id}});
    });
  }

  scada::DataValue ReadAttribute(const scada::NodeId& node_id,
                                 scada::AttributeId attribute_id) {
    return Run([this, &node_id, attribute_id] {
      return scada::Read(
          *services_.attribute_service_, scada::ServiceContext{},
          scada::ReadValueId{.node_id = node_id, .attribute_id = attribute_id});
    });
  }

  scada::StatusOr<std::vector<scada::BrowseResult>> BrowseChildren(
      const scada::NodeId& node_id) {
    return Run([this, &node_id] {
      return services_.view_service_->Browse(
          scada::ServiceContext{},
          {scada::BrowseDescription{
              .node_id = node_id,
              .direction = scada::BrowseDirection::Forward,
              .reference_type_id =
                  scada::NodeId{scada::id::HierarchicalReferences}}});
    });
  }

  // Calls `method_id` on `object_id` — the Call service the Qt client's
  // commands use (Set Password..., Roles...).
  scada::Status Call(const scada::NodeId& object_id,
                     const scada::NodeId& method_id,
                     std::vector<scada::Variant> arguments) {
    auto result = Run([this, &object_id, &method_id, &arguments] {
      return services_.method_service_->Call(
          object_id, method_id, std::move(arguments), scada::ServiceContext{});
    });
    return result.ok() ? scada::Status{scada::StatusCode::Good}
                       : result.status();
  }

  // Renames `node_id` the way the Qt client does: a Write of its DisplayName
  // (TaskManagerImpl::PostUpdateTask).
  scada::Status WriteDisplayName(const scada::NodeId& node_id,
                                 std::u16string name) {
    auto result = Run([this, &node_id, &name] {
      return services_.attribute_service_->Write(
          scada::ServiceContext{},
          {scada::WriteValue{.node_id = node_id,
                             .attribute_id = scada::AttributeId::DisplayName,
                             .value = scada::LocalizedText{name}}});
    });
    if (!result.ok())
      return result.status();
    return result->empty() ? scada::Status{scada::StatusCode::Bad}
                           : scada::Status{result->front()};
  }

  // The Qt client's configuration transfer (ADR 0014), over this session's
  // Call service — the production client code, not a stand-in for it.
  scada::StatusOr<std::string> ExportConfiguration() {
    const ConfigurationTransferClient client{TransferCall()};
    return Run([&client] { return client.Export(); });
  }

  ConfigurationTransferClient::ImportOutcome ImportConfiguration(
      std::string contents,
      ConfigurationTransferClient::ImportOptions options) {
    const ConfigurationTransferClient client{TransferCall()};
    return Run([&] { return client.Import(std::move(contents), options); });
  }

 private:
  ConfigurationTransferCall TransferCall() {
    return [this](scada::NodeId object_id, scada::NodeId method_id,
                  std::vector<scada::Variant> arguments) {
      return services_.method_service_->Call(
          std::move(object_id), std::move(method_id), std::move(arguments),
          scada::ServiceContext{});
    };
  }

  boost::asio::io_context io_;
  std::shared_ptr<transport::TransportFactory> transport_factory_;
  ::DataServices services_;
  bool connected_ = false;
};

// A transmission destination in the fixture, discovered rather than hard-coded:
// a device is a destination because its type declares a `<TransmissionItem>`
// placeholder, and a real server materialises that declaration onto every
// instance — so the placeholder is visible as a child, and its TypeDefinition
// names the rule type the device takes.
struct TransmissionDestination {
  scada::NodeId device_id;
  scada::NodeId item_type_id;
  std::u16string device_name;
};

// Depth-first walk of the Devices tree looking for the first destination.
// Two levels is enough for the fixture (a link owns its devices) and bounds a
// walk that would otherwise be unbounded on a real address space.
std::optional<TransmissionDestination> FindTransmissionDestination(
    ProxyOpcUaSession& session,
    const scada::NodeId& root,
    int depth = 2) {
  auto result = session.BrowseChildren(root);
  if (!result.ok() || result->empty())
    return std::nullopt;
  for (const auto& reference : result->front().references) {
    if (reference.node_class != scada::NodeClass::Object)
      continue;
    // Is this one a destination? Its placeholder child names the rule type.
    auto children = session.BrowseChildren(reference.node_id);
    if (children.ok() && !children->empty()) {
      for (const auto& child : children->front().references) {
        if (child.browse_name.name() == "<TransmissionItem>") {
          return TransmissionDestination{
              .device_id = reference.node_id,
              .item_type_id = child.type_definition,
              .device_name = reference.display_name.text};
        }
      }
    }
    if (depth > 1) {
      if (auto nested = FindTransmissionDestination(session, reference.node_id,
                                                    depth - 1))
        return nested;
    }
  }
  return std::nullopt;
}

// True if a Browse of the FileSystem root lists a file whose string node id in
// the file-instance namespace equals `name`; fills `node_id` with the match.
// `last_browse` (when set) captures a description of the final Browse outcome
// so a timeout failure shows what the proxy actually returned.
bool FindFileChild(ProxyOpcUaSession& session,
                   std::string_view name,
                   scada::NodeId* node_id,
                   std::string* last_browse = nullptr) {
  auto result = session.BrowseChildren(kFileSystemRoot);
  if (!result.ok()) {
    if (last_browse)
      *last_browse = "Browse failed: " + ::ToString(result.status());
    return false;
  }
  if (result->empty()) {
    if (last_browse)
      *last_browse = "Browse returned no results";
    return false;
  }
  if (last_browse) {
    *last_browse =
        "Browse status " +
        std::to_string(static_cast<int>(result->front().status_code)) +
        ", references:";
    for (const auto& reference : result->front().references) {
      *last_browse += " " + std::string{reference.node_id.ToString()};
    }
  }
  for (const auto& reference : result->front().references) {
    const auto& id = reference.node_id;
    if (id.namespace_index() == kFileInstanceNs &&
        id.type() == scada::NodeIdType::String && id.string_id() == name) {
      *node_id = id;
      return true;
    }
  }
  return false;
}

TEST_P(ClientServerE2eTest, FileSystem_BrowseAndReadThroughProxy) {
  // The seam under test is proxy aggregation of the filesystem tier, which only
  // exists in the Cluster topology; the direct session always speaks OPC UA, so
  // running it once (under the OpcUa parameter) covers it.
  if (Topology() != ServerTopology::Cluster || Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "FileSystem aggregation exists in the Cluster topology; "
                    "the direct-session check runs once, under OpcUa";
  if (UsesExternalServer())
    GTEST_SKIP() << "asserts against tier workspaces/state the suite owns only "
                    "when it launches the cluster itself";

  StartServer();

  // Seed a file in the filesystem tier's store; its FileWatcher (2s poll) picks
  // it up, so the Browse below retries until the node appears.
  constexpr std::string_view kContents = "hello from the filesystem tier";
  const auto file_dir = filesystem_tier_->WorkspaceDir() / "FileSystem";
  std::filesystem::create_directories(file_dir);
  WriteTextFile(file_dir / "hello.txt", kContents);

  ProxyOpcUaSession session;
  ASSERT_TRUE(session.Connect(opcua_port_));

  scada::NodeId file_id;
  std::string last_browse;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{20};
  while (!FindFileChild(session, "hello.txt", &file_id, &last_browse) &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds{250});
  }
  ASSERT_FALSE(file_id.is_null())
      << "Browse of the FileSystem root via the proxy never listed hello.txt; "
      << last_browse;

  const auto value = session.ReadValue(file_id);
  ASSERT_TRUE(scada::IsGood(value.status_code))
      << "Read of the file contents via the proxy failed: "
      << static_cast<int>(value.status_code);
  const auto* bytes = value.value.get_if<scada::ByteString>();
  ASSERT_TRUE(bytes) << "File Value attribute is not a ByteString";
  EXPECT_EQ(std::string(bytes->begin(), bytes->end()), kContents);
}

TEST_P(ClientServerE2eTest, FileSystem_CreateAndDeleteThroughProxy) {
  if (Topology() != ServerTopology::Cluster || Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "FileSystem aggregation exists in the Cluster topology; "
                    "the direct-session check runs once, under OpcUa";
  if (UsesExternalServer())
    GTEST_SKIP() << "asserts against tier workspaces/state the suite owns only "
                    "when it launches the cluster itself";

  StartServer();

  ProxyOpcUaSession session;
  ASSERT_TRUE(session.Connect(opcua_port_));

  // Wait for the proxy's downstream link to the filesystem tier (its svc
  // login + namespace read run asynchronously after startup — AddNodes before
  // that reports Bad_Disconnected): the tier's fixture files merge into the
  // root Browse once the link is up.
  scada::NodeId fixture_file;
  const auto link_deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{20};
  while (!FindFileChild(session, "main.sde", &fixture_file) &&
         std::chrono::steady_clock::now() < link_deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds{250});
  }
  ASSERT_FALSE(fixture_file.is_null())
      << "the proxy's filesystem downstream link never came up";

  // Mirrors the Qt client's Add-file command: AddNodes of a FileType variable
  // under the FileSystem root, contents in the Value attribute. The proxy must
  // route it to the filesystem tier via the claimed root node.
  constexpr std::string_view kContents = "uploaded through the proxy";
  auto added = session.AddNode(scada::AddNodesItem{
      .parent_id = kFileSystemRoot,
      .node_class = scada::NodeClass::Variable,
      .type_definition_id = kFileTypeId,
      .attributes = scada::NodeAttributes{
          .display_name = scada::LocalizedText{u"upload.txt"},
          .value = scada::ByteString{kContents.begin(), kContents.end()}}});
  ASSERT_TRUE(added.ok()) << "AddNodes via the proxy failed: "
                          << ::ToString(added.status());
  ASSERT_EQ(added->size(), 1u);
  ASSERT_TRUE(scada::IsGood(added->front().status_code))
      << "AddNodes item status: "
      << static_cast<int>(added->front().status_code);
  const scada::NodeId file_id = added->front().added_node_id;
  EXPECT_EQ(file_id.namespace_index(), kFileInstanceNs);

  // The write must land on the filesystem tier's disk — that is the whole
  // point of the extraction.
  const auto file_path =
      filesystem_tier_->WorkspaceDir() / "FileSystem" / "upload.txt";
  const auto write_deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{10};
  while (!std::filesystem::exists(file_path) &&
         std::chrono::steady_clock::now() < write_deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
  }
  ASSERT_TRUE(std::filesystem::exists(file_path))
      << "AddNodes via the proxy did not materialize the file on the "
         "filesystem tier's disk";
  EXPECT_EQ(ReadFileOrEmpty(file_path), kContents);

  // The tier registers the new node on its next watcher pass (~2s); deleting
  // before then reports Bad_WrongNodeId even on a single server. Wait until
  // the file is browsable — the point where a real client would delete it.
  scada::NodeId browsed_id;
  const auto browse_deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{20};
  while (!FindFileChild(session, "upload.txt", &browsed_id) &&
         std::chrono::steady_clock::now() < browse_deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds{250});
  }
  ASSERT_FALSE(browsed_id.is_null())
      << "the created file never became browsable via the proxy";

  auto deleted = session.DeleteNode(file_id);
  ASSERT_TRUE(deleted.ok())
      << "DeleteNodes via the proxy failed: " << ::ToString(deleted.status());
  ASSERT_EQ(deleted->size(), 1u);
  EXPECT_TRUE(scada::IsGood(deleted->front()))
      << "DeleteNodes item status: " << static_cast<int>(deleted->front());
  const auto delete_deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{10};
  while (std::filesystem::exists(file_path) &&
         std::chrono::steady_clock::now() < delete_deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
  }
  EXPECT_FALSE(std::filesystem::exists(file_path))
      << "DeleteNodes via the proxy did not remove the file from the "
         "filesystem tier's disk";
}

// A file's contents are replaced in place through the proxy (backlog 1147):
// a Write of the Value lands on the tier's disk, the node keeps its id and
// stays listed — where delete-then-add made a syncing Client see the file
// vanish — and a Read returns the new bytes.
TEST_P(ClientServerE2eTest, FileSystem_WriteReplacesInPlaceThroughProxy) {
  if (Topology() != ServerTopology::Cluster || Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "FileSystem aggregation exists in the Cluster topology; "
                    "the direct-session check runs once, under OpcUa";
  if (UsesExternalServer())
    GTEST_SKIP() << "asserts against tier workspaces/state the suite owns only "
                    "when it launches the cluster itself";

  StartServer();

  const auto file_dir = filesystem_tier_->WorkspaceDir() / "FileSystem";
  std::filesystem::create_directories(file_dir);
  WriteTextFile(file_dir / "replace.txt", "before");

  ProxyOpcUaSession session;
  ASSERT_TRUE(session.Connect(opcua_port_));

  scada::NodeId file_id;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{20};
  while (!FindFileChild(session, "replace.txt", &file_id) &&
         std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds{250});
  }
  ASSERT_FALSE(file_id.is_null()) << "replace.txt never became browsable";

  constexpr std::string_view kContents = "after: replaced in place";
  const scada::Status written = session.WriteValue(
      file_id, scada::ByteString{kContents.begin(), kContents.end()});
  ASSERT_TRUE(written.good())
      << "Write of the Value via the proxy failed: " << ::ToString(written);

  EXPECT_EQ(ReadFileOrEmpty(file_dir / "replace.txt"), kContents);
  const auto value = session.ReadValue(file_id);
  ASSERT_TRUE(scada::IsGood(value.status_code));
  const auto* bytes = value.value.get_if<scada::ByteString>();
  ASSERT_TRUE(bytes);
  EXPECT_EQ(std::string(bytes->begin(), bytes->end()), kContents);

  // The same node, still listed once, and no scratch file beside it.
  scada::NodeId after_id;
  EXPECT_TRUE(FindFileChild(session, "replace.txt", &after_id));
  EXPECT_EQ(after_id, file_id);
  size_t entries = 0;
  for (const auto& entry : std::filesystem::directory_iterator{file_dir}) {
    const std::string name = entry.path().filename().string();
    entries += name == "replace.txt" || name.starts_with(".~scada");
  }
  EXPECT_EQ(entries, 1u);
}

/**
 * Adding a transmission rule, over BOTH transports, asserting they agree.
 *
 * Three invariants, and the first is the one the test was built around: **the
 * two client transports get the same answer**. That is the thing the
 * framework's wiring promises and the thing a reader would otherwise have to
 * take on trust: `module_install_common.cpp`
 * hands the OPC UA module and the native `sessions` module the same
 * `core_module.root_node_management_service()`, so both meet one permission
 * check in `RootNodeManager::AddNodes`. The Qt client's own add path
 * (`TaskManagerImpl::RunInsertTask`) calls that service over the native
 * session, which is what `ProxyRemoteSession` exercises here.
 *
 * Written because the web client's add was measured as refused
 * (Bad_UserAccessDenied) against dev/local-cluster while the Qt path was only
 * ever *argued* to behave the same, from reading the wiring. The argument was
 * sound and it was still an argument; this makes it a run. See parity finding
 * V33.
 *
 * The second and third invariants are that **the add succeeds** and that
 * **the id it reports addresses the node it created** — deleting by that id
 * has to work. Neither was assertable when this landed: the fixture's proxy
 * aggregated its edges anonymously, so on 2026-08-31 both transports refused
 * with 0x8030 and the test could only compare two refusals. The edge links
 * present `svc` since 2026-09-06, the same fix dev/local-cluster took under
 * backlog 702, and the measured A/B is in that entry.
 *
 * The equality assertion stays, and is not made redundant by the two value
 * assertions beside it. Those say each transport is individually correct;
 * equality says they are still reaching ONE node-management service, which is
 * the property that would break silently if the endpoint modules stopped
 * sharing it and one of them acquired its own permission path.
 *
 * Two things this cost to get right, both worth knowing before editing it.
 * `root` is single-session (the server logs MultiSessions = 0), so the two
 * sessions cannot overlap — hence the scopes. And a native connection string is
 * a transport::TransportString ("TCP;Active;Host=...;Port=..."), not the
 * host:port the client settings file carries; the host:port form connects to
 * nothing and reads as a server fault.
 */
TEST_P(ClientServerE2eTest, Transmission_AddRuleAgreesAcrossTransports) {
  if (Topology() != ServerTopology::Cluster || Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "opens both a native and an OPC UA session itself, so it "
                    "runs once — under OpcUa_Cluster";
  if (UsesExternalServer())
    GTEST_SKIP() << "adds a node to the deployment's configuration; scoped to "
                    "the cluster this suite owns";

  StartServer();

  // `root` is single-session (the server logs MultiSessions = 0 for it), so the
  // two transports cannot be connected at once — the second login is refused
  // outright, which reads as a test bug rather than as the policy it is. Each
  // session therefore gets its own scope and disconnects before the next one
  // opens.
  std::optional<TransmissionDestination> destination;
  scada::StatusCode opcua_status{};
  scada::StatusCode remote_status{};
  // The id each transport reported for the node it created, and what deleting
  // BY that id answered. Both are assertions, not diagnostics — see the
  // "reported id" block at the end.
  scada::NodeId opcua_node_id;
  scada::NodeId remote_node_id;
  scada::StatusCode opcua_delete_status{};
  scada::StatusCode remote_delete_status{};

  const auto make_item = [&destination](std::u16string_view name) {
    return scada::AddNodesItem{.parent_id = destination->device_id,
                               .node_class = scada::NodeClass::Object,
                               .type_definition_id = destination->item_type_id,
                               .attributes = scada::NodeAttributes{
                                   .display_name = scada::LocalizedText{name}}};
  };

  {
    ProxyOpcUaSession opcua_session;
    ASSERT_TRUE(opcua_session.Connect(opcua_port_));

    // The edges' address spaces reach the proxy asynchronously after startup,
    // so the destination is not there the instant the proxy accepts a session.
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while (!destination && std::chrono::steady_clock::now() < deadline) {
      destination = FindTransmissionDestination(opcua_session, kDevicesRoot);
      if (!destination)
        std::this_thread::sleep_for(std::chrono::milliseconds{250});
    }
    ASSERT_TRUE(destination.has_value())
        << "no transmission destination under Devices: the fixture has no "
           "device whose type declares a <TransmissionItem> placeholder, so "
           "this test has nothing to add a rule to";
    ASSERT_FALSE(destination->item_type_id.is_null())
        << "the <TransmissionItem> placeholder carried no TypeDefinition, so "
           "the rule type is unknown";

    auto added = opcua_session.AddNode(make_item(u"E2eRuleOpcUa"));
    ASSERT_TRUE(added.ok())
        << "OPC UA AddNodes call failed: " << ::ToString(added.status());
    ASSERT_EQ(added->size(), 1u);
    opcua_status = added->front().status_code;
    opcua_node_id = added->front().added_node_id;
    // Clean up before comparing, so a disagreement does not also leak a node
    // into the fixture's configuration. The delete goes through the REPORTED
    // id rather than a re-browse, so its status is evidence about that id.
    if (scada::IsGood(opcua_status)) {
      auto deleted = opcua_session.DeleteNode(opcua_node_id);
      if (deleted.ok() && !deleted->empty())
        opcua_delete_status = deleted->front();
    }
  }

  {
    ProxyRemoteSession remote_session;
    ASSERT_TRUE(remote_session.Connect(remote_port_))
        << "the native session could not log in after the OPC UA one closed";

    // POSITIVE CONTROL, and the test is close to worthless without it. The
    // assertion below is that the two transports AGREE, and "both refused"
    // satisfies that just as well when the native session is simply broken —
    // an unauthenticated session, a wrong endpoint, a transport that never
    // reaches the server. So first prove this session can get Good out of
    // AddNodes at all, using the one route the suite already knows works: a
    // file under the FileSystem root, whose aggregation link presents `svc`.
    // Measured 2026-08-31: this returns Good while the transmission add on the
    // same session returns Bad_UserAccessDenied, which is what makes the
    // agreement below evidence rather than a coincidence.
    {
      constexpr std::string_view kProbe = "native transport control";
      auto control = remote_session.AddNode(scada::AddNodesItem{
          .parent_id = kFileSystemRoot,
          .node_class = scada::NodeClass::Variable,
          .type_definition_id = kFileTypeId,
          .attributes = scada::NodeAttributes{
              .display_name = scada::LocalizedText{u"native-control.txt"},
              .value = scada::ByteString{kProbe.begin(), kProbe.end()}}});
      ASSERT_TRUE(control.ok()) << "native AddNodes control call failed: "
                                << ::ToString(control.status());
      ASSERT_EQ(control->size(), 1u);
      ASSERT_TRUE(scada::IsGood(control->front().status_code))
          << "the native session cannot add a node anywhere (status "
          << static_cast<std::uint32_t>(control->front().status_code)
          << "), so it proves nothing about the transmission add below";
      (void)remote_session.DeleteNode(control->front().added_node_id);
    }

    auto added = remote_session.AddNode(make_item(u"E2eRuleRemote"));
    ASSERT_TRUE(added.ok())
        << "native AddNodes call failed: " << ::ToString(added.status());
    ASSERT_EQ(added->size(), 1u);
    remote_status = added->front().status_code;
    remote_node_id = added->front().added_node_id;
    if (scada::IsGood(remote_status)) {
      auto deleted = remote_session.DeleteNode(remote_node_id);
      if (deleted.ok() && !deleted->empty())
        remote_delete_status = deleted->front();
    }
  }

  EXPECT_EQ(static_cast<std::uint32_t>(remote_status),
            static_cast<std::uint32_t>(opcua_status))
      << "the two client transports disagree about adding a transmission rule "
         "to "
      << destination->device_id.ToString()
      << " — native=" << static_cast<std::uint32_t>(remote_status)
      << " opcua=" << static_cast<std::uint32_t>(opcua_status)
      << ". They are wired to the same root node-management service, so a "
         "difference means the endpoint modules have stopped sharing it.";

  // The shared answer is now Good, and that IS asserted. It was not when this
  // test was written: the fixture's proxy aggregated its edges anonymously, so
  // an anonymous downstream session was denied the forwarded AddNodes and both
  // transports got Bad_UserAccessDenied. The edge links present `svc` since
  // 2026-09-06 (e2e_cluster.cpp), which is the same fix dev/local-cluster took
  // under backlog 702. Asserting the value means a regression to the anonymous
  // link fails here rather than passing as "they still agree".
  EXPECT_TRUE(scada::IsGood(opcua_status))
      << "adding a transmission rule over OPC UA was refused with status "
      << static_cast<std::uint32_t>(opcua_status)
      << ". 32816 (Bad_UserAccessDenied) means the proxy's downstream session "
         "to the edge is anonymous again — check the aggregation entries in "
         "common/test/e2e/e2e_cluster.cpp.";
  EXPECT_TRUE(scada::IsGood(remote_status))
      << "adding a transmission rule over the native transport was refused "
         "with status "
      << static_cast<std::uint32_t>(remote_status);

  // The REPORTED id, which is a separate defect from the status and was live
  // in this tree until 2026-08-31. `ConfigurationManager::CreateNodes`
  // returned status codes only, and a remote-config edge allocates a
  // namespace-only placeholder while the config server picks the identifier —
  // so with nowhere to carry the assigned id the edge reported the
  // placeholder, and AddNodes answered Good with a null/wrong node id. A
  // caller that trusts it (the Qt inspector selects the rule it just created)
  // then addresses a node that does not exist. Deleting BY the reported id is
  // what distinguishes a real id from a plausible-looking one; a re-browse
  // would pass with either.
  if (scada::IsGood(opcua_status)) {
    EXPECT_FALSE(opcua_node_id.is_null())
        << "AddNodes returned Good over OPC UA but reported a null node id";
    EXPECT_TRUE(scada::IsGood(opcua_delete_status))
        << "deleting the rule by the id AddNodes reported ("
        << opcua_node_id.ToString() << ") failed with status "
        << static_cast<std::uint32_t>(opcua_delete_status)
        << ", so that id does not address the node that was created";
  }
  if (scada::IsGood(remote_status)) {
    EXPECT_FALSE(remote_node_id.is_null())
        << "AddNodes returned Good over the native transport but reported a "
           "null node id";
    EXPECT_TRUE(scada::IsGood(remote_delete_status))
        << "deleting the rule by the id AddNodes reported ("
        << remote_node_id.ToString() << ") failed with status "
        << static_cast<std::uint32_t>(remote_delete_status);
  }
}

TEST_P(ClientServerE2eTest, Events_HistoryReadThroughProxy) {
  // Event history is the historian tier's (ADR 0002/0004: edges run no history
  // module; the events module stays framework-embedded and the historian's
  // DataCollector subscribes to system events and files them in its event
  // database). The client-visible path under test: HistoryReadEvents rooted at
  // the Server object → proxy → history-link (the historian registered with
  // the "HD" capability) → historian event DB. Only the Cluster topology has
  // that seam, and the direct session always speaks OPC UA, so it runs once.
  if (Topology() != ServerTopology::Cluster || Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "event history needs the historian tier behind the proxy; "
                    "the direct-session check runs once, under OpcUa";
  // ProxyOpcUaSession dials 127.0.0.1 — the direct-session checks only address
  // a cluster this process launched.
  if (UsesExternalServer())
    GTEST_SKIP() << "direct proxy session addresses the locally launched "
                    "cluster only";

  // The window must cover the tiers' startup burst of system events (module
  // and device state events raised while the cluster comes up), which is what
  // the historian collects — freeze the start before the tiers exist.
  const scada::Time window_start = scada::Now() - std::chrono::minutes(1);

  StartServer();

  ProxyOpcUaSession session;
  ASSERT_TRUE(session.Connect(opcua_port_));

  // The historian's event subscription and its write batching are
  // asynchronous; poll until stored events come back through the proxy.
  scada::StatusOr<scada::HistoryReadEventsResult> result{
      scada::StatusCode::Bad};
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{30};
  while (std::chrono::steady_clock::now() < deadline) {
    result = session.ReadEventHistory(window_start,
                                      scada::Now() + std::chrono::minutes(1));
    if (result.ok() && !result->events.empty())
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds{500});
  }
  ASSERT_TRUE(result.ok()) << "HistoryReadEvents via the proxy failed: "
                           << ::ToString(result.status());
  ASSERT_FALSE(result->events.empty())
      << "HistoryReadEvents via the proxy returned no events: the historian "
         "collected no system events from the cluster startup, or the "
         "proxy's history link did not route the read to it";

  // Every returned event must be a well-formed, fully-populated record — this
  // locks the events OPC UA alignment invariants across the wire and the
  // historian's store: a non-empty event id, a resolvable type, a source node,
  // timestamps inside the requested window, and Severity in the OPC UA 1..1000
  // range (Part 5 §6.4.2).
  for (const scada::Event& event : result->events) {
    EXPECT_TRUE(event.is_valid())
        << "stored event is not valid; type " << event.event_type_id.ToString();
    EXPECT_FALSE(event.event_type_id.is_null());
    EXPECT_FALSE(event.source_node_id.is_null())
        << "event has no source node; type " << event.event_type_id.ToString();
    EXPECT_GE(event.severity, 1u);
    EXPECT_LE(event.severity, 1000u);
    EXPECT_GE(event.time, window_start)
        << "event time precedes the requested window";
  }
}

// A scheduled report, end to end: the Client's own AddNodes puts it into the
// configuration tier, the historian picks it up from the change notification,
// the Run Now call reaches the historian through the proxy, and the result
// comes back as the history of the report's Results variable. Each hop crosses
// a tier, and the unit tests cover none of the crossings.
TEST_P(ClientServerE2eTest, Reports_RunNowAndReadResultThroughProxy) {
  if (Topology() != ServerTopology::Cluster || Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "reports are the historian's, behind the proxy; the "
                    "direct-session check runs once, under OpcUa";
  if (UsesExternalServer())
    GTEST_SKIP() << "adds a node to the deployment's configuration; scoped to "
                    "the locally launched cluster";

  // Gives TIT.4 an archive; a report over an object without one fails.
  EnableSimulatedHistory();
  StartServer();

  ProxyOpcUaSession session;
  ASSERT_TRUE(session.Connect(opcua_port_));

  namespace id = scada::history::id;
  scada::StatusOr<std::vector<scada::AddNodesResult>> added =
      session.AddNode(scada::AddNodesItem{
          .parent_id = id::Reports,
          .node_class = scada::NodeClass::Object,
          .type_definition_id = id::ReportType,
          .attributes = {.display_name = scada::LocalizedText{u"E2E report"}}});
  ASSERT_TRUE(added.ok()) << ::ToString(added.status());
  ASSERT_EQ(added->size(), 1u);
  ASSERT_TRUE(scada::IsGood(added->front().status_code))
      << "AddNodes status "
      << static_cast<std::uint32_t>(added->front().status_code);
  const scada::NodeId report_id = added->front().added_node_id;

  // AddNodes carries no property values, so the Client writes them next.
  constexpr scada::Int32 kPreviousDay = 0;
  const auto property = [&report_id](std::string_view name,
                                     scada::Variant value) {
    return scada::WriteValue{
        .node_id = scada::MakeNestedNodeId(report_id, name),
        .value = std::move(value)};
  };
  const scada::StatusOr<std::vector<scada::StatusCode>> written = session.Write(
      {property("Items", scada::String{"TIT.4"}),
       property("Period", kPreviousDay), property("Interval", scada::Int32{60}),
       property("TimeZone", scada::String{"Europe/Moscow"})});
  ASSERT_TRUE(written.ok()) << ::ToString(written.status());
  EXPECT_THAT(*written, testing::Each(testing::Truly(
                            [](scada::StatusCode c) { return IsGood(c); })));

  // The historian learns of the new report asynchronously; until then the call
  // has no node to reach.
  scada::Status call_status = scada::StatusCode::Bad;
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{30};
  while (std::chrono::steady_clock::now() < deadline) {
    call_status = session.Call(report_id, id::ReportType_Start).status();
    if (call_status)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds{500});
  }
  // The call answers when the run starts; the status then tells how it goes.
  scada::String run_status;
  do {
    run_status =
        session.ReadValue(scada::MakeNestedNodeId(report_id, "LastRunStatus"))
            .value.get_or(scada::String{});
    if (!call_status || run_status != scada::kReportRunning)
      break;
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
  } while (std::chrono::steady_clock::now() < deadline);
  ASSERT_TRUE(call_status) << ::ToString(call_status)
                           << "; LastRunStatus: " << run_status;
  ASSERT_EQ(run_status, scada::kReportSucceeded);

  const scada::StatusOr<ReportResults> results = session.ReadReport(report_id);
  ASSERT_TRUE(results.ok()) << ::ToString(results.status());
  ASSERT_EQ(results->values.size(), 1u);
  const scada::StatusOr<scada::ReportTable> table = scada::ParseReportCsv(
      results->values.front().value.get_or(scada::String{}));
  ASSERT_TRUE(table.ok()) << ::ToString(table.status());
  ASSERT_EQ(table->columns.size(), 1u);
  EXPECT_EQ(table->columns.front().node_id,
            (scada::NodeId{4, scada::NamespaceIndexes::TIT}));
  // Moscow keeps one offset all year, so every day has 24 hours.
  EXPECT_EQ(table->rows.size(), 24u);

  // The list shows the run: when it was, and when the next one is.
  EXPECT_FALSE(
      session.ReadValue(scada::MakeNestedNodeId(report_id, "LastRunTime"))
          .value.is_null());
  EXPECT_FALSE(
      session.ReadValue(scada::MakeNestedNodeId(report_id, "NextRunTime"))
          .value.is_null());

  // Deleting the report takes its results along.
  const scada::StatusOr<std::vector<scada::StatusCode>> deleted =
      session.DeleteNode(report_id);
  ASSERT_TRUE(deleted.ok());
  ASSERT_EQ(deleted->size(), 1u);
  EXPECT_TRUE(scada::IsGood(deleted->front()));
}

// The standard audit types this server raises (opcua_base.xml): who signed
// in, who failed to, and every account and role change.
bool IsSecurityAuditEvent(const scada::Event& event) {
  if (event.event_type_id.namespace_index() != 0 ||
      event.event_type_id.type() != scada::NodeIdType::Numeric) {
    return false;
  }
  switch (event.event_type_id.numeric_id()) {
    case scada::id::AuditEventType:
    case scada::id::AuditSecurityEventType:
    case scada::id::AuditSessionEventType:
    case 2071:  // AuditCreateSessionEventType
    case scada::id::AuditActivateSessionEventType:
    case scada::id::AuditUpdateEventType:
    case scada::id::AuditWriteUpdateEventType:
    case scada::id::AuditUpdateMethodEventType:
      return true;
    default:
      return false;
  }
}

// "type xN, ..." for every EventTypeId in `events`, for failure messages.
std::string DescribeEventTypes(std::span<const scada::Event> events) {
  std::map<std::string, int> counts;
  for (const scada::Event& event : events)
    ++counts[event.event_type_id.ToString()];
  std::string description;
  for (const auto& [type, count] : counts) {
    if (!description.empty())
      description += ", ";
    description += type + " x" + std::to_string(count);
  }
  return description.empty() ? "nothing" : description;
}

// The port of an OPC UA endpoint given as host:port or as a URL.
int PortOf(std::string_view endpoint) {
  const std::size_t colon = endpoint.rfind(':');
  return colon == std::string_view::npos
             ? 0
             : std::stoi(std::string{endpoint.substr(colon + 1)});
}

// The security audit trail is the security administrator's (OPC UA Part 2
// §4.14.1, https://reference.opcfoundation.org/Core/Part2/v105/docs/4.14):
// the server withholds AuditEventType and its standard subtypes from every
// session without the SecurityAdmin role, live and from history (Part 3 §8.55
// PermissionType bit 11 ReceiveEvents,
// https://reference.opcfoundation.org/Core/Part3/v105/docs/8.55; backlog
// 1106). Runs against the cluster this suite launches, or against a running
// one (dev/local-cluster) when SCADA_E2E_EXTERNAL_OPCUA_HOST names its proxy
// and SCADA_E2E_EXTERNAL_OPERATOR_USER / _PASSWORD a non-administrator.
TEST_P(ClientServerE2eTest, Events_AuditTrailReachesOnlyTheSecurityAdmin) {
  if (Topology() != ServerTopology::Cluster || Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "the direct proxy sessions run once, under Cluster/OpcUa";

  const ExternalServerTarget* external = GetExternalServerTarget();
  std::u16string admin_user = u"root";
  std::u16string admin_password;
  // The fixture's guest holds no access rights: an Observer, which lacks
  // SecurityAdmin exactly as an operator does.
  std::u16string operator_user = u"guest";
  std::u16string operator_password;
  if (external) {
    const char* user = std::getenv("SCADA_E2E_EXTERNAL_OPERATOR_USER");
    if (!user || !*user)
      GTEST_SKIP() << "set SCADA_E2E_EXTERNAL_OPERATOR_USER (and _PASSWORD) "
                      "to a non-administrator of the external deployment";
    const char* password = std::getenv("SCADA_E2E_EXTERNAL_OPERATOR_PASSWORD");
    operator_user = UtfConvert<char16_t>(user);
    operator_password = UtfConvert<char16_t>(password ? password : "");
    admin_user = UtfConvert<char16_t>(external->user);
    admin_password = UtfConvert<char16_t>(external->password);
  }

  // A running deployment raised its startup audit (its tiers' own sessions)
  // before this test began; a launched one raises it after this instant.
  const scada::Time window_start =
      scada::Now() -
      (external ? std::chrono::hours(24) : std::chrono::hours(1));
  StartServer();
  const int port = external ? PortOf(external->opcua_host) : opcua_port_;

  ProxyOpcUaSession admin;
  ASSERT_TRUE(admin.Connect(port, admin_user, admin_password));
  ProxyOpcUaSession operator_session;
  ASSERT_TRUE(operator_session.Connect(port, operator_user, operator_password));
  ASSERT_TRUE(admin.SubscribeServerEvents());
  ASSERT_TRUE(operator_session.SubscribeServerEvents());

  // Let both subscriptions settle on the server before anything is raised.
  ProxyOpcUaSession::PumpUntil({&admin, &operator_session},
                               std::chrono::seconds{2}, [] { return false; });

  // Live: a failed sign-in, which the proxy raises as an
  // AuditActivateSessionEventType.
  {
    ProxyOpcUaSession intruder;
    EXPECT_FALSE(intruder.Connect(port, admin_user, u"e2e-wrong-password"));
  }
  EXPECT_TRUE(ProxyOpcUaSession::PumpUntil(
      {&admin, &operator_session}, std::chrono::seconds{30},
      [&] {
        return std::ranges::any_of(admin.received_events(),
                                   IsSecurityAuditEvent);
      }))
      << "the administrator never received a sign-in's audit event; it "
         "received "
      << DescribeEventTypes(admin.received_events());
  // The administrator has it, so it was raised; give the operator's
  // subscription the same chance to (wrongly) deliver it.
  ProxyOpcUaSession::PumpUntil({&admin, &operator_session},
                               std::chrono::seconds{3}, [] { return false; });
  EXPECT_FALSE(std::ranges::any_of(operator_session.received_events(),
                                   IsSecurityAuditEvent))
      << "a session without SecurityAdmin received the security audit trail: "
      << DescribeEventTypes(operator_session.received_events());

  // History: the archive keeps the audit trail, and hands it back to the
  // administrator alone.
  const auto read_history = [&](ProxyOpcUaSession& session) {
    return session.ReadEventHistory(window_start,
                                    scada::Now() + std::chrono::minutes(1));
  };
  scada::StatusOr<scada::HistoryReadEventsResult> admin_history{
      scada::StatusCode::Bad};
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{30};
  while (std::chrono::steady_clock::now() < deadline) {
    admin_history = read_history(admin);
    if (admin_history.ok() &&
        std::ranges::any_of(admin_history->events, IsSecurityAuditEvent)) {
      break;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds{500});
  }
  ASSERT_TRUE(admin_history.ok()) << ::ToString(admin_history.status());
  EXPECT_TRUE(std::ranges::any_of(admin_history->events, IsSecurityAuditEvent))
      << "the administrator read no audit event back from history; it read "
      << DescribeEventTypes(admin_history->events);

  const scada::StatusOr<scada::HistoryReadEventsResult> operator_history =
      read_history(operator_session);
  ASSERT_TRUE(operator_history.ok()) << ::ToString(operator_history.status());
  EXPECT_FALSE(
      std::ranges::any_of(operator_history->events, IsSecurityAuditEvent))
      << "a session without SecurityAdmin read the security audit trail back: "
      << DescribeEventTypes(operator_history->events);
  // Everything else still reaches the operator: its history is exactly the
  // administrator's without the audit trail. Non-audit events the
  // administrator read before the operator did are all there, and the operator
  // read nothing the administrator cannot read after it.
  const auto non_audit_ids = [](std::span<const scada::Event> events) {
    std::set<scada::EventId> ids;
    for (const scada::Event& event : events) {
      if (!IsSecurityAuditEvent(event))
        ids.insert(event.event_id);
    }
    return ids;
  };
  const std::set<scada::EventId> operator_ids =
      non_audit_ids(operator_history->events);
  EXPECT_TRUE(
      std::ranges::includes(operator_ids, non_audit_ids(admin_history->events)))
      << "the operator lost events that are not audit events";
  const scada::StatusOr<scada::HistoryReadEventsResult> admin_history_after =
      read_history(admin);
  ASSERT_TRUE(admin_history_after.ok())
      << ::ToString(admin_history_after.status());
  EXPECT_TRUE(std::ranges::includes(non_audit_ids(admin_history_after->events),
                                    operator_ids))
      << "the operator read events the administrator cannot";
}

// The analog item TIT.3 (`AnalogItemType` row 3 of the fixture, namespace TIT
// = 2 in common/model/nodesets/namespaces.csv) and DataItemType_WriteManual
// (common/model/nodesets/extra_node_ids.csv), literals for kFileSystemRoot's
// reason. TIT.3 has no input channel, so manual input is its only source.
const scada::NodeId kLimitAlarmItem{3, 2};
const scada::NodeId kWriteManualMethod{230, 7};
// The Hi limit the test gives TIT.3, and a value on each side of it.
constexpr double kLimitHi = 50.0;
constexpr double kNormalValue = 10.0;
constexpr double kHiValue = 80.0;

// The notifications of `condition_id` among `events`.
std::vector<scada::Event> ConditionNotifications(
    std::span<const scada::Event> events,
    const scada::NodeId& condition_id) {
  std::vector<scada::Event> notifications;
  for (const scada::Event& event : events) {
    if (event.condition_id == condition_id)
      notifications.push_back(event);
  }
  return notifications;
}

// "id=… active=… acked=…" per notification, for failure messages.
std::string DescribeNotifications(std::span<const scada::Event> events) {
  std::ostringstream description;
  for (const scada::Event& event : events) {
    description << "{id=" << event.event_id << " active=" << event.active
                << " acked=" << event.acked << "} ";
  }
  return events.empty() ? "nothing" : description.str();
}

// Whether an edge's events reach the historian's archive. Edges link no history
// module (ADR 0002), so they do only because the historian subscribes to each
// edge's events (historyCollection sources with "events": true; backlog 1203).
// Events_LimitAlarmThroughProxy checks the archive half of the alarm's life
// while this is true.
constexpr bool kEdgeEventsReachTheArchive = true;

// A limit alarm through its ISA-18.2 states, across real tiers (backlog 1150):
// an analog item crosses its Hi limit and comes back. Live, the proxy forwards
// the edge's two Condition notifications with their ConditionId and
// ActiveState (OPC UA Part 9 §5.8.2 AlarmConditionType,
// https://reference.opcfoundation.org/Core/Part9/v105/docs/5.8.2). From the
// archive, the proxy's HistoryReadEvents(UNACKED|RETAINED) — the read a
// client's alarm list makes on connect — keeps the activation while it stands
// although acknowledged, keeps the unacknowledged return to normal, and drops
// the Condition once both are acknowledged: Part 9's Retain (Part 9 §5.5.2
// ConditionType,
// https://reference.opcfoundation.org/Core/Part9/v105/docs/5.5.2;
// docs/server/events-opcua-alignment.md §6.1).
TEST_P(ClientServerE2eTest, Events_LimitAlarmThroughProxy) {
  if (Topology() != ServerTopology::Cluster || Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "the Condition crosses an edge and the proxy, which only "
                    "the Cluster topology has; the direct-session check runs "
                    "once, under OpcUa";
  if (UsesExternalServer())
    GTEST_SKIP() << "the limit is seeded into the configuration the suite "
                    "launches the cluster with";

  const scada::Time window_start = scada::Now() - std::chrono::minutes(1);
  // Detached from its simulation signal, so only the test moves TIT.3. It
  // sits in the simulated group, where the random signal SIM_ITEM.2 sets it
  // every second, so the random walk crossed the limit on its own and could
  // raise a second activation, or swallow the test's crossing.
  AddConfigurationSql(
      "UPDATE AnalogItemType SET LimitHi=" + std::to_string(kLimitHi) +
      ", HasSimulationSignalNS=NULL, HasSimulationSignalID=NULL "
      "WHERE ID=3;");
  EnableSingleOwnerItems();
  StartServer();

  ProxyOpcUaSession session;
  ASSERT_TRUE(session.Connect(opcua_port_));
  // The item alarms with the Condition fields, as the Qt client's event
  // journal asks for them (EventFilter::Fields::kScadaWithConditions). Not the
  // whole process stream the journal takes: the edges raise device events
  // every second, and a burst of them can push an alarm out of the item's
  // queue before a Publish collects it (see SubscribeServerEvents).
  ASSERT_TRUE(session.SubscribeServerEvents(scada::EventFilter{
      .of_type = {scada::data_items::id::ItemAlarmEventType},
      .fields = scada::EventFilter::Fields::kScadaWithConditions}));
  ProxyOpcUaSession::PumpUntil({&session}, std::chrono::seconds{2},
                               [] { return false; });

  // Writes TIT.3 the way the Qt client's manual input does (WriteModel). The
  // proxy's link to the edges comes up after its listener, so a write may need
  // retrying.
  const auto write_manual = [&](double value) {
    scada::Status status{scada::StatusCode::Bad};
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds{20};
    while (std::chrono::steady_clock::now() < deadline) {
      status = session.Call(kLimitAlarmItem, kWriteManualMethod,
                            {scada::Variant{value}, scada::Variant{false}});
      if (status)
        break;
      std::this_thread::sleep_for(std::chrono::milliseconds{250});
    }
    return status;
  };
  // Pumps the live subscription until a notification of TIT.3 with ActiveState
  // `active` has arrived.
  const auto await_live = [&](bool active) {
    return ProxyOpcUaSession::PumpUntil(
        {&session}, std::chrono::seconds{30}, [&] {
          return std::ranges::any_of(
              ConditionNotifications(session.received_events(),
                                     kLimitAlarmItem),
              [active](const scada::Event& event) {
                return event.active == active;
              });
        });
  };

  // --- Live -----------------------------------------------------------------
  // A first value inside the band, so the crossing below is a change from a
  // known state rather than the item's first value, which raises nothing.
  ASSERT_TRUE(write_manual(kNormalValue))
      << "WriteManual on TIT.3 through the proxy failed";
  ASSERT_TRUE(write_manual(kHiValue));
  ASSERT_TRUE(await_live(/*active=*/true))
      << "the proxy never forwarded TIT.3's activation; of all it forwarded ("
      << DescribeEventTypes(session.received_events()) << "), TIT.3's were "
      << DescribeNotifications(ConditionNotifications(session.received_events(),
                                                      kLimitAlarmItem));
  ASSERT_TRUE(write_manual(kNormalValue));
  ASSERT_TRUE(await_live(/*active=*/false))
      << "the proxy never forwarded TIT.3's return to normal; it forwarded "
      << DescribeNotifications(ConditionNotifications(session.received_events(),
                                                      kLimitAlarmItem));
  for (const scada::Event& event :
       ConditionNotifications(session.received_events(), kLimitAlarmItem)) {
    EXPECT_NE(event.event_id, 0u) << "a forwarded notification has no EventId";
    EXPECT_FALSE(event.acked);
  }

  // --- Archive --------------------------------------------------------------
  if (!kEdgeEventsReachTheArchive)
    GTEST_SKIP() << "an edge's events do not reach the historian, so the "
                    "retained read has nothing of TIT.3's to return";

  const scada::EventFilter retained_filter{
      .types = scada::EventFilter::UNACKED | scada::EventFilter::RETAINED};
  std::vector<scada::Event> retained;
  // Re-reads TIT.3's notifications in the proxy's retained read until
  // `done(retained)` holds; false on the timeout. The proxy's forwarding and
  // the historian's write batching are asynchronous.
  const auto poll_retained =
      [&](const std::function<bool(std::span<const scada::Event>)>& done) {
        const auto deadline =
            std::chrono::steady_clock::now() + std::chrono::seconds{30};
        for (;;) {
          const scada::StatusOr<scada::HistoryReadEventsResult> result =
              session.ReadEventHistory(window_start,
                                       scada::Now() + std::chrono::minutes(1),
                                       retained_filter);
          retained = result.ok() ? ConditionNotifications(result->events,
                                                          kLimitAlarmItem)
                                 : std::vector<scada::Event>{};
          if (done(retained))
            return true;
          if (std::chrono::steady_clock::now() >= deadline)
            return false;
          std::this_thread::sleep_for(std::chrono::milliseconds{500});
        }
      };
  // Acknowledges one notification the way the Qt client does against our own
  // server (EventAckQueue): the Server object's Acknowledge with the EventIds.
  const auto acknowledge = [&](scada::EventId event_id) {
    return session.Call(
        scada::NodeId{scada::id::Server},
        scada::NodeId{scada::id::AcknowledgeableConditionType_Acknowledge},
        {scada::Variant{std::vector<scada::EventId>{event_id}},
         scada::Variant{scada::Now()}});
  };
  const auto is_active_unacked = [](const scada::Event& event) {
    return event.active && !event.acked;
  };
  const auto is_return_unacked = [](const scada::Event& event) {
    return !event.active && !event.acked;
  };

  // Settle the live phase's crossing: both of its notifications are
  // unacknowledged, so both are retained until acknowledged.
  ASSERT_TRUE(poll_retained([&](std::span<const scada::Event> events) {
    return std::ranges::any_of(events, is_active_unacked) &&
           std::ranges::any_of(events, is_return_unacked);
  })) << "the retained read never returned the live phase's two "
         "notifications; it returned "
      << DescribeNotifications(retained);
  for (const scada::Event& event : std::vector<scada::Event>{retained})
    ASSERT_TRUE(acknowledge(event.event_id));
  ASSERT_TRUE(poll_retained([](std::span<const scada::Event> events) {
    return events.empty();
  })) << "TIT.3 stayed retained after both notifications were acknowledged: "
      << DescribeNotifications(retained);

  // Unacknowledged and active.
  ASSERT_TRUE(write_manual(kHiValue));
  ASSERT_TRUE(poll_retained([&](std::span<const scada::Event> events) {
    return std::ranges::any_of(events, is_active_unacked);
  })) << "the retained read never returned TIT.3's activation; it returned "
      << DescribeNotifications(retained);
  const scada::EventId activation_id =
      std::ranges::find_if(retained, is_active_unacked)->event_id;

  // Acknowledged and still active: retained. The proxy routes Acknowledge to
  // the historian, which holds the archive; the acknowledged copy it raises
  // reaches the proxy's subscribers live as well.
  ASSERT_TRUE(acknowledge(activation_id));
  EXPECT_TRUE(ProxyOpcUaSession::PumpUntil(
      {&session}, std::chrono::seconds{30},
      [&] {
        return std::ranges::any_of(
            ConditionNotifications(session.received_events(), kLimitAlarmItem),
            [&](const scada::Event& event) {
              return event.event_id == activation_id && event.acked;
            });
      }))
      << "the proxy's subscribers never saw the acknowledgement; TIT.3's "
         "notifications were "
      << DescribeNotifications(ConditionNotifications(session.received_events(),
                                                      kLimitAlarmItem));
  EXPECT_TRUE(poll_retained([&](std::span<const scada::Event> events) {
    return std::ranges::any_of(events, [&](const scada::Event& event) {
      return event.event_id == activation_id && event.acked;
    });
  })) << "an acknowledged alarm that still stands left the retained read, or "
         "its acknowledgement never reached the archive; it returned "
      << DescribeNotifications(retained);

  // Returned to normal, unacknowledged: the return is retained, and the
  // acknowledged activation it supersedes is not.
  ASSERT_TRUE(write_manual(kNormalValue));
  ASSERT_TRUE(poll_retained([&](std::span<const scada::Event> events) {
    return std::ranges::any_of(events, is_return_unacked);
  })) << "the retained read never returned TIT.3's return to normal; it "
         "returned "
      << DescribeNotifications(retained);
  EXPECT_FALSE(std::ranges::any_of(retained,
                                   [&](const scada::Event& event) {
                                     return event.event_id == activation_id;
                                   }))
      << "the acknowledged activation stayed retained after the return to "
         "normal: "
      << DescribeNotifications(retained);
  const scada::EventId return_id =
      std::ranges::find_if(retained, is_return_unacked)->event_id;

  // Acknowledged and returned to normal: the Condition leaves the read.
  ASSERT_TRUE(acknowledge(return_id));
  EXPECT_TRUE(poll_retained([](std::span<const scada::Event> events) {
    return events.empty();
  })) << "TIT.3 stayed in the retained read after its return to normal was "
         "acknowledged: "
      << DescribeNotifications(retained);
}

TEST_P(ClientServerE2eTest, Connect_Success) {
  WriteClientSettings(/*password=*/"");
  StartServer();
  StartClient();

  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for client startup/status signal";
  const auto status = ReadFileOrEmpty(status_file_);
  EXPECT_TRUE(ContainsInDirectory(client_log_dir_, kStartupCompletedLog))
      << "Client did not log startup completion; status: " << status;
  EXPECT_TRUE(status.empty() || status == "success")
      << "Unexpected client status while waiting for startup: " << status;
  EXPECT_TRUE(client_.IsRunning()) << "Client exited unexpectedly after login";

  ExpectServerAuthLog();
  ExpectProcessesRemainRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting for the post-login session to remain stable");
}

TEST_P(ClientServerE2eTest, Connect_Success_LoadsObjectTree) {
  WriteClientSettings(/*password=*/"");
  StartServer();
  StartClient(
      {"--test-object-view-values-file=" + object_view_values_file_.string()});

  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for client startup/status signal";
  const auto status = ReadFileOrEmpty(status_file_);
  ASSERT_TRUE(ContainsInDirectory(client_log_dir_, kStartupCompletedLog))
      << "Client did not log startup completion; status: " << status;
  ASSERT_TRUE(status.empty() || status == "success")
      << "Unexpected client status while waiting for startup: " << status;
  ASSERT_TRUE(client_.IsRunning()) << "Client exited unexpectedly after login";

  ASSERT_TRUE(WaitForObjectTreeReady())
      << "Timed out waiting for object tree ready signal; status: "
      << ReadFileOrEmpty(status_file_);
  const auto child_count = FindLoggedObjectTreeChildCount(client_log_dir_);
  ASSERT_TRUE(child_count)
      << "Client reported startup ready but client logs never showed a "
         "completed object tree fetch";
  EXPECT_GT(*child_count, 0)
      << "Client loaded the object tree root but did not materialize any "
         "first-level children";
  const auto object_values_report = WaitForObjectViewValuesReport();
  EXPECT_NE(object_values_report.find("object-view-values: ok"),
            std::string::npos)
      << object_values_report;

  ExpectServerAuthLog();
  ExpectProcessesRemainRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting for the object tree to remain available after login");
}

TEST_P(ClientServerE2eTest, Connect_Success_ExpandsObjectTreeLabels) {
  // Runs under every topology. Cluster used to be skipped for "nested
  // station/group DisplayNames don't come through aggregation"; that premise no
  // longer holds — retested 2026-08-02 with the skip removed, both Cluster
  // parameterizations passed 4/4 runs each at a steady ~30 s.
  //
  // This case is the suite's only assertion on sustained round-trip throughput:
  // each tree level is a round trip whose result the next level needs, so it
  // fails outright — not slowly — when the client cannot keep up with the
  // server's notification stream. That is what it caught on 2026-08-02 (both
  // remote read loops resized a 16 MiB buffer per message; see
  // docs/client/message-loop.md §9). A failure reporting label[0] and nothing
  // below it means the tree never expanded at all, not that it expanded slowly.
  WriteClientSettings(/*password=*/"");
  StartServer();
  StartClient(
      {"--test-object-tree-labels-file=" + object_tree_labels_file_.string()});

  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for client startup/status signal";
  const auto status = ReadFileOrEmpty(status_file_);
  ASSERT_TRUE(ContainsInDirectory(client_log_dir_, kStartupCompletedLog))
      << "Client did not log startup completion; status: " << status;
  ASSERT_TRUE(status.empty() || status == "success")
      << "Unexpected client status while waiting for startup: " << status;
  ASSERT_TRUE(client_.IsRunning()) << "Client exited unexpectedly after login";

  const auto report = WaitForObjectTreeLabelsReport();
  ASSERT_NE(report.find("object-tree-labels: ok"), std::string::npos) << report;
  if (UsesExternalServer()) {
    // A deployment carries its own dataset, so the fixture's names are not a
    // property of a working client. Assert the structure instead: four levels
    // deep and every one of them settled. See CountSettledObjectTreeLabels.
    EXPECT_GE(CountSettledObjectTreeLabels(report), kExpectedObjectTreeDepth)
        << "Object tree did not expand " << kExpectedObjectTreeDepth
        << " settled levels against the external deployment; a report with "
           "label[0] and nothing below it means it never expanded at all:\n"
        << report;
  } else {
    for (std::string_view expected_label :
         {"label[0]=Все объекты", "label[1]=Отрадная 110 КВ", "label[2]=ТС",
          "label[3]=МВ-35 У"}) {
      EXPECT_NE(report.find(expected_label), std::string::npos)
          << "Missing expected object tree label " << expected_label
          << " in report:\n"
          << report;
    }
  }

  ExpectServerAuthLog();
  ExpectProcessesRemainRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting for expanded object tree labels to remain available");
}

TEST_P(ClientServerE2eTest, Connect_Success_ExpandsHardwareTreeDevices) {
  // The hardware tree asserts a *live* device per protocol (MODBUS + IEC60870 +
  // IEC61850). Multi-protocol coverage needs all three device edges, and only
  // the Cluster topology stands them up (the SingleTier fixture configures
  // IEC60870 devices alone), so this test is Cluster-only.
  //
  // Device-status routing through the aggregating proxy is fixed end to end:
  // every device (both instances of MODBUS, IEC60870 and IEC61850) reaches
  // state=Online through the proxy. The path had two masks: the client reading
  // status by its nested node id (`MakeNestedNodeId(device, "Online")`) rather
  // than a synchronous aggregate lookup that returned null against a remote
  // node service, and — the last server-side piece — per-tier served
  // NamespaceArrays (ADR 0003), which stopped an edge from forwarding a
  // device's runtime-status monitored item to the config tier (which has no
  // such node → Bad_WrongNodeId → Unknown). The client-side capture asserts
  // EVERY device resolved its status (never Unknown), not one per protocol, so
  // a single device left Unknown fails the test. Offline is allowed — it is a
  // value that routed (the IEC60870 server-side device has no peer and settles
  // Offline).
  //
  // Run the cluster suite with a license that verifies on this host (the
  // superproject's unbound development license does). A license bound to
  // another host stops every tier during startup, and the harness reports it
  // as "did not start listening", which reads like a timeout rather than a
  // licence refusal.
  if (Topology() != ServerTopology::Cluster)
    GTEST_SKIP() << "multi-protocol hardware tree requires the Cluster "
                    "topology (SingleTier configures only IEC60870)";

  WriteClientSettings(/*password=*/"");
  StartServer();
  StartClient({"--test-hardware-tree-devices-file=" +
               hardware_tree_devices_file_.string()});

  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for client startup/status signal";
  const auto status = ReadFileOrEmpty(status_file_);
  ASSERT_TRUE(ContainsInDirectory(client_log_dir_, kStartupCompletedLog))
      << "Client did not log startup completion; status: " << status;
  ASSERT_TRUE(status.empty() || status == "success")
      << "Unexpected client status while waiting for startup: " << status;
  ASSERT_TRUE(client_.IsRunning()) << "Client exited unexpectedly after login";

  const auto report = WaitForHardwareTreeDevicesReport();
  ASSERT_NE(report.find("hardware-tree-devices: ok"), std::string::npos)
      << report;
  if (!UsesExternalServer()) {
    // Which protocols are present is the fixture's own topology: it stands up
    // one live device of each. A deployment runs whatever it runs -- the GCP
    // demo's four devices are all IEC60870 -- so requiring a fixed protocol set
    // there fails on dataset rather than on behaviour. The "no Unknown" check
    // below is the part that holds against any deployment, and it is the
    // stronger of the two.
    for (std::string_view protocol : {"MODBUS", "IEC60870", "IEC61850"}) {
      EXPECT_TRUE(HasActiveHardwareTreeDevice(report, protocol))
          << "Hardware tree device for " << protocol
          << " was not active in report:\n"
          << report;
    }
  }
  // Every device — of every protocol — must have a resolved runtime status
  // (never Unknown), not just one active per protocol. This is the actual
  // regression guard: a device whose status fails to route through the proxy
  // reads state=Unknown, and the earlier "one active per protocol" check passed
  // as long as one sibling was up. Offline is allowed — it is a real value that
  // routed (the IEC60870 server-side device has no peer and settles Offline).
  EXPECT_TRUE(NoHardwareTreeDeviceUnknown(report))
      << "A hardware-tree device was left state=Unknown, meaning its runtime "
         "status did not route through the proxy:\n"
      << report;

  ExpectServerAuthLog();
  ExpectProcessesRemainRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting for expanded hardware tree devices to remain available");
}

TEST_P(ClientServerE2eTest, Connect_Success_DisplaysHistoricalTimedData) {
  // History is the historian tier's, not a device tier's (ADR 0002: edges own
  // no history), so this runs only under the Cluster topology. End-to-end path:
  // the config tier + historian carry TIT.4's historization; the edges load +
  // activate + simulate it (remote-config enumeration + reference
  // reconstruction); the historian pull-collects it from the edge
  // (historyCollection.sources) and the client reads it back through the
  // proxy's history link to the historian (the historian registers with the
  // "HD" capability; the proxy's history-link module routes ALL history to
  // it). Skipped under SingleTier (no historian).
  if (Topology() != ServerTopology::Cluster)
    GTEST_SKIP() << "history needs the historian tier (a single device tier "
                    "owns no history)";
  // The window this asserts over is created by EnableSimulatedHistory(), which
  // historizes TIT.4 in the config tier's and historian's DBs before launch —
  // fixture control the suite does not have over an external deployment.
  if (UsesExternalServer())
    GTEST_SKIP() << "historized-item fixture cannot be seeded in an external "
                    "deployment's config/historian databases";
  WriteClientSettings(/*password=*/"");
  EnableSimulatedHistory();
  StartServer();
  // Freeze the historical window's end BEFORE the client exists: every live
  // monitored-item update the client will buffer carries a source timestamp
  // after this instant, so only rows served by a HistoryRead against the
  // historian's store (collected while the tiers were starting up) can land
  // inside the window. Without this the view's default Day window let
  // client-side live buffering populate the rows and the test passed even
  // when proxy history routing was broken.
  const int64_t history_window_end =
      scada::base::EncodeWireMicroseconds(scada::Now());
  StartClient({"--test-historical-timed-data-file=" +
                   historical_timed_data_file_.string(),
               "--test-historical-timed-data-end=" +
                   std::to_string(history_window_end)});

  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for client startup/status signal";
  const auto status = ReadFileOrEmpty(status_file_);
  ASSERT_TRUE(ContainsInDirectory(client_log_dir_, kStartupCompletedLog))
      << "Client did not log startup completion; status: " << status;
  ASSERT_TRUE(status.empty() || status == "success")
      << "Unexpected client status while waiting for startup: " << status;
  ASSERT_TRUE(client_.IsRunning()) << "Client exited unexpectedly after login";

  // The historian collects the simulated TIT.4 into its store; the client
  // opens the real timed-data view over the frozen pre-launch window, reads
  // those samples back through the active backend (via the proxy's history
  // link to the historian), and exports them via the view's real
  // Export-to-CSV writer. The CSV is a header row plus one row per sample, so
  // at least one newline (one data row) proves historian-served rows populated
  // the view — live buffering cannot land inside the window.
  const auto report = WaitForHistoricalTimedDataReport();
  EXPECT_GT(std::count(report.begin(), report.end(), '\n'), 0)
      << "Expected the exported timed-data CSV to contain historical rows:\n"
      << report;

  ExpectServerAuthLog();
  ExpectProcessesRemainRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting for the historical timed-data view to remain available");
}

TEST_P(ClientServerE2eTest, OperatorUseCases_OpenRegisteredSurfaces) {
  WriteClientSettings(/*password=*/"");
  StartServer();
  StartClient(
      {"--test-operator-use-cases-file=" + operator_use_cases_file_.string(),
       "--debug"});

  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for client startup/status signal";
  const auto status = ReadFileOrEmpty(status_file_);
  ASSERT_TRUE(ContainsInDirectory(client_log_dir_, kStartupCompletedLog))
      << "Client did not log startup completion; status: " << status;
  ASSERT_TRUE(status.empty() || status == "success")
      << "Unexpected client status while waiting for startup: " << status;
  ASSERT_TRUE(client_.IsRunning()) << "Client exited unexpectedly after login";

  const auto report = WaitForOperatorUseCasesReport();
  ASSERT_NE(report.find("operator-use-cases: ok"), std::string::npos) << report;

  for (std::string_view use_case :
       {"UC-1", "UC-2", "UC-3", "UC-4", "UC-5", "UC-6", "UC-7", "UC-8", "UC-9",
        "UC-10", "UC-11", "UC-12", "UC-13", "UC-14", "UC-15", "UC-16", "UC-17",
        "UC-18", "UC-19"}) {
    EXPECT_NE(report.find(std::string{use_case} + " ok"), std::string::npos)
        << "Missing successful operator use-case coverage for " << use_case
        << " in report:\n"
        << report;
  }

  ExpectServerAuthLog();
#if !defined(__APPLE__)
  ExpectProcessesRemainRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting for operator use-case surfaces to remain stable");
#endif
}

TEST_P(ClientServerE2eTest, ProfileSave_PersistsPagesOnServer) {
  // Under SingleTier the profile lands in the one tier's own config DB. Under
  // Cluster the save is a Call on the user's node, which the proxy answers
  // itself and stores through its link to the configuration owner, so it lands
  // in scada-config's DB (ServerConfigDatabasePath) -- the topology a
  // scada-setup site has. This skipped Cluster from 2026-09-12 as "pending a
  // server-tier gap (remote-config write routing)"; backlog 878 ran it.
  if (UsesExternalServer())
    GTEST_SKIP() << "signs in as the fixture's guest and reads the profile "
                    "back from the server's own database";
  constexpr int kGuestUserId = 12;
  constexpr std::string_view kSavedPageTitle = "E2E Server Profile Page";

  WriteClientSettings(/*password=*/"", /*user=*/"guest");
  StartServer();
  StartClient({"--test-profile-save-file=" + profile_save_file_.string(),
               "--test-profile-save-user-id=USER.12"});

  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for client startup/status signal";
  const auto status = ReadFileOrEmpty(status_file_);
  ASSERT_TRUE(ContainsInDirectory(client_log_dir_, kStartupCompletedLog))
      << "Client did not log startup completion; status: " << status;
  ASSERT_TRUE(status.empty() || status == "success")
      << "Unexpected client status while waiting for startup: " << status;
  ASSERT_TRUE(client_.IsRunning()) << "Client exited unexpectedly after login";

  const auto report = WaitForProfileSaveReport();
  ASSERT_NE(report.find("profile-save: ok"), std::string::npos) << report;
  ASSERT_NE(report.find("page-title=E2E Server Profile Page"),
            std::string::npos)
      << report;

  const auto profile_json = ReadUserProfileJsonFromServerDatabase(kGuestUserId);
  // The shape first, then the content. The client writes the envelope both
  // clients share, so a flat document reaching the server would mean the web
  // client's section had just been destroyed -- and the page assertion below
  // cannot see that, because it would find the title either way if it looked
  // at the root (backlog 743).
  EXPECT_TRUE(ProfileJsonIsEnvelope(profile_json)) << profile_json;
  EXPECT_TRUE(ProfileJsonContainsPageTitle(profile_json, kSavedPageTitle))
      << profile_json;
  EXPECT_EQ(ReadUserProfileRevisionFromServerDatabase(kGuestUserId), "1");

  ExpectServerAuthLog();
  ExpectProcessesRemainRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting after profile pages were saved to the server");
}

// Backlog 743: the client READS the profile the server holds, which until
// 2026-09-12 it never did -- the profile was a local file in both directions,
// so an operator's pages did not follow them to another machine and the
// `qt.profile` section the web client maintains had no reader at all.
//
// Proving the read needs the local file OUT of the way. With it in place the
// second run finds the page in its own profile.json and the assertion passes
// whether or not the server was ever consulted, which is the shape of test
// that reports success about a feature that does not work.
TEST_P(ClientServerE2eTest, ProfileLoad_ReadsTheServerCopyOnNextSignIn) {
  // Runs under Cluster too, where both the save and the read are routed to
  // the configuration owner (see ProfileSave_PersistsPagesOnServer).
  //
  // Runs over OPC UA too (backlog 1110). It was skipped there because an OPC
  // UA session never learns its user's node id -- ActivateSession carries no
  // such thing, so opcuapp's `ClientSession::GetUserId()` answers null -- and
  // the client therefore neither read nor wrote a server profile. The OPC UA
  // backend now looks the account up in the Users folder
  // (`UserNodeSessionService`, client/services/user_node_session.h).
  //
  // So this test names NO target user: both runs save to, and the second reads
  // from, whatever account the session itself says it signed in as. With an
  // explicit `--test-profile-save-user-id` (as
  // ProfileSave_PersistsPagesOnServer passes) the save succeeds over OPC UA
  // even when the session has no user, which is how that test stayed green over
  // a feature that did not work.

  // Backlog 743. This was skipped while the client read `<user>!ProfileJson`:
  // `SaveProfile` stores the profile on the account's UserExtensionType row,
  // and that property is a retired UserType column nothing writes, so the read
  // answered Good and empty on every sign-in and the revision read 0, failing
  // the second save with `Bad_ObjectIsBusy`. The client now reads through
  // `UserType_GetProfile`, which answers from the row `SaveProfile` wrote.

  // Its sibling ProfileSave_PersistsPagesOnServer's reason: against an
  // external target the guest's password is not the fixture's, and the
  // server's database is not the suite's to read (it failed with
  // Bad_WrongLoginCredentials against the web e2e gateway, 2026-12-21).
  if (UsesExternalServer())
    GTEST_SKIP() << "signs in as the fixture's guest and reads the profile "
                    "back from the server's own database";

  constexpr int kGuestUserId = 12;
  constexpr std::string_view kSavedPageTitle = "E2E Server Profile Page";
  const std::vector<std::string> client_args{"--test-profile-save-file=" +
                                             profile_save_file_.string()};

  WriteClientSettings(/*password=*/"", /*user=*/"guest");
  StartServer();

  // First sign-in: saves a page to the server.
  StartClient(client_args);
  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for the first client startup";
  const auto first_report = WaitForProfileSaveReport();
  ASSERT_NE(first_report.find("profile-save: ok"), std::string::npos)
      << first_report;
  ASSERT_EQ(
      CountProfilePagesTitled(
          ReadUserProfileJsonFromServerDatabase(kGuestUserId), kSavedPageTitle),
      1);

  // Stop it and delete its local profile, so the server holds the only copy.
  ForceTerminate(client_);
  WaitForExit(client_);
  std::error_code ec;
  std::filesystem::remove_all(client_data_dir_, ec);
  // The second run signals through the same files; a stale report would be
  // read as its own and the wait would return immediately.
  std::filesystem::remove(status_file_, ec);
  std::filesystem::remove(profile_save_file_, ec);

  // Second sign-in: must load the page from the server, then add its own.
  StartClient(client_args);
  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for the second client startup";
  const auto second_report = WaitForProfileSaveReport();
  ASSERT_NE(second_report.find("profile-save: ok"), std::string::npos)
      << second_report;

  // Two: the page read back from the server plus the one this run added. One
  // means the server copy was never loaded -- the failure this test exists for.
  const auto profile_json = ReadUserProfileJsonFromServerDatabase(kGuestUserId);
  EXPECT_EQ(CountProfilePagesTitled(profile_json, kSavedPageTitle), 2)
      << profile_json;
  EXPECT_TRUE(ProfileJsonIsEnvelope(profile_json)) << profile_json;
}

TEST_P(ClientServerE2eTest, Connect_BadPassword) {
  WriteClientSettings("wrong-password");
  StartServer();
  StartClient();

  auto status = WaitForStatus();
  EXPECT_NE(status.find("failure: Bad_WrongLoginCredentials"),
            std::string::npos)
      << "Unexpected client status: " << status;
  // Only meaningful for a locally launched server — an external deployment's
  // logs are not in the workspace, where the check would pass vacuously.
  if (!UsesExternalServer()) {
    EXPECT_FALSE(
        ContainsInDirectory(server_log_dir_, "Authorization succeeded"))
        << "Server should not record successful authorization";
  }
  ExpectServerRemainsRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting for the server to remain stable after rejecting bad "
      "credentials");
}

TEST_P(ClientServerE2eTest, Connect_Success_WithDiscoveryAutoSecurity) {
  if (Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "Endpoint discovery/security applies to the OPC UA backend";

  WriteClientSettings(/*password=*/"", /*user=*/"root",
                      /*security_mode=*/"Auto");
  StartServer();
  StartClient();

  ASSERT_TRUE(WaitForStartupOrStatus())
      << "Timed out waiting for client startup/status signal";
  const auto status = ReadFileOrEmpty(status_file_);
  EXPECT_TRUE(ContainsInDirectory(client_log_dir_, kStartupCompletedLog))
      << "Client did not log startup completion; status: " << status;
  EXPECT_TRUE(status.empty() || status == "success")
      << "Unexpected client status while waiting for startup: " << status;
  EXPECT_TRUE(client_.IsRunning()) << "Client exited unexpectedly after login";

  // "Auto" security can only connect if GetEndpoints discovery ran. Since the
  // client authenticates the server (backlog 917), Auto with a trust list
  // refuses the None endpoint, so a successful login is a SignAndEncrypt
  // session to a server the client verified against its trusted certificate,
  // with the client's own certificate generated on first use. The
  // post-activation NamespaceArray read is part of the same flow.
  EXPECT_TRUE(ContainsInDirectory(client_log_dir_, "NamespaceArray"))
      << "Client did not read the server NamespaceArray after connecting";
  EXPECT_TRUE(std::filesystem::exists(pki_dir_ / "own" / "certificate.pem"))
      << "Client did not generate its application instance certificate";

  ExpectServerAuthLog();
  ExpectProcessesRemainRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting for the discovery-based OPC UA session to remain stable");
}

TEST_P(ClientServerE2eTest, Connect_UntrustedServerCertificateIsRefused) {
  if (Protocol() != E2eProtocol::OpcUa)
    GTEST_SKIP() << "Endpoint security applies to the OPC UA backend";
  if (UsesExternalServer())
    GTEST_SKIP() << "An external target's certificate is not the fixture's";

  // A client that has never trusted the server's certificate must refuse it
  // rather than encrypt to whoever answered discovery (OPC UA Part 4 §6.1.3,
  // https://reference.opcfoundation.org/Core/Part4/v105/docs/6.1.3), and keep
  // it in rejected/ for the trust prompt. In e2e mode the prompt is skipped and
  // the refusal is reported. (This test used to be
  // Connect_SignAndEncryptRejectedWhenServerOffersNone, whose comment claimed a
  // None-only server; the fixture server has always offered Basic256Sha256,
  // and the failure was really the client having no certificate.)
  WriteClientSettings(/*password=*/"", /*user=*/"root",
                      /*security_mode=*/"SignAndEncrypt",
                      /*trust_server=*/false);
  StartServer();
  StartClient();

  const auto status = WaitForStatus();
  EXPECT_NE(status.find("Bad_CertificateUntrusted"), std::string::npos)
      << "Expected the client to refuse the untrusted server; status: "
      << status;
  EXPECT_FALSE(std::filesystem::is_empty(pki_dir_ / "rejected"))
      << "The refused certificate should be kept for the trust prompt";
  if (!UsesExternalServer()) {
    EXPECT_FALSE(
        ContainsInDirectory(server_log_dir_, "OPC UA session activated"))
        << "Server should not activate a session when security selection fails";
  }
  ExpectServerRemainsRunningFor(
      std::chrono::duration_cast<std::chrono::milliseconds>(
          kPostConnectStabilityTimeout),
      "waiting for the server to remain stable after the client refused its "
      "certificate");
}

// ADR 0014 end to end: the Qt client's configuration transfer, over this
// parameter's transport, against real tier binaries — in Cluster through the
// aggregating proxy, which routes the security namespace to the config tier.
// A dry-run import of the configuration just exported is the one import that
// must come back clean with nothing to do, so it proves the whole path
// (Part 20 transfer, gzip detection, the full-replace diff, the version check,
// the result document read back by the write file's NodeId) without changing
// the configuration.
TEST_P(ClientServerE2eTest, ConfigurationTransfer_ExportThenCheckedReimport) {
  if (UsesExternalServer())
    GTEST_SKIP() << "the transfer object is hosted only by a server this suite "
                    "configures";

  StartServer();

  const auto run = [](auto& session) {
    auto exported = session.ExportConfiguration();
    ASSERT_TRUE(exported.ok())
        << "export failed: " << ::ToString(exported.status());
    ASSERT_FALSE(exported->empty());
    ASSERT_FALSE(IsGzipData(*exported))
        << "the fixture configuration is far below the gzip threshold";
    EXPECT_EQ(scada::NodeSetDocumentKind(*exported), "UANodeSet");

    const auto checked = session.ImportConfiguration(
        *exported, ConfigurationTransferClient::ImportOptions{.dry_run = true});
    ASSERT_TRUE(checked.status)
        << "re-importing an unchanged export was refused: "
        << ::ToString(checked.status);
    ASSERT_TRUE(checked.result.has_value())
        << "the server kept no result document for the import";
    EXPECT_TRUE(checked.result->dry_run);
    EXPECT_FALSE(checked.result->committed);
    EXPECT_THAT(checked.result->added, ::testing::IsEmpty());
    EXPECT_THAT(checked.result->modified, ::testing::IsEmpty());
    EXPECT_THAT(checked.result->deleted, ::testing::IsEmpty());
    EXPECT_THAT(checked.result->failures, ::testing::IsEmpty());
  };

  if (Protocol() == E2eProtocol::OpcUa) {
    ProxyOpcUaSession session;
    ASSERT_TRUE(session.Connect(opcua_port_));
    run(session);
  } else {
    ProxyRemoteSession session;
    ASSERT_TRUE(session.Connect(remote_port_));
    run(session);
  }
}

// The fixture's discrete item TS.1 («ОД-110 Т2»): canonical namespace 1,
// DiscreteItemType. A literal for the reason kDevicesRoot is one.
const scada::NodeId kTransferredItem{1, 1};
constexpr std::string_view kDiscreteItemsUri =
    "http://telecontrol.ru/opcua/data_items/DiscreteItemType";
// The name the import tests give it, in the export's UTF-8 and as read back.
constexpr std::string_view kTransferredItemNewNameUtf8 =
    "E2E renamed by import";
constexpr char16_t kTransferredItemNewName[] = u"E2E renamed by import";

// The document-local index a UANodeSet gives `uri` in its NamespaceUris
// (Part 6 §F.2, https://reference.opcfoundation.org/Core/Part6/v105/docs/F.2):
// its 1-based position there, since index 0 is the OPC UA namespace.
std::optional<int> LocalNamespaceIndex(std::string_view document,
                                       std::string_view uri) {
  const std::size_t end = document.find("</NamespaceUris>");
  int index = 0;
  for (std::size_t at = document.find("<Uri>");
       at != std::string_view::npos && at < end;
       at = document.find("<Uri>", at + 1)) {
    ++index;
    const std::size_t text = at + std::string_view{"<Uri>"}.size();
    if (document.substr(text, uri.size()) == uri &&
        document.substr(text + uri.size()).starts_with("</Uri>")) {
      return index;
    }
  }
  return std::nullopt;
}

// `document`, an export, with the DisplayName of the node `ns=<uri>;i=<id>`
// replaced by `name` — a full replace that differs from the configuration in
// exactly one attribute of one node. Nothing when the node or its DisplayName
// is not in the document.
std::optional<std::string> WithDisplayName(std::string document,
                                           std::string_view namespace_uri,
                                           scada::NumericId id,
                                           std::string_view name) {
  const auto ns = LocalNamespaceIndex(document, namespace_uri);
  if (!ns)
    return std::nullopt;
  const std::string node_attribute =
      "NodeId=\"ns=" + std::to_string(*ns) + ";i=" + std::to_string(id) + "\"";
  const std::size_t node = document.find(node_attribute);
  if (node == std::string::npos)
    return std::nullopt;
  const std::size_t node_end = document.find("</UA", node);
  const std::size_t tag = document.find("<DisplayName", node);
  if (tag == std::string::npos || tag > node_end)
    return std::nullopt;
  const std::size_t text = document.find('>', tag) + 1;
  const std::size_t text_end = document.find("</DisplayName>", text);
  document.replace(text, text_end - text, name);
  return document;
}

// The version token an export's ConfigurationExport extension carries (ADR
// 0014 decision 6); empty when there is none.
std::string ExportVersion(std::string_view document) {
  constexpr std::string_view kAttribute = "Version=\"";
  const std::size_t extension = document.find("<ConfigurationExport");
  const std::size_t at = document.find(kAttribute, extension);
  if (extension == std::string_view::npos || at == std::string_view::npos)
    return {};
  const std::size_t begin = at + kAttribute.size();
  return std::string{document.substr(begin, document.find('"', begin) - begin)};
}

// The DisplayName `session` reads for `node_id`, or nothing when the read
// fails.
template <class Session>
std::optional<std::u16string> ReadDisplayName(Session& session,
                                              const scada::NodeId& node_id) {
  const scada::DataValue value =
      session.ReadAttribute(node_id, scada::AttributeId::DisplayName);
  if (!scada::IsGood(value.status_code))
    return std::nullopt;
  const auto* text = value.value.template get_if<scada::LocalizedText>();
  return text ? std::optional{text->text} : std::nullopt;
}

// Reads `node_id`'s DisplayName through `session` until it is `expected` or
// ten seconds pass, returning the last reading. A committed change reaches a
// reader behind the proxy EVENTUALLY: the config tier batches change events
// (100 ms), and an edge that answers the proxy's Read fan-out re-reads the node
// when its event arrives. A single read straight after the commit sees the old
// value there, which is correct behaviour, not the defect being tested for.
template <class Session>
std::optional<std::u16string> WaitForDisplayName(
    Session& session,
    const scada::NodeId& node_id,
    const std::optional<std::u16string>& expected) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{10};
  std::optional<std::u16string> name = ReadDisplayName(session, node_id);
  while (name != expected && std::chrono::steady_clock::now() < deadline) {
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
    name = ReadDisplayName(session, node_id);
  }
  return name;
}

// Renames kTransferredItem by importing `exported` with that one change, and
// checks the result document says exactly that happened.
template <class Session>
void ApplyRename(Session& session, const std::string& exported) {
  const auto renamed = WithDisplayName(exported, kDiscreteItemsUri, 1,
                                       kTransferredItemNewNameUtf8);
  ASSERT_TRUE(renamed.has_value())
      << "the export has no DisplayName for TS.1 to change";

  const auto applied = session.ImportConfiguration(
      *renamed, ConfigurationTransferClient::ImportOptions{});
  ASSERT_TRUE(applied.status)
      << "the import was refused: " << ::ToString(applied.status);
  ASSERT_TRUE(applied.result.has_value());
  EXPECT_FALSE(applied.result->dry_run);
  EXPECT_TRUE(applied.result->committed);
  EXPECT_THAT(applied.result->modified, ::testing::SizeIs(1));
  EXPECT_THAT(applied.result->added, ::testing::IsEmpty());
  EXPECT_THAT(applied.result->deleted, ::testing::IsEmpty());
  EXPECT_THAT(applied.result->failures, ::testing::IsEmpty());
}

// Runs `test` against a session of this parameter's transport, signed in as
// `user`.
template <class Test>
void WithTransferSession(E2eProtocol protocol,
                         int opcua_port,
                         int remote_port,
                         std::u16string user,
                         Test&& test) {
  if (protocol == E2eProtocol::OpcUa) {
    ProxyOpcUaSession session;
    ASSERT_TRUE(session.Connect(opcua_port, std::move(user)));
    test(session);
  } else {
    ProxyRemoteSession session;
    ASSERT_TRUE(session.Connect(remote_port, std::move(user)));
    test(session);
  }
}

// An import that changes something, end to end: the config tier commits it,
// and a client — in Cluster, through the proxy — then reads the new value and
// exports a new version. The in-process tests stop at the commit; this is the
// half they cannot see.
TEST_P(ClientServerE2eTest, ConfigurationTransfer_AnAppliedImportIsReadBack) {
  if (UsesExternalServer())
    GTEST_SKIP() << "an applied import would change a deployment's "
                    "configuration";

  StartServer();

  WithTransferSession(
      Protocol(), opcua_port_, remote_port_, u"root", [](auto& session) {
        const auto exported = session.ExportConfiguration();
        ASSERT_TRUE(exported.ok())
            << "export failed: " << ::ToString(exported.status());

        ApplyRename(session, *exported);
        if (::testing::Test::HasFatalFailure())
          return;

        EXPECT_EQ(WaitForDisplayName(session, kTransferredItem,
                                     std::u16string{kTransferredItemNewName}),
                  std::u16string{kTransferredItemNewName});

        const auto again = session.ExportConfiguration();
        ASSERT_TRUE(again.ok());
        EXPECT_NE(ExportVersion(*again), ExportVersion(*exported))
            << "the version token did not move with the configuration";
        EXPECT_NE(again->find(kTransferredItemNewNameUtf8), std::string::npos);
      });
}

// The admin gate over the wire (ADR 0014 open question 1): a signed-in user
// without the Configure right can neither export nor import — in Cluster it is
// the proxy that refuses, although it reaches the config tier as an
// administrator's service account — and the refused import changes nothing.
TEST_P(ClientServerE2eTest, ConfigurationTransfer_ANonAdministratorIsRefused) {
  if (UsesExternalServer())
    GTEST_SKIP() << "the fixture's guest user exists only on a server this "
                    "suite configures";

  StartServer();

  std::string exported;
  std::optional<std::u16string> original_name;
  WithTransferSession(
      Protocol(), opcua_port_, remote_port_, u"root", [&](auto& session) {
        auto result = session.ExportConfiguration();
        ASSERT_TRUE(result.ok());
        exported = std::move(*result);
        original_name = ReadDisplayName(session, kTransferredItem);
      });
  ASSERT_FALSE(exported.empty());
  ASSERT_TRUE(original_name.has_value());
  const auto renamed = WithDisplayName(exported, kDiscreteItemsUri, 1,
                                       kTransferredItemNewNameUtf8);
  ASSERT_TRUE(renamed.has_value());

  WithTransferSession(
      Protocol(), opcua_port_, remote_port_, u"guest", [&](auto& session) {
        const auto refused_export = session.ExportConfiguration();
        EXPECT_FALSE(refused_export.ok())
            << "a user without the Configure right exported the "
               "configuration";

        const auto refused_import = session.ImportConfiguration(
            *renamed, ConfigurationTransferClient::ImportOptions{});
        EXPECT_FALSE(refused_import.status)
            << "a user without the Configure right imported a "
               "configuration";
      });

  WithTransferSession(
      Protocol(), opcua_port_, remote_port_, u"root", [&](auto& session) {
        EXPECT_EQ(ReadDisplayName(session, kTransferredItem), original_name);
      });
}

// The version check over the wire (ADR 0014 decision 6): once the
// configuration has moved, an export taken before it is refused as stale with
// Bad_InvalidState and changes nothing; the same file applies when the user
// explicitly asks to skip the check, restoring what it holds.
TEST_P(ClientServerE2eTest,
       ConfigurationTransfer_AStaleExportIsRefusedUnlessTheVersionIsIgnored) {
  if (UsesExternalServer())
    GTEST_SKIP() << "an applied import would change a deployment's "
                    "configuration";

  StartServer();

  WithTransferSession(
      Protocol(), opcua_port_, remote_port_, u"root", [](auto& session) {
        const auto exported = session.ExportConfiguration();
        ASSERT_TRUE(exported.ok());
        const auto original_name = ReadDisplayName(session, kTransferredItem);
        ASSERT_TRUE(original_name.has_value());

        ApplyRename(session, *exported);
        if (::testing::Test::HasFatalFailure())
          return;
        // Read before the rename, so a reader behind the proxy holds the old
        // name: this is what proves the rename reaches a reader that had
        // already read the node, which a cold read cannot.
        ASSERT_EQ(WaitForDisplayName(session, kTransferredItem,
                                     std::u16string{kTransferredItemNewName}),
                  std::u16string{kTransferredItemNewName})
            << "a reader that had read the node never saw the rename";

        const auto stale = session.ImportConfiguration(
            *exported, ConfigurationTransferClient::ImportOptions{});
        EXPECT_EQ(stale.status.code(), scada::StatusCode::Bad_InvalidState)
            << ::ToString(stale.status);
        EXPECT_EQ(ReadDisplayName(session, kTransferredItem),
                  std::u16string{kTransferredItemNewName})
            << "a refused import changed the configuration";

        const auto forced = session.ImportConfiguration(
            *exported,
            ConfigurationTransferClient::ImportOptions{.ignore_version = true});
        ASSERT_TRUE(forced.status)
            << "ignoreVersion did not apply the stale file: "
            << ::ToString(forced.status);
        EXPECT_EQ(WaitForDisplayName(session, kTransferredItem, original_name),
                  original_name);
      });
}

// The element of the node `ns=<local>;<identifier>` in `document`, from its
// opening tag to its closing `</UAVariable>`; empty when it is not there.
std::string_view VariableElement(std::string_view document,
                                 std::string_view node_id) {
  const std::string opening =
      "<UAVariable NodeId=\"" + std::string{node_id} + "\"";
  const std::size_t begin = document.find(opening);
  if (begin == std::string_view::npos)
    return {};
  constexpr std::string_view kClosing = "</UAVariable>";
  const std::size_t end = document.find(kClosing, begin);
  return end == std::string_view::npos
             ? std::string_view{}
             : document.substr(begin, end + kClosing.size() - begin);
}

// Replaces every occurrence of `from` in `text` by `to`.
std::string ReplaceAll(std::string text,
                       std::string_view from,
                       std::string_view to) {
  for (std::size_t at = text.find(from); at != std::string::npos;
       at = text.find(from, at + to.size())) {
    text.replace(at, from.size(), to);
  }
  return text;
}

// `document`, an export, with `count` copies of the discrete item TS.1 added,
// numbered from `first_id` -- each the item's element and its property
// children, renumbered. Enough of them take a configuration past the export's
// gzip threshold. Nothing when TS.1 is not in the document as expected.
std::optional<std::string> WithCopiesOfTransferredItem(std::string document,
                                                       int count,
                                                       int first_id) {
  const auto ns = LocalNamespaceIndex(document, kDiscreteItemsUri);
  if (!ns)
    return std::nullopt;
  const std::string prefix = "ns=" + std::to_string(*ns) + ";";
  const std::string item_id = prefix + "i=1";
  const std::string property_prefix = prefix + "s=1!";

  std::string item{VariableElement(document, item_id)};
  if (item.empty())
    return std::nullopt;
  // The item's References name each property child; copy those children too.
  // Scanned in the item element alone, not in what is appended to it: each
  // child's own NodeId carries the same prefix.
  const std::string element = item;
  for (std::size_t at = element.find(property_prefix); at != std::string::npos;
       at = element.find(property_prefix, at + 1)) {
    const std::size_t end = element.find('<', at);
    const std::string_view property = VariableElement(
        document, std::string_view{element}.substr(at, end - at));
    if (property.empty())
      return std::nullopt;
    item.append("\n  ").append(property);
  }

  std::string copies;
  for (int i = 0; i < count; ++i) {
    const std::string id = std::to_string(first_id + i);
    std::string copy = ReplaceAll(item, "\"" + item_id + "\"",
                                  "\"" + prefix + "i=" + id + "\"");
    copy = ReplaceAll(std::move(copy), ">" + item_id + "<",
                      ">" + prefix + "i=" + id + "<");
    copy =
        ReplaceAll(std::move(copy), property_prefix, prefix + "s=" + id + "!");
    copy = ReplaceAll(std::move(copy), "BrowseName=\"TS.1\"",
                      "BrowseName=\"TS." + id + "\"");
    copies.append("  ").append(copy).append("\n");
  }
  const std::size_t end = document.rfind("</UANodeSet>");
  if (end == std::string::npos)
    return std::nullopt;
  document.insert(end, copies);
  return document;
}

// How many copies of TS.1 take the fixture past the threshold, numbered from
// an id no fixture item uses; and the threshold itself
// (ConfigurationExporter::Settings::gzip_threshold's default).
constexpr int kTransferredItemCopies = 400;
constexpr int kFirstCopyId = 100000;
constexpr std::size_t kExportGzipThreshold = 1024 * 1024;

// A configuration past the gzip threshold (ConfigurationExporter's 1 MiB),
// over the wire: a ~1.5 MB file uploads in some two dozen 64 KiB Write calls
// and commits; the export that follows comes back gzipped; and that gzipped
// file re-imports in a dry run with nothing to do -- which also proves it
// holds every item, since a full replace missing one would delete it. The
// fixture's own export is far below the threshold, so this is the only case
// that crosses it. The download is NOT chunked: this XML gzips to ~46 KB,
// under one 64 KiB Read.
TEST_P(ClientServerE2eTest, ConfigurationTransfer_ALargeExportIsGzipped) {
  if (UsesExternalServer())
    GTEST_SKIP() << "an applied import would change a deployment's "
                    "configuration";

  StartServer();

  WithTransferSession(
      Protocol(), opcua_port_, remote_port_, u"root", [](auto& session) {
        const auto exported = session.ExportConfiguration();
        ASSERT_TRUE(exported.ok())
            << "export failed: " << ::ToString(exported.status());
        ASSERT_FALSE(IsGzipData(*exported));

        const auto enlarged = WithCopiesOfTransferredItem(
            *exported, kTransferredItemCopies, kFirstCopyId);
        ASSERT_TRUE(enlarged.has_value())
            << "the export has no TS.1 element to copy";
        ASSERT_GT(enlarged->size(), kExportGzipThreshold)
            << "the enlarged configuration does not cross the threshold";

        const auto applied = session.ImportConfiguration(
            *enlarged, ConfigurationTransferClient::ImportOptions{});
        ASSERT_TRUE(applied.status) << "the enlarged import was refused: "
                                    << ::ToString(applied.status);
        ASSERT_TRUE(applied.result.has_value());
        EXPECT_TRUE(applied.result->committed);
        EXPECT_THAT(applied.result->added,
                    ::testing::SizeIs(kTransferredItemCopies));
        EXPECT_THAT(applied.result->failures, ::testing::IsEmpty());

        const auto large = session.ExportConfiguration();
        ASSERT_TRUE(large.ok())
            << "the large export failed: " << ::ToString(large.status());
        EXPECT_TRUE(IsGzipData(*large))
            << "a " << enlarged->size()
            << "-byte configuration was exported uncompressed";

        const auto checked = session.ImportConfiguration(
            *large,
            ConfigurationTransferClient::ImportOptions{.dry_run = true});
        ASSERT_TRUE(checked.status)
            << "re-importing the gzipped export was refused: "
            << ::ToString(checked.status);
        ASSERT_TRUE(checked.result.has_value());
        EXPECT_THAT(checked.result->added, ::testing::IsEmpty());
        EXPECT_THAT(checked.result->modified, ::testing::IsEmpty());
        EXPECT_THAT(checked.result->deleted, ::testing::IsEmpty());
        EXPECT_THAT(checked.result->failures, ::testing::IsEmpty());
      });
}

// Canonical ids the configuration-propagation test needs, as literals for the
// reason kDevicesRoot is one. The security, data-item and device nodesets are
// all mapped into the SCADA namespace (7) — the fixture names UserType
// "SCADA.16" and the proxy templates claim the Users folder as ns=7;i=29.
const scada::NodeId kUsersFolder{29, 7};
const scada::NodeId kUserTypeId{16, 7};
const scada::NodeId kDataItemsRoot{24, 7};
const scada::NodeId kDataGroupTypeId{62, 7};
const scada::NodeId kIec60870LinkTypeId{124, 7};
const scada::NodeId kRoleTypeAddIdentity{363, 7};
const scada::NodeId kRoleTypeRemoveIdentity{364, 7};
// OPC UA Part 18 §5.2 UserManagement and its ModifyUser method, and the
// ConfigureAdmin well-known Role (Part 3 §4.9): namespace 0.
const scada::NodeId kUserManagement{24290, 0};
const scada::NodeId kModifyUser{24306, 0};
const scada::NodeId kConfigureAdminRole{15716, 0};

// Adds one Object under `parent` through `session` and returns its id, or a
// null id when the server refused it (`status` says why).
template <class Session>
scada::NodeId AddObject(Session& session,
                        const scada::NodeId& parent,
                        const scada::NodeId& type_definition,
                        std::u16string name,
                        scada::Status* status = nullptr) {
  auto result = session.AddNode(
      scada::AddNodesItem{.parent_id = parent,
                          .node_class = scada::NodeClass::Object,
                          .type_definition_id = type_definition,
                          .attributes = {.display_name = std::move(name)}});
  scada::Status outcome = !result.ok() ? result.status()
                          : result->empty()
                              ? scada::Status{scada::StatusCode::Bad}
                              : scada::Status{result->front().status_code};
  if (status)
    *status = outcome;
  return outcome ? result->front().added_node_id : scada::NodeId{};
}

// Polls `condition` for up to ten seconds; true once it holds.
template <class Condition>
bool WaitUntilTrue(Condition&& condition) {
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{10};
  while (!condition()) {
    if (std::chrono::steady_clock::now() >= deadline)
      return false;
    std::this_thread::sleep_for(std::chrono::milliseconds{200});
  }
  return true;
}

// True once `child` is no longer among `parent`'s children as `session`
// browses them, within ten seconds — a deletion reaches a reader behind the
// proxy eventually, like a rename (see WaitForDisplayName).
template <class Session>
bool WaitUntilNotAChild(Session& session,
                        const scada::NodeId& parent,
                        const scada::NodeId& child) {
  const auto listed = [&] {
    auto result = session.BrowseChildren(parent);
    if (!result.ok() || result->empty())
      return true;
    return std::ranges::any_of(
        result->front().references,
        [&](const auto& reference) { return reference.node_id == child; });
  };
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::seconds{10};
  while (listed()) {
    if (std::chrono::steady_clock::now() >= deadline)
      return false;
    std::this_thread::sleep_for(std::chrono::milliseconds{100});
  }
  return true;
}

// A configuration change made from the Client reaches every copy of the
// configuration the server keeps, and every process that reads it: an account
// created in the Client can sign in, a Role granted to it takes effect at its
// next sign-in, a rename and a deletion are honoured at sign-in, and an object
// or device created, renamed and deleted through the client-facing endpoint is
// seen the same way by the config tier and by the protocol edge serving it.
//
// The user manual said for version 2.6 that this was not verified
// (scada-docs getting-started.md #project, changes.md #limits-client); this
// test is what lets it say so. Every write goes through the same services
// the Qt client's commands use: AddNodes (Create - User / object / link), the
// standard ModifyUser (Set Password...), AddIdentity on the Role (Roles...), a
// DisplayName Write (rename) and DeleteNodes.
TEST_P(ClientServerE2eTest, ConfigurationChanges_ReachEveryServerCopy) {
  if (UsesExternalServer())
    GTEST_SKIP() << "the test creates and deletes accounts and devices";

  StartServer();

  const auto sign_in = [this](std::u16string user,
                              std::u16string password) -> scada::Status {
    if (Protocol() == E2eProtocol::OpcUa) {
      ProxyOpcUaSession session;
      return session.Connect(opcua_port_, std::move(user), std::move(password));
    }
    ProxyRemoteSession session;
    return session.Connect(remote_port_, std::move(user), std::move(password));
  };
  // Whether `user` may create an object — the Configure right, which only the
  // ConfigureAdmin Role grants. Read off a fresh session, because rights are
  // granted when a session is activated (OPC UA Part 18 §4.4.1).
  const auto can_configure = [this](std::u16string user,
                                    std::u16string password) -> bool {
    const auto try_create = [&](auto& session) {
      if (!session.Connect(
              Protocol() == E2eProtocol::OpcUa ? opcua_port_ : remote_port_,
              user, password)) {
        ADD_FAILURE() << "could not sign in to probe the Configure right";
        return false;
      }
      const scada::NodeId probe = AddObject(
          session, kDataItemsRoot, kDataGroupTypeId, u"E2E rights probe");
      if (probe.is_null())
        return false;
      EXPECT_TRUE(session.DeleteNode(probe).ok());
      return true;
    };
    if (Protocol() == E2eProtocol::OpcUa) {
      ProxyOpcUaSession session;
      return try_create(session);
    }
    ProxyRemoteSession session;
    return try_create(session);
  };

  constexpr char16_t kAccount[] = u"E2E Operator";
  constexpr char16_t kRenamedAccount[] = u"E2E Engineer";
  constexpr char16_t kPassword[] = u"E2e-operator-pass-1";

  WithTransferSession(
      Protocol(), opcua_port_, remote_port_, u"root", [&](auto& admin) {
        // --- An account created in the Client can sign in -------------------
        scada::Status status{scada::StatusCode::Good};
        const scada::NodeId account =
            AddObject(admin, kUsersFolder, kUserTypeId, kAccount, &status);
        ASSERT_FALSE(account.is_null())
            << "Create - User was refused: " << ::ToString(status);
        status = admin.Call(
            kUserManagement, kModifyUser,
            {scada::LocalizedText{kAccount}, /*modify_password=*/true,
             scada::LocalizedText{kPassword},
             /*modify_user_configuration=*/false, scada::UInt32{0},
             /*modify_description=*/false, scada::String{}});
        ASSERT_TRUE(status)
            << "Set Password... was refused: " << ::ToString(status);
        EXPECT_TRUE(sign_in(kAccount, kPassword))
            << "an account created in the Client cannot sign in";

        // --- A Role granted in the Client takes effect at sign-in -----------
        EXPECT_FALSE(can_configure(kAccount, kPassword))
            << "a new account holds the Configure right before any grant";
        status = admin.Call(
            kConfigureAdminRole, kRoleTypeAddIdentity,
            {scada::Variant{scada::MakeIdentityMappingRuleObject(
                {.criteria_type = scada::IdentityCriteriaType::kUserName,
                 .criteria = "E2E Operator"})}});
        ASSERT_TRUE(status)
            << "granting ConfigureAdmin was refused: " << ::ToString(status);
        EXPECT_TRUE(can_configure(kAccount, kPassword))
            << "ConfigureAdmin granted in the Client did not reach the "
               "process that signs the account in";

        // --- A non-root ConfigureAdmin administers other accounts -----------
        // The account just made ConfigureAdmin — not root — creates a second
        // account, sets its password and grants it a Role. User
        // administration is gated on the caller's Roles, not on the vestigial
        // UserType.AccessRights column a 2.6 grant never writes (backlog
        // 1093).
        constexpr char16_t kDelegate[] = u"E2E Delegate";
        scada::NodeId delegate;
        const auto administer_as_account = [&](auto& session) {
          ASSERT_TRUE(session.Connect(
              Protocol() == E2eProtocol::OpcUa ? opcua_port_ : remote_port_,
              kAccount, kPassword));
          scada::Status step{scada::StatusCode::Good};
          delegate =
              AddObject(session, kUsersFolder, kUserTypeId, kDelegate, &step);
          ASSERT_FALSE(delegate.is_null())
              << "a non-root ConfigureAdmin could not create an account: "
              << ::ToString(step);
          step = session.Call(
              kUserManagement, kModifyUser,
              {scada::LocalizedText{kDelegate}, /*modify_password=*/true,
               scada::LocalizedText{kPassword},
               /*modify_user_configuration=*/false, scada::UInt32{0},
               /*modify_description=*/false, scada::String{}});
          ASSERT_TRUE(step) << "a non-root ConfigureAdmin could not set a "
                               "password: "
                            << ::ToString(step);
          step = session.Call(
              kConfigureAdminRole, kRoleTypeAddIdentity,
              {scada::Variant{scada::MakeIdentityMappingRuleObject(
                  {.criteria_type = scada::IdentityCriteriaType::kUserName,
                   .criteria = "E2E Delegate"})}});
          ASSERT_TRUE(step) << "a non-root ConfigureAdmin could not grant a "
                               "Role: "
                            << ::ToString(step);
        };
        if (Protocol() == E2eProtocol::OpcUa) {
          ProxyOpcUaSession session;
          administer_as_account(session);
        } else {
          ProxyRemoteSession session;
          administer_as_account(session);
        }
        if (::testing::Test::HasFatalFailure())
          return;
        EXPECT_TRUE(can_configure(kDelegate, kPassword))
            << "the Role a non-root ConfigureAdmin granted did not take "
               "effect at sign-in";
        ASSERT_TRUE(admin.DeleteNode(delegate).ok());

        // --- A rename is honoured at sign-in --------------------------------
        status = admin.WriteDisplayName(account, kRenamedAccount);
        ASSERT_TRUE(status)
            << "renaming the account was refused: " << ::ToString(status);
        EXPECT_TRUE(sign_in(kRenamedAccount, kPassword))
            << "a renamed account cannot sign in under its new name";
        EXPECT_FALSE(sign_in(kAccount, kPassword))
            << "a renamed account still signs in under its old name";
        // Its Role follows it: the grant names the account, and the server
        // rewrites it to the new name (backlog 977). The rewrite lands just
        // after the rename commits, so allow it a moment.
        EXPECT_TRUE(WaitUntilTrue([&] {
          return can_configure(kRenamedAccount, kPassword);
        })) << "a renamed account lost the Role granted under its old name";

        // --- A deletion is honoured at sign-in ------------------------------
        const auto deleted = admin.DeleteNode(account);
        ASSERT_TRUE(deleted.ok());
        ASSERT_THAT(*deleted, ::testing::ElementsAre(scada::StatusCode::Good));
        EXPECT_FALSE(sign_in(kRenamedAccount, kPassword))
            << "a deleted account can still sign in";

        // A new account under the deleted one's name starts with no Role: the
        // server removed the grant with the account (backlog 977).
        const scada::NodeId successor = AddObject(
            admin, kUsersFolder, kUserTypeId, kRenamedAccount, &status);
        ASSERT_FALSE(successor.is_null())
            << "recreating the account was refused: " << ::ToString(status);
        status = admin.Call(
            kUserManagement, kModifyUser,
            {scada::LocalizedText{kRenamedAccount}, /*modify_password=*/true,
             scada::LocalizedText{kPassword},
             /*modify_user_configuration=*/false, scada::UInt32{0},
             /*modify_description=*/false, scada::String{}});
        ASSERT_TRUE(status) << ::ToString(status);
        EXPECT_FALSE(can_configure(kRenamedAccount, kPassword))
            << "a new account inherited the Role of a deleted one by name";
        ASSERT_TRUE(admin.DeleteNode(successor).ok());

        // --- Objects and devices reach every process that reads them -------
        const scada::NodeId group =
            AddObject(admin, kDataItemsRoot, kDataGroupTypeId,
                      u"E2E propagation group", &status);
        ASSERT_FALSE(group.is_null())
            << "creating an object was refused: " << ::ToString(status);
        const scada::NodeId link =
            AddObject(admin, kDevicesRoot, kIec60870LinkTypeId,
                      u"E2E propagation link", &status);
        ASSERT_FALSE(link.is_null())
            << "creating a device was refused: " << ::ToString(status);

        // Created through the proxy, served back through it before the rename.
        EXPECT_EQ(WaitForDisplayName(admin, group,
                                     std::u16string{u"E2E propagation group"}),
                  std::u16string{u"E2E propagation group"});
        EXPECT_EQ(WaitForDisplayName(admin, link,
                                     std::u16string{u"E2E propagation link"}),
                  std::u16string{u"E2E propagation link"});
        status = admin.WriteDisplayName(group, u"E2E group renamed");
        ASSERT_TRUE(status)
            << "renaming an object was refused: " << ::ToString(status);
        status = admin.WriteDisplayName(link, u"E2E link renamed");
        ASSERT_TRUE(status)
            << "renaming a device was refused: " << ::ToString(status);
        EXPECT_EQ(WaitForDisplayName(admin, group,
                                     std::u16string{u"E2E group renamed"}),
                  std::u16string{u"E2E group renamed"});
        EXPECT_EQ(WaitForDisplayName(admin, link,
                                     std::u16string{u"E2E link renamed"}),
                  std::u16string{u"E2E link renamed"});

        // Behind the proxy, the same names from the processes themselves: the
        // config tier owns the configuration, and the IEC 104 edge serves the
        // link from it.
        if (Topology() == ServerTopology::Cluster) {
          ProxyOpcUaSession config;
          ASSERT_TRUE(config.Connect(config_tier_->opcua_port()));
          EXPECT_EQ(WaitForDisplayName(config, group,
                                       std::u16string{u"E2E group renamed"}),
                    std::u16string{u"E2E group renamed"});
          EXPECT_EQ(WaitForDisplayName(config, link,
                                       std::u16string{u"E2E link renamed"}),
                    std::u16string{u"E2E link renamed"});
          ProxyOpcUaSession edge;
          ASSERT_TRUE(
              edge.Connect(cluster_->Tier(ClusterTier::kIec104)->opcua_port()));
          EXPECT_EQ(WaitForDisplayName(edge, link,
                                       std::u16string{u"E2E link renamed"}),
                    std::u16string{u"E2E link renamed"})
              << "the IEC 104 edge did not see the renamed link";
        }

        ASSERT_TRUE(admin.DeleteNode(group).ok());
        ASSERT_TRUE(admin.DeleteNode(link).ok());
        // What the Client shows is its parent's children, so a deletion is
        // judged there.
        EXPECT_TRUE(WaitUntilNotAChild(admin, kDataItemsRoot, group))
            << "a deleted object is still listed";
        EXPECT_TRUE(WaitUntilNotAChild(admin, kDevicesRoot, link))
            << "a deleted device is still listed";
        if (Topology() == ServerTopology::Cluster) {
          ProxyOpcUaSession config;
          ASSERT_TRUE(config.Connect(config_tier_->opcua_port()));
          EXPECT_EQ(WaitForDisplayName(config, group, std::nullopt),
                    std::nullopt)
              << "the config tier still serves a deleted object";
          ProxyOpcUaSession edge;
          ASSERT_TRUE(
              edge.Connect(cluster_->Tier(ClusterTier::kIec104)->opcua_port()));
          EXPECT_TRUE(WaitUntilNotAChild(edge, kDevicesRoot, link))
              << "the IEC 104 edge still lists a deleted device";
          // And a Read of the deleted id fails there too. It used to answer
          // Good with an empty name: the edge's remote configuration turned
          // the config tier's per-node error into an empty node (backlog 978,
          // MakeNodeStateFromCoreAttributes).
          EXPECT_EQ(WaitForDisplayName(edge, link, std::nullopt), std::nullopt)
              << "the IEC 104 edge still serves a deleted device";
        }
      });
}

// The account-administration commands, end to end: Disable Account keeps an
// account from signing in and Enable Account lets it back (backlog 149), and
// in the tier split the inter-process service account `svc`, which every
// process signs in with, refuses the Client's delete, rename, password reset,
// disable and role change (backlog 882) — while it keeps working.
TEST_P(ClientServerE2eTest, Accounts_DisableEnableAndAProtectedServiceAccount) {
  if (UsesExternalServer())
    GTEST_SKIP() << "the test creates, disables and deletes accounts";

  StartServer();

  const auto sign_in = [this](std::u16string user,
                              std::u16string password) -> scada::Status {
    if (Protocol() == E2eProtocol::OpcUa) {
      ProxyOpcUaSession session;
      return session.Connect(opcua_port_, std::move(user), std::move(password));
    }
    ProxyRemoteSession session;
    return session.Connect(remote_port_, std::move(user), std::move(password));
  };
  const auto modify_user = [](auto& admin, std::u16string name,
                              std::optional<std::u16string> password,
                              std::optional<scada::UInt32> mask) {
    return admin.Call(
        kUserManagement, kModifyUser,
        {scada::LocalizedText{name}, password.has_value(),
         scada::LocalizedText{password.value_or(u"")}, mask.has_value(),
         mask.value_or(0), /*modify_description=*/false, scada::String{}});
  };
  constexpr char16_t kAccount[] = u"E2E Shift";
  constexpr char16_t kPassword[] = u"E2e-operator-pass-2";
  constexpr scada::UInt32 kDisabled = 2;  // Part 18 §5.2.3 Disabled bit

  WithTransferSession(
      Protocol(), opcua_port_, remote_port_, u"root", [&](auto& admin) {
        scada::Status status{scada::StatusCode::Good};
        const scada::NodeId account =
            AddObject(admin, kUsersFolder, kUserTypeId, kAccount, &status);
        ASSERT_FALSE(account.is_null()) << ::ToString(status);
        ASSERT_TRUE(modify_user(admin, kAccount, std::u16string{kPassword},
                                std::nullopt));
        ASSERT_TRUE(sign_in(kAccount, kPassword));

        status = modify_user(admin, kAccount, std::nullopt, kDisabled);
        ASSERT_TRUE(status)
            << "Disable Account was refused: " << ::ToString(status);
        // Behind the proxy the change lands a moment after the call returns:
        // the proxy reads scada-config through a cache that scada-config's
        // change events invalidate, and those are batched (100 ms).
        EXPECT_TRUE(WaitUntilTrue([&] {
          return !sign_in(kAccount, kPassword);
        })) << "a disabled account can still sign in";
        status = modify_user(admin, kAccount, std::nullopt, scada::UInt32{0});
        ASSERT_TRUE(status)
            << "Enable Account was refused: " << ::ToString(status);
        EXPECT_TRUE(WaitUntilTrue([&] {
          return !!sign_in(kAccount, kPassword);
        })) << "an enabled account cannot sign in";
        ASSERT_TRUE(admin.DeleteNode(account).ok());

        if (Topology() != ServerTopology::Cluster)
          return;
        // svc is the config tier's provisioned account (id 100).
        const scada::NodeId svc{100, 5};
        const auto deleted = admin.DeleteNode(svc);
        ASSERT_TRUE(deleted.ok());
        EXPECT_THAT(
            *deleted,
            ::testing::Not(::testing::ElementsAre(scada::StatusCode::Good)))
            << "the service account was deleted";
        EXPECT_FALSE(admin.WriteDisplayName(svc, u"svc2"))
            << "the service account was renamed";
        EXPECT_FALSE(
            modify_user(admin, u"svc", std::u16string{u"x"}, std::nullopt))
            << "the service account's password was reset";
        EXPECT_FALSE(modify_user(admin, u"svc", std::nullopt, kDisabled))
            << "the service account was disabled";
        EXPECT_FALSE(admin.Call(
            kConfigureAdminRole, kRoleTypeRemoveIdentity,
            {scada::Variant{scada::MakeIdentityMappingRuleObject(
                {.criteria_type = scada::IdentityCriteriaType::kUserName,
                 .criteria = "svc"})}}))
            << "a Role was taken from the service account";
      });

  // The processes still reach each other as svc: a fresh session through the
  // proxy reads an edge's device tree.
  if (Topology() == ServerTopology::Cluster) {
    ProxyOpcUaSession session;
    ASSERT_TRUE(session.Connect(opcua_port_));
    const auto devices = session.BrowseChildren(kDevicesRoot);
    ASSERT_TRUE(devices.ok());
    ASSERT_FALSE(devices->empty());
    EXPECT_FALSE(devices->front().references.empty());
  }
}

// User administration on a hosted Server (docs/ops/hosted-opcua-listener.md):
// the administrator account the customer is handed signs in over the
// SignAndEncrypt UserName listener and creates an account, sets its password
// and grants it a Role, and the new account then signs in there. The same
// services the Client's Create - User, Set Password... and Roles... commands
// call, through the Client's own OPC UA data services. Runs only against an
// external OPC UA target with SCADA_E2E_EXTERNAL_TRUSTED_CERT set, and leaves
// it as it found it; the hermetic topologies have
// ConfigurationChanges_ReachEveryServerCopy.
TEST_P(ClientServerE2eTest, Accounts_HostedAdministratorManagesUsers) {
  const auto* target = GetExternalServerTarget();
  if (!target || Protocol() != E2eProtocol::OpcUa ||
      target->trusted_certificate.empty()) {
    GTEST_SKIP() << "needs an external OPC UA target and "
                    "SCADA_E2E_EXTERNAL_TRUSTED_CERT";
  }

  constexpr char16_t kAccount[] = u"E2E Hosted Operator";
  constexpr char16_t kPassword[] = u"E2e-hosted-pass-1";
  const scada::NodeId kOperatorRole{15680, 0};
  const auto sign_in = [&](std::u16string user, std::u16string password,
                           const char* pki) {
    ProxyOpcUaSession session;
    return session.ConnectSecured(target->opcua_host, std::move(user),
                                  std::move(password), workspace_.path() / pki,
                                  target->trusted_certificate);
  };

  ProxyOpcUaSession admin;
  ASSERT_TRUE(admin.ConnectSecured(
      target->opcua_host, UtfConvert<char16_t>(target->user),
      UtfConvert<char16_t>(target->password), workspace_.path() / "pki-admin",
      target->trusted_certificate))
      << "the administrator could not sign in";

  scada::Status status{scada::StatusCode::Good};
  const scada::NodeId account =
      AddObject(admin, kUsersFolder, kUserTypeId, kAccount, &status);
  ASSERT_FALSE(account.is_null())
      << "Create - User was refused: " << ::ToString(status);
  status =
      admin.Call(kUserManagement, kModifyUser,
                 {scada::LocalizedText{kAccount},
                  /*modify_password=*/true, scada::LocalizedText{kPassword},
                  /*modify_user_configuration=*/false, scada::UInt32{0},
                  /*modify_description=*/false, scada::String{}});
  EXPECT_TRUE(status) << "Set Password... was refused: " << ::ToString(status);
  status =
      admin.Call(kOperatorRole, kRoleTypeAddIdentity,
                 {scada::Variant{scada::MakeIdentityMappingRuleObject(
                     {.criteria_type = scada::IdentityCriteriaType::kUserName,
                      .criteria = "E2E Hosted Operator"})}});
  EXPECT_TRUE(status) << "granting Operator was refused: "
                      << ::ToString(status);
  EXPECT_TRUE(sign_in(kAccount, kPassword, "pki-account"))
      << "the account the administrator made cannot sign in";

  const auto deleted = admin.DeleteNode(account);
  ASSERT_TRUE(deleted.ok());
  EXPECT_THAT(*deleted, ::testing::ElementsAre(scada::StatusCode::Good));
  EXPECT_FALSE(sign_in(kAccount, kPassword, "pki-account"))
      << "a deleted account can still sign in";
}

INSTANTIATE_TEST_SUITE_P(
    Protocols,
    ClientServerE2eTest,
    // Full matrix: each backend protocol against both server topologies — one
    // device tier (SingleTier) and the real tier split behind an aggregating
    // proxy (Cluster). The two multi-protocol/history tests self-skip under
    // SingleTier (see their bodies); everything else runs under both, proving
    // the client behaves identically one-process or clustered.
    ::testing::Values(E2eParam{E2eProtocol::Remote, ServerTopology::SingleTier},
                      E2eParam{E2eProtocol::OpcUa, ServerTopology::SingleTier},
                      E2eParam{E2eProtocol::Remote, ServerTopology::Cluster},
                      E2eParam{E2eProtocol::OpcUa, ServerTopology::Cluster}),
    [](const ::testing::TestParamInfo<E2eParam>& info) {
      return E2eParamName(info.param);
    });

}  // namespace
}  // namespace client::test
