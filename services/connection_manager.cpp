#include "services/connection_manager.h"

#include "base/async_completion.h"
#include "base/boost_log.h"
#include "base/settings_store.h"
#include "base/utf_convert.h"
#include "common/master_data_services.h"
#include "common/routing_data_services.h"
#include "services/server_kind.h"

#include <boost/json.hpp>

#include <algorithm>
#include <utility>

namespace {

BoostLogger& Logger() {
  static BoostLogger logger{LOG_NAME("ConnectionManager")};
  return logger;
}

std::string_view SecurityModeName(scada::SessionSecuritySettings::Mode mode) {
  switch (mode) {
    case scada::SessionSecuritySettings::Mode::Auto:
      return "auto";
    case scada::SessionSecuritySettings::Mode::SignAndEncrypt:
      return "sign-and-encrypt";
    case scada::SessionSecuritySettings::Mode::None:
      break;
  }
  return "none";
}

scada::SessionSecuritySettings::Mode SecurityModeFromName(
    std::string_view name) {
  if (name == "auto")
    return scada::SessionSecuritySettings::Mode::Auto;
  if (name == "sign-and-encrypt")
    return scada::SessionSecuritySettings::Mode::SignAndEncrypt;
  return scada::SessionSecuritySettings::Mode::None;
}

std::string StringField(const boost::json::object& object,
                        std::string_view key) {
  const boost::json::value* value = object.if_contains(key);
  if (!value || !value->is_string())
    return {};
  return std::string{value->as_string()};
}

}  // namespace

boost::json::value ConnectionDefinitionsToJson(
    const std::vector<ConnectionDefinition>& definitions) {
  boost::json::array array;
  for (const ConnectionDefinition& definition : definitions) {
    array.push_back(boost::json::object{
        {"name", UtfConvert<char>(definition.display_name)},
        {"server_uri", definition.server_uri},
        {"endpoint", definition.endpoint},
        {"security", SecurityModeName(definition.security_mode)},
        {"user", UtfConvert<char>(definition.user_name)}});
  }
  return array;
}

std::vector<ConnectionDefinition> ConnectionDefinitionsFromJson(
    const boost::json::value& json) {
  std::vector<ConnectionDefinition> definitions;
  const boost::json::array* array = json.if_array();
  if (!array)
    return definitions;
  for (const boost::json::value& item : *array) {
    const boost::json::object* object = item.if_object();
    if (!object)
      continue;
    ConnectionDefinition definition{
        .display_name = UtfConvert<char16_t>(StringField(*object, "name")),
        .server_uri = StringField(*object, "server_uri"),
        .endpoint = StringField(*object, "endpoint"),
        .security_mode = SecurityModeFromName(StringField(*object, "security")),
        .user_name = UtfConvert<char16_t>(StringField(*object, "user"))};
    // A connection is its endpoint and the name references use for it.
    if (definition.endpoint.empty() || definition.server_uri.empty())
      continue;
    if (definition.display_name.empty())
      definition.display_name = UtfConvert<char16_t>(definition.server_uri);
    definitions.push_back(std::move(definition));
  }
  return definitions;
}

std::vector<ConnectionDefinition> ReadConnectionDefinitions(
    const SettingsStore& store) {
  const std::string text = store.ReadString(kConnectionsSettingName);
  if (text.empty())
    return {};
  boost::system::error_code error;
  const boost::json::value json = boost::json::parse(text, error);
  if (error) {
    LOG_WARNING(Logger()) << "The Connections setting is not JSON; ignored"
                          << LOG_TAG("Error", error.message());
    return {};
  }
  return ConnectionDefinitionsFromJson(json);
}

void WriteConnectionDefinitions(
    SettingsStore& store,
    const std::vector<ConnectionDefinition>& definitions) {
  store.Write(kConnectionsSettingName,
              boost::json::serialize(ConnectionDefinitionsToJson(definitions)));
}

struct ConnectionManager::Entry {
  scada::ConnectionId id = 0;
  ConnectionDefinition definition;
  std::shared_ptr<MasterDataServices> master;
  // The parameters of the first sign-in, kept to sign in again; the password
  // lives here only, in memory, for this client's life.
  std::optional<scada::SessionConnectParams> params;
  bool connected = false;
  // Whether the session ever signed in: a drop then reconnects it, while a
  // failed first sign-in builds its services again and retries.
  bool ever_connected = false;
  scada::Status status{scada::StatusCode::Good};
  // The session wrapped to answer IsScada() for this server, and whether it
  // has been asked.
  std::shared_ptr<ServerKindSessionService> kind_session;
  bool kind_known = false;
  std::size_t retry = 0;
  AnyExecutorTimer retry_timer;
  boost::signals2::scoped_connection state_connection;
};

ConnectionManager::ConnectionManager(ConnectionManagerContext&& context)
    : ConnectionManagerContext{std::move(context)} {}

ConnectionManager::~ConnectionManager() {
  for (const auto& [id, entry] : entries_)
    routing_.RemoveConnection(id);
}

scada::ConnectionId ConnectionManager::ConnectionIdFor(
    std::string_view server_uri) {
  const auto [it, inserted] =
      ids_.try_emplace(std::string{server_uri}, next_id_);
  if (inserted)
    ++next_id_;
  return it->second;
}

std::optional<std::string> ConnectionManager::ServerUriOf(
    scada::ConnectionId id) const {
  for (const auto& [server_uri, server_id] : ids_) {
    if (server_id == id)
      return server_uri;
  }
  return std::nullopt;
}

Awaitable<void> ConnectionManager::ConnectAll(
    std::vector<ConnectionDefinition> definitions) {
  SetDefinitions(std::move(definitions));
  co_await SignInPending();
}

void ConnectionManager::SetDefinitions(
    std::vector<ConnectionDefinition> definitions) {
  // Which entry each definition keeps or makes; a definition whose server URI
  // an earlier one took is ignored.
  std::map<scada::ConnectionId, ConnectionDefinition> wanted;
  for (ConnectionDefinition& definition : definitions) {
    const scada::ConnectionId id = ConnectionIdFor(definition.server_uri);
    if (wanted.contains(id)) {
      LOG_WARNING(Logger()) << "Two connections share a server URI; the "
                               "second is ignored"
                            << LOG_TAG("ServerUri", definition.server_uri);
      continue;
    }
    wanted.emplace(id, std::move(definition));
  }

  bool changed = false;
  // Drop what is gone or changed: unregistered now, signed out behind.
  for (auto it = entries_.begin(); it != entries_.end();) {
    const auto keep = wanted.find(it->first);
    if (keep != wanted.end() && keep->second == it->second->definition) {
      wanted.erase(keep);
      ++it;
      continue;
    }
    std::shared_ptr<Entry> entry = it->second;
    entry->retry_timer.Stop();
    entry->state_connection.disconnect();
    routing_.RemoveConnection(it->first);
    if (entry->connected) {
      CoSpawn(executor_, [entry]() -> Awaitable<void> {
        co_await entry->master->Disconnect();
      });
    }
    it = entries_.erase(it);
    changed = true;
  }

  for (auto& [id, definition] : wanted) {
    auto entry = std::make_shared<Entry>();
    entry->id = id;
    entry->definition = std::move(definition);
    entry->master = std::make_shared<MasterDataServices>(executor_);
    entry->retry_timer = AnyExecutorTimer{executor_};
    entry->state_connection = entry->master->SubscribeSessionStateChanged(
        [this, weak = std::weak_ptr<Entry>{entry}](
            bool connected, const scada::Status& status) {
          if (auto entry = weak.lock())
            OnSessionStateChanged(entry, connected, status);
        });
    // Registered before it signs in, so its root shows, its nodes answer
    // Bad_Disconnected rather than reach another server meanwhile, and a
    // view that subscribes to one gets the item its MasterDataServices
    // subscribes once connected.
    routing_.AddConnection(
        id, entry->master->as_services(),
        scada::LocalizedText{entry->definition.display_name});
    entries_.emplace(id, std::move(entry));
    changed = true;
  }
  if (changed)
    state_changed_();
}

Awaitable<void> ConnectionManager::SignInPending() {
  std::vector<std::shared_ptr<Entry>> pending;
  for (const auto& [id, entry] : entries_) {
    if (!entry->connected && !entry->params)
      pending.push_back(entry);
  }

  // The prompts, one at a time: a modal dialog per server, never two at once.
  std::vector<std::shared_ptr<Entry>> ready;
  for (const std::shared_ptr<Entry>& entry : pending) {
    if (co_await PrepareSignIn(entry))
      ready.push_back(entry);
  }
  // A prompt is modal but not exclusive: the list may have been replaced or
  // signed out while it was open.
  std::erase_if(ready, [this](const std::shared_ptr<Entry>& entry) {
    return !IsCurrent(entry);
  });
  if (ready.empty())
    co_return;

  // The sign-ins, all at once: a server that takes its time to answer (or
  // never does, until the transport gives up) delays only itself.
  auto remaining = std::make_shared<std::size_t>(ready.size());
  const scada::base::AsyncCompletion done{executor_};
  for (const std::shared_ptr<Entry>& entry : ready) {
    CoSpawn(executor_, [this, entry, remaining, done]() -> Awaitable<void> {
      try {
        co_await SignIn(entry);
      } catch (...) {
        // SignIn reports a failure as the entry's status; an exception here
        // must still let the wait below finish.
      }
      if (--*remaining == 0)
        done.Complete();
    });
  }
  co_await done.Wait();
}

Awaitable<void> ConnectionManager::DisconnectAll() {
  auto entries = std::move(entries_);
  entries_.clear();
  for (auto& [id, entry] : entries) {
    entry->retry_timer.Stop();
    entry->state_connection.disconnect();
    routing_.RemoveConnection(id);
    if (entry->connected)
      co_await entry->master->Disconnect();
  }
  if (!entries.empty())
    state_changed_();
}

bool ConnectionManager::IsCurrent(const std::shared_ptr<Entry>& entry) const {
  const auto i = entries_.find(entry->id);
  return i != entries_.end() && i->second == entry;
}

Awaitable<bool> ConnectionManager::PrepareSignIn(std::shared_ptr<Entry> entry) {
  if (entry->params)
    co_return true;
  std::u16string password;
  if (!entry->definition.user_name.empty() && ask_password_) {
    std::optional<std::u16string> asked =
        co_await ask_password_(entry->definition);
    if (!asked) {
      entry->status = scada::Status{scada::StatusCode::Bad_UserAccessDenied};
      state_changed_();
      co_return false;
    }
    password = std::move(*asked);
  }
  entry->params = scada::SessionConnectParams{
      .connection_string = entry->definition.endpoint,
      .user_name = scada::LocalizedText{entry->definition.user_name},
      .password = scada::LocalizedText{std::move(password)},
      .security = security_settings_
                      ? security_settings_(entry->definition)
                      : scada::SessionSecuritySettings{
                            .mode = entry->definition.security_mode}};
  co_return true;
}

Awaitable<void> ConnectionManager::SignIn(std::shared_ptr<Entry> entry) {
  if (!co_await PrepareSignIn(entry))
    co_return;

  // A failed first sign-in leaves a session that never opened; build the
  // services again rather than reuse it.
  std::optional<DataServices> services = create_services_(entry->id);
  if (!services) {
    entry->status = scada::Status{scada::StatusCode::Bad_NotSupported};
    state_changed_();
    co_return;
  }
  // As ClientApplication wraps the primary's: the OPC UA session cannot say
  // whether the server is ours, so it is asked once signed in.
  entry->kind_session =
      std::make_shared<ServerKindSessionService>(services->session_service_);
  services->session_service_ = entry->kind_session;
  // Signed in on its own session first, and handed to the MasterDataServices
  // only once connected -- the primary's order (ClientApplication sets its
  // services after the login). MasterDataServices takes services as up and
  // subscribes every waiting monitored item on them at once; given a session
  // still signing in, those subscriptions would fail and never be made again.
  const scada::Status status =
      co_await services->session_service_->ConnectStatus(*entry->params);
  if (!IsCurrent(entry)) {
    // Disconnected meanwhile: the session just opened belongs to nobody.
    if (status.good())
      co_await services->session_service_->Disconnect();
    co_return;
  }
  if (status.good()) {
    if (!entry->kind_known && services->attribute_service_) {
      entry->kind_session->set_server_kind(co_await ReadServerKind(
          services->attribute_service_, services->view_service_));
      if (!IsCurrent(entry)) {
        co_await services->session_service_->Disconnect();
        co_return;
      }
      entry->kind_known = true;
    }
    // Emits "connected" through the master, which OnSessionStateChanged hears.
    entry->master->SetServices(std::move(*services));
    co_return;
  }
  if (status.bad()) {
    LOG_WARNING(Logger()) << "Cannot sign in"
                          << LOG_TAG("Endpoint", entry->definition.endpoint)
                          << LOG_TAG("Status", ToString(status));
    entry->connected = false;
    entry->status = status;
    state_changed_();
    ScheduleReconnect(entry);
  }
}

void ConnectionManager::OnSessionStateChanged(
    const std::shared_ptr<Entry>& entry,
    bool connected,
    const scada::Status& status) {
  const bool was_connected = entry->connected;
  entry->connected = connected;
  if (connected) {
    entry->ever_connected = true;
    entry->retry = 0;
    entry->retry_timer.Stop();
    entry->status = scada::Status{scada::StatusCode::Good};
  } else {
    entry->status = status.bad()
                        ? status
                        : scada::Status{scada::StatusCode::Bad_Disconnected};
    const std::chrono::milliseconds delay = ScheduleReconnect(entry);
    if (was_connected && on_dropped_)
      on_dropped_(entry->definition, entry->status, delay);
  }
  state_changed_();
}

std::chrono::milliseconds ConnectionManager::ScheduleReconnect(
    const std::shared_ptr<Entry>& entry) {
  if (reconnect_delays_.empty())
    return {};
  const auto delay =
      reconnect_delays_[std::min(entry->retry, reconnect_delays_.size() - 1)];
  ++entry->retry;
  entry->retry_timer.StartOne(
      delay, [this, weak = std::weak_ptr<Entry>{entry}] {
        auto entry = weak.lock();
        if (!entry || entry->connected)
          return;
        if (entry->ever_connected) {
          CoSpawn(executor_, [master = entry->master]() -> Awaitable<void> {
            co_await master->Reconnect();
          });
        } else {
          CoSpawn(executor_, [this, entry]() -> Awaitable<void> {
            co_await SignIn(entry);
          });
        }
      });
  return delay;
}

std::vector<ConnectionManager::State> ConnectionManager::states() const {
  std::vector<State> states;
  for (const auto& [id, entry] : entries_) {
    states.push_back(State{.id = id,
                           .definition = entry->definition,
                           .connected = entry->connected,
                           .status = entry->status,
                           .ready = entry->kind_known});
  }
  return states;
}

scada::services ConnectionManager::ServicesOf(scada::ConnectionId id) const {
  const auto it = entries_.find(id);
  if (it == entries_.end())
    return {};
  return it->second->master->as_services();
}

std::optional<std::string> ConnectionManager::NamespaceUriOf(
    scada::NamespaceIndex index) const {
  return namespace_table_->UriOf(index);
}

std::optional<scada::ConnectionId> ConnectionManager::FindByServerUri(
    std::string_view server_uri) const {
  for (const auto& [id, entry] : entries_) {
    if (entry->definition.server_uri == server_uri)
      return id;
  }
  return std::nullopt;
}

boost::signals2::scoped_connection ConnectionManager::SubscribeStateChanged(
    const std::function<void()>& callback) {
  return state_changed_.connect(callback);
}
