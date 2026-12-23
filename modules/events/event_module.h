#pragma once

#include "base/any_executor.h"
#include "base/awaitable.h"
#include "base/boost_log.h"
#include "base/lifetime.h"
#include "model/node_id_util.h"
#include "scada/services.h"

#include <boost/signals2/connection.hpp>

#include <cstdint>
#include <map>
#include <memory>
#include <string_view>

template <class T>
class BasicCommandRegistry;

class ConnectionManager;
class ControllerRegistry;
class MultiNodeEventProvider;
class DialogService;
class EventFetcher;
class LocalEvents;
class NodeEventProvider;
class Profile;
class UiCommandRegistry;
struct SelectionCommandContext;
struct GlobalCommandContext;
struct WindowInfo;

struct EventModuleContext {
  AnyExecutor executor_;
  std::shared_ptr<BoostLogger> logger_;
  Profile& profile_;
  scada::services services_;
  ControllerRegistry& controller_registry_;
  BasicCommandRegistry<GlobalCommandContext>& global_commands_;
  BasicCommandRegistry<SelectionCommandContext>& selection_commands_;
  UiCommandRegistry& ui_command_registry_;
  // The Client's own messages. Owned by the application, not by this module:
  // the module is rebuilt at every sign-in, and an unacknowledged Client
  // message must reach the next operator (backlog 1072).
  LocalEvents& local_events_;
  // The servers besides the primary, whose alarms join the list as each one
  // signs in (docs/product/qt-client-multi-server.md, phase 5). Null: the
  // primary's alarms only.
  ConnectionManager* connection_manager_ = nullptr;
};

class EventModule : private EventModuleContext {
 public:
  explicit EventModule(EventModuleContext&& context);
  ~EventModule();

  NodeEventProvider& node_event_provider();
  EventFetcher& event_fetcher() SCADA_LIFETIME_BOUND { return *event_fetcher_; }
  LocalEvents& local_events() SCADA_LIFETIME_BOUND { return local_events_; }

 private:
  void AddOpenCommand(unsigned command_id,
                      const WindowInfo& window_info,
                      const std::string_view& mode = {});

  // Whether the server has unacknowledged events and this account may
  // acknowledge them.
  bool HasAcknowledgeableServerEvents();

  // The global «Квитировать все»: asks the operator, naming how many events
  // it will acknowledge system-wide, and acknowledges them only on Yes.
  Awaitable<void> ConfirmAndAcknowledgeAll(DialogService& dialog_service);

  // Builds one server's fetcher, its event ids XORed with `event_id_tag`;
  // `uri_for_index` is EventFetcherContext::namespace_uri_for_index_.
  std::shared_ptr<EventFetcher> BuildFetcher(
      scada::services services,
      std::uint64_t event_id_tag,
      scada::NamespaceUriForIndex uri_for_index);

  // Adds the fetcher of every connection that has become ready, and removes
  // that of every connection the manager no longer holds.
  void SyncOtherServers();

  std::shared_ptr<EventFetcher> event_fetcher_;
  // Every server's alarms as one list; the primary's is key 0.
  std::shared_ptr<MultiNodeEventProvider> events_;
  std::map<std::uint32_t, std::shared_ptr<EventFetcher>> other_fetchers_;
  boost::signals2::scoped_connection connections_changed_;
};
