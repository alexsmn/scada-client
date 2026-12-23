#pragma once

#include "base/any_executor.h"
#include "base/any_executor_timer.h"
#include "base/awaitable.h"
#include "scada/connection_namespace_table.h"
#include "scada/data_services.h"
#include "scada/services.h"
#include "scada/session_service.h"
#include "scada/status.h"

#include <boost/json/value.hpp>
#include <boost/signals2/signal.hpp>

#include <chrono>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class MasterDataServices;
class RoutingDataServices;
class SettingsStore;

// One server the client connects to besides the one it signs in to, as the
// Connections list keeps it (docs/product/qt-client-multi-server.md, "Sign-in,
// status and identity"; decision B keeps the list in the workstation's
// settings).
struct ConnectionDefinition {
  // How the connection is shown: its root in the Nodes pane, its row in the
  // status bar's tooltip.
  std::u16string display_name;

  // The name references use for this server ("svu="): the server's
  // ApplicationUri by default, or a name unique on this site when two servers
  // share one (decision A).
  std::string server_uri;

  // The OPC UA endpoint, e.g. "opc.tcp://plant-2:4840".
  std::string endpoint;

  scada::SessionSecuritySettings::Mode security_mode =
      scada::SessionSecuritySettings::Mode::None;

  // The account to sign in as; empty signs in anonymously. Its password is
  // never stored: it is asked for at sign-in (decision C).
  std::u16string user_name;

  bool operator==(const ConnectionDefinition&) const = default;
};

// The Connections list as JSON, and back. A malformed entry is skipped.
boost::json::value ConnectionDefinitionsToJson(
    const std::vector<ConnectionDefinition>& definitions);
std::vector<ConnectionDefinition> ConnectionDefinitionsFromJson(
    const boost::json::value& json);

// The Connections list in the workstation's settings store, under
// kConnectionsSettingName; an absent or unreadable value is an empty list.
inline constexpr std::string_view kConnectionsSettingName = "Connections";
std::vector<ConnectionDefinition> ReadConnectionDefinitions(
    const SettingsStore& store);
void WriteConnectionDefinitions(
    SettingsStore& store,
    const std::vector<ConnectionDefinition>& definitions);

struct ConnectionManagerContext {
  AnyExecutor executor_;
  std::shared_ptr<scada::ConnectionNamespaceTable> namespace_table_;
  RoutingDataServices& routing_;

  // Builds one connection's services, its namespaces given connection id's
  // entries in `namespace_table_` (the OpcUa backend in the client); nullopt
  // when it cannot.
  std::function<std::optional<DataServices>(scada::ConnectionId)>
      create_services_;

  // The security a connection signs in with: the client's own certificate and
  // trust list for a secured mode.
  std::function<scada::SessionSecuritySettings(const ConnectionDefinition&)>
      security_settings_;

  // Asks for the password of a connection with a user name; nullopt cancels
  // that connection. Null signs in with an empty password.
  std::function<Awaitable<std::optional<std::u16string>>(
      const ConnectionDefinition&)>
      ask_password_;

  // The waits before each reconnect after a connection drops; the last one
  // repeats. The primary waits 5 s, then 30 s.
  std::vector<std::chrono::milliseconds> reconnect_delays_ = {
      std::chrono::seconds{5}, std::chrono::seconds{30}};

  // Told when a connection that was signed in drops: its definition, why, and
  // how long until it tries again (zero when it does not). The client writes
  // one local event for it, as it does for the primary
  // (docs/product/qt-client-multi-server.md, "Sign-in, status and identity").
  // A sign-out the client asked for is not a drop. May be null.
  std::function<void(const ConnectionDefinition&,
                     const scada::Status&,
                     std::chrono::milliseconds reconnect_in)>
      on_dropped_;
};

// The client's connections besides the primary: it builds each one's services
// on the shared namespace table, signs it in, registers it with the router
// (which then shows it as a root and routes its nodes to it), and reconnects
// it on its own timer when it drops. A connection that cannot sign in stays
// registered, so its nodes answer Bad_Disconnected, and keeps retrying.
//
// Each definition keeps its connection id for the manager's life, keyed by
// its server URI, so a node of that server keeps its local index across
// reconnects and across a second ConnectAll.
class ConnectionManager : private ConnectionManagerContext {
 public:
  explicit ConnectionManager(ConnectionManagerContext&& context);
  ~ConnectionManager();

  ConnectionManager(const ConnectionManager&) = delete;
  ConnectionManager& operator=(const ConnectionManager&) = delete;

  // SetDefinitions, then SignInPending.
  Awaitable<void> ConnectAll(std::vector<ConnectionDefinition> definitions);

  // Makes the held connections `definitions`, at once: a connection no longer
  // listed, or listed differently, is unregistered (and signed out behind);
  // a new one is registered with the router, so its root shows and a view
  // that subscribes to its nodes now gets values once it signs in. An
  // unchanged one stays as it is, connected or not.
  void SetDefinitions(std::vector<ConnectionDefinition> definitions);

  // Signs in every held connection that has not tried yet; completes when
  // each first attempt has finished, whatever its result. The passwords are
  // asked for one connection after another, so two prompts never stack; the
  // sign-ins then run concurrently, so a server that is slow to answer does
  // not hold the others back. A failed one keeps retrying on its own timer.
  Awaitable<void> SignInPending();

  // Signs every connection out and unregisters it.
  Awaitable<void> DisconnectAll();

  // One connection's state, for the status bar and the Connections dialog.
  struct State {
    scada::ConnectionId id = 0;
    ConnectionDefinition definition;
    bool connected = false;
    // The last sign-in or drop status; Good while connected.
    scada::Status status{scada::StatusCode::Good};
    // Signed in at least once and asked whether it is our server, so its
    // services can be built on (its alarms, docs/product/
    // qt-client-multi-server.md phase 5).
    bool ready = false;
  };
  std::vector<State> states() const;

  // The services of connection `id`, as its own MasterDataServices hands
  // them out; their session says whether the server is ours once `ready`.
  // Empty for an id the manager does not hold.
  scada::services ServicesOf(scada::ConnectionId id) const;

  // The namespace URI at local index `index`, whichever connection owns it;
  // nullopt for an index the shared table never gave.
  std::optional<std::string> NamespaceUriOf(scada::NamespaceIndex index) const;

  // The connection whose server URI is `server_uri`, for a "svu=" reference.
  std::optional<scada::ConnectionId> FindByServerUri(
      std::string_view server_uri) const;

  // The connection id of `server_uri`, reserving one when no definition has
  // named it yet. A stored reference naming a server that is not in the
  // Connections list (or not yet connected) so still resolves to a NodeId,
  // whose nodes answer Bad_Disconnected, and is written back unchanged.
  scada::ConnectionId ConnectionIdFor(std::string_view server_uri);

  // The server URI a connection id was given for; nullopt for the primary and
  // an id this manager never gave.
  std::optional<std::string> ServerUriOf(scada::ConnectionId id) const;

  // Fires after any connection's state changes.
  boost::signals2::scoped_connection SubscribeStateChanged(
      const std::function<void()>& callback);

 private:
  struct Entry;

  // Whether `entry` is still held: DisconnectAll and SetDefinitions drop
  // entries while a sign-in is under way.
  bool IsCurrent(const std::shared_ptr<Entry>& entry) const;
  // Builds `entry`'s sign-in parameters once, asking for its password if it
  // has a user; false when the operator cancelled the prompt.
  Awaitable<bool> PrepareSignIn(std::shared_ptr<Entry> entry);
  Awaitable<void> SignIn(std::shared_ptr<Entry> entry);
  void OnSessionStateChanged(const std::shared_ptr<Entry>& entry,
                             bool connected,
                             const scada::Status& status);
  // Starts `entry`'s retry timer; returns its delay, zero when there is none.
  std::chrono::milliseconds ScheduleReconnect(
      const std::shared_ptr<Entry>& entry);

  std::map<scada::ConnectionId, std::shared_ptr<Entry>> entries_;
  std::map<std::string, scada::ConnectionId> ids_;
  scada::ConnectionId next_id_ = scada::kPrimaryConnection + 1;
  boost::signals2::signal<void()> state_changed_;
};
