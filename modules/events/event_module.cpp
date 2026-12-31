#include "events/event_module.h"

#include <algorithm>
#include <optional>
#include <span>

#include "aui/dialog_service.h"
#include "aui/translation.h"
#include "base/any_executor.h"
#include "base/awaitable.h"
#include "base/u16format.h"
#include "base/value_util.h"
#include "controller/command_registry.h"
#include "controller/command_ui_registry.h"
#include "controller/controller_registry.h"
#include "controller/selection_model.h"
#include "core/global_command_context.h"
#include "core/selection_command_context.h"
#include "events/acknowledge_permission.h"
#include "events/event_fetcher.h"
#include "events/event_fetcher_builder.h"
#include "events/event_view.h"
#include "events/local_event_util.h"
#include "events/local_events.h"
#include "events/multi_node_event_provider.h"
#include "events/node_event_provider.h"
#include "main_window/main_window_interface.h"
#include "main_window/opened_view/opened_view_interface.h"
#include "profile/profile.h"
#include "services/connection_manager.h"

namespace {

constexpr WindowInfo kEventWindowInfo = {
    .command_id = ID_EVENT_VIEW,
    .name = "Event",
    .title = u"Events",
    .flags = WIN_SING | WIN_DOCKB | WIN_CAN_PRINT,
    .size = {800, 200}};

constexpr WindowInfo kEventJournalWindowInfo = {
    .command_id = ID_EVENT_JOURNAL_VIEW,
    .name = "EventJournal",
    .title = u"Event Journal",
    .flags = WIN_INS | WIN_CAN_PRINT};

// The audit trail: the same journal, scoped to the AuditEventType subtree.
// Admin-gated, because it records who administered accounts and roles — the
// server restricts that surface to administrators, and the trail of it belongs
// behind the same gate.
constexpr WindowInfo kAuditLogWindowInfo = {
    .command_id = ID_AUDIT_LOG_VIEW,
    .name = "AuditLog",
    .title = u"Audit log",
    .flags = WIN_INS | WIN_CAN_PRINT | WIN_REQUIRES_ADMIN};

Awaitable<void> OpenWindowDefinition(
    std::string_view mode,
    MainWindowRef main_window,
    Awaitable<WindowDefinition> window_def_awaitable) {
  auto window_def = co_await std::move(window_def_awaitable);
  if (!mode.empty()) {
    window_def.AddItem("mode", mode);
  }
  if (MainWindowInterface* window = main_window.get())
    co_await window->OpenView(window_def);
  co_return;
}

}  // namespace

EventModule::EventModule(EventModuleContext&& context)
    : EventModuleContext(std::move(context)) {
  event_fetcher_ = BuildFetcher(services_, /*event_id_tag=*/0,
                                profile_.namespace_uri_for_index());
  events_ = std::make_shared<MultiNodeEventProvider>();
  if (event_fetcher_)
    events_->AddProvider(0, event_fetcher_);
  if (connection_manager_) {
    connections_changed_ = connection_manager_->SubscribeStateChanged(
        [this] { SyncOtherServers(); });
    SyncOtherServers();
  }

  // Profiles written before ADR 0005 phase 1 stored the 0-100 severity
  // scale; the severityScale marker (written below) distinguishes them.
  // Rescale so a saved filter keeps its meaning instead of silently
  // loosening on the 1-1000 scale.
  //
  // Only a threshold the profile actually STORED may be rescaled. An absent
  // severityMin is not an old-scale 1 — it means the user never chose a
  // threshold, so the default applies unchanged on whichever scale it is
  // read as. Rescaling the default instead turned "show everything" into
  // "hide everything below severity 10", which silently swallowed the
  // severity-1 device-watch stream (kSeverityMin; the IEC-104 frame events
  // are raised at it) while leaving alarms visible — the migration tightened
  // a filter that had never been set, the opposite of its purpose.
  unsigned severity_min = static_cast<unsigned>(scada::kSeverityMin);
  if (const std::optional<int> stored =
          GetKey<int>(profile_.data(), "severityMin")) {
    // Clamp before scaling so a corrupt or hand-edited profile cannot
    // overflow the multiply.
    int value = std::clamp(*stored, 0, static_cast<int>(scada::kSeverityMax));
    if (GetInt(profile_.data(), "severityScale", 100) != 1000) {
      value *= 10;
    }
    severity_min = static_cast<unsigned>(
        std::clamp(value, static_cast<int>(scada::kSeverityMin),
                   static_cast<int>(scada::kSeverityMax)));
  }
  // **The panel's, never the fetcher's.** It used to be applied to the
  // fetcher, which is the one event stream behind the counter, the tiles,
  // escalation, flashing and the global «Квитировать все» -- so an event
  // below the panel's threshold reached none of them, and an operator who
  // narrowed the panel stopped hearing everything under it (backlog 889).
  profile_.event_panel_severity_min = severity_min;

  controller_registry_.AddControllerFactory(
      kEventWindowInfo,
      [&local_events = local_events_](const ControllerContext& context) {
        return std::make_unique<EventView>(context, local_events,
                                           /*is_panel=*/true);
      });

  controller_registry_.AddControllerFactory(
      kEventJournalWindowInfo,
      [&local_events = local_events_](const ControllerContext& context) {
        return std::make_unique<EventView>(context, local_events,
                                           /*is_panel=*/false);
      });

  // Same view, scoped to the audit trail.
  controller_registry_.AddControllerFactory(
      kAuditLogWindowInfo,
      [&local_events = local_events_](const ControllerContext& context) {
        return std::make_unique<EventView>(context, local_events,
                                           /*is_panel=*/false,
                                           /*audit_only=*/true);
      });

  profile_.RegisterSerializer([this](boost::json::value& data) {
    SetKey(data, "severityMin",
           static_cast<int>(profile_.event_panel_severity_min));
    SetKey(data, "severityScale", 1000);
  });

  global_commands_.AddCommand(
      BasicCommand<GlobalCommandContext>{ID_OPEN_EVENTS}.set_execute_handler(
          [executor = executor_](const GlobalCommandContext& context) {
            CoSpawn(executor,
                    [main_window =
                         context.main_window.GetRef()]() -> Awaitable<void> {
                      WindowDefinition window_def{kEventJournalWindowInfo};
                      window_def.AddItem("mode", "Current");
                      if (MainWindowInterface* window = main_window.get())
                        co_await window->OpenView(window_def);
                    });
          }));
  AddOpenCommand(ID_OPEN_EVENTS, kEventJournalWindowInfo, "Current");
  AddOpenCommand(ID_HISTORICAL_EVENTS, kEventJournalWindowInfo);
  global_commands_.AddCommand(BasicCommand<GlobalCommandContext>{
      .command_id = ID_ACKNOWLEDGE_ALL,
      // Asks first: this acknowledges every alarm on the whole system, for
      // every workstation, and it is reachable from the main menu and the
      // command palette, far from any event list (backlog 933). The journal's
      // own «Квитировать все», which acknowledges only what it shows (backlog
      // 869), is a separate command; it asks too once more than one event is
      // shown (backlog 1119, EventView::AcknowledgeShown).
      .execute_handler =
          [this](const GlobalCommandContext& context) {
            CoSpawn(executor_,
                    [this, &dialog_service = context.dialog_service] {
                      return ConfirmAndAcknowledgeAll(dialog_service);
                    });
          },
      .enabled_handler =
          [this](const GlobalCommandContext&) {
            return HasAcknowledgeableServerEvents() ||
                   !local_events_.events().empty();
          },
      .disabled_reason_handler =
          [this](const GlobalCommandContext&) {
            // Server events are waiting, but this account may not
            // acknowledge them (backlog 1070).
            if (CountUnackedEvents(node_event_provider()) != 0)
              return AcknowledgeNotPermittedReason();
            return Translate("Nothing is waiting to be acknowledged");
          }});
  selection_commands_.AddCommand(BasicCommand<SelectionCommandContext>{
      .command_id = ID_ACKNOWLEDGE_CURRENT,
      .execute_handler =
          [this](const SelectionCommandContext& context) {
            node_event_provider().AcknowledgeItemEvents(
                context.selection.node().node_id());
          },
      .enabled_handler =
          [this](const SelectionCommandContext& context) {
            return context.selection.timed_data().alerting() &&
                   CanAcknowledgeEvents(*services_.session_service);
          },
      .available_handler =
          [](const SelectionCommandContext& context) {
            return context.selection.timed_data().connected();
          },
      .disabled_reason_handler =
          [](const SelectionCommandContext& context) {
            // The object has events waiting, but this account may not
            // acknowledge them (backlog 1070). Otherwise the greyed entry
            // needs no explanation: there is nothing to acknowledge.
            return context.selection.timed_data().alerting()
                       ? AcknowledgeNotPermittedReason()
                       : std::u16string{};
          }});

  ui_command_registry_.AddAction(Action{.command_id_ = ID_HISTORICAL_EVENTS,
                                        .category_ = CATEGORY_OPEN,
                                        .title_ = Translate("Events"),
                                        .image_id_ = IDB_OPEN_EVENTS,
                                        .flags_ = Action::ALWAYS_VISIBLE});
  ui_command_registry_.AddAction(Action{.command_id_ = ID_ACKNOWLEDGE_CURRENT,
                                        .category_ = CATEGORY_ITEM,
                                        .title_ = Translate("Acknowledge")});
  // Kept out of the generic context menu (every view's right-click and the
  // main menu's Item submenu), where it would sit beside an object's own
  // «Квитирование», one misclick from acknowledging every alarm on the system
  // (backlog 933). It does not reach that menu today only because nothing
  // registers a Global handler with the CommandManager, so the flag says so
  // explicitly rather than relying on that. The event views list their own,
  // scoped «Квитировать все»; the global one goes in the main menu's More,
  // and the command palette lists it too.
  ui_command_registry_.AddAction(
      Action{.command_id_ = ID_ACKNOWLEDGE_ALL,
             .category_ = CATEGORY_VIEW,
             .title_ = Translate("Acknowledge All"),
             .image_id_ = IDB_ACKNOWLEDGE_ALL},
      // A group of its own near the end of More, away from the checkable
      // view toggles at the top, where one slip of the pointer would land on
      // it while showing or hiding a pane.
      CommandPlacements{
          .main_menu = {MenuContribution{.menu_id = MainMenuId::More,
                                         .order = 800,
                                         .separator_before = true}},
          .context_menu = false});
  ui_command_registry_.AddAction(Action{.command_id_ = ID_SEVERITY_CUSTOM,
                                        .category_ = CATEGORY_VIEW,
                                        .title_ = Translate("Severity..."),
                                        .short_title_ = Translate("Severity")});
  ui_command_registry_.AddAction(Action{.command_id_ = ID_EVENT_VIEW,
                                        .category_ = CATEGORY_VIEW,
                                        .title_ = Translate("Event Panel"),
                                        .image_id_ = ID_EVENT_VIEW});
  // "Current events", not "Current": the source has to differ from the trend
  // legend's own `Current` column, because Translate() looks up by source with
  // no context to tell a period filter from a value column (task 418). The
  // persisted mode key is the separate, untranslated literal "Current" in
  // overview_page.cpp and event_view.cpp, and is deliberately not touched.
  ui_command_registry_.AddAction(Action{.command_id_ = ID_CURRENT_EVENTS,
                                        .category_ = CATEGORY_PERIOD,
                                        .title_ = Translate("Current events"),
                                        .flags_ = Action::CHECKABLE});

  ui_command_registry_.AddMenuItem({.menu_id = MainMenuId::More,
                                    .order = 110,
                                    .command_id = ID_EVENT_VIEW,
                                    .title = Translate("Events"),
                                    .checkable = true});
  ui_command_registry_.AddMenuItem({.menu_id = MainMenuId::More,
                                    .order = 160,
                                    .command_id = ID_EVENT_JOURNAL_VIEW,
                                    .title = Translate("Event Journal"),
                                    .checkable = true});
}

EventModule::~EventModule() {}

std::shared_ptr<EventFetcher> EventModule::BuildFetcher(
    scada::services services,
    std::uint64_t event_id_tag,
    scada::NamespaceUriForIndex uri_for_index) {
  return EventFetcherBuilder{
      .executor_ = executor_,
      .logger_ = logger_,
      .services_ = std::move(services),
      // A refusal (e.g. no Call permission) would otherwise leave the
      // event unacknowledged with nothing said (backlog 848).
      .ack_failed_handler_ =
          [&local_events = local_events_, &profile = profile_](
              std::span<const scada::EventId> event_ids,
              const scada::Status& status) {
            std::u16string title = Translate("Event acknowledgement");
            if (event_ids.size() > 1)
              title = u16format(L"{} ({})", title, event_ids.size());
            ReportRequestResult(title, status, local_events, profile);
          },
      .event_id_tag_ = event_id_tag,
      .namespace_uri_for_index_ = std::move(uri_for_index)}
      .Build();
}

void EventModule::SyncOtherServers() {
  std::map<std::uint32_t, bool> held;
  for (const ConnectionManager::State& state : connection_manager_->states()) {
    held[state.id] = true;
    if (!state.ready || other_fetchers_.contains(state.id))
      continue;
    // The connection id in the top byte keeps two servers' event ids apart
    // (EventFetcherContext::event_id_tag_).
    std::shared_ptr<EventFetcher> fetcher = BuildFetcher(
        connection_manager_->ServicesOf(state.id),
        static_cast<std::uint64_t>(state.id) << 56,
        [manager = connection_manager_](scada::NamespaceIndex index) {
          return manager->NamespaceUriOf(index);
        });
    if (!fetcher)
      continue;
    other_fetchers_.emplace(state.id, fetcher);
    events_->AddProvider(state.id, std::move(fetcher));
  }
  for (auto it = other_fetchers_.begin(); it != other_fetchers_.end();) {
    if (held.contains(it->first)) {
      ++it;
      continue;
    }
    events_->RemoveProvider(it->first);
    it = other_fetchers_.erase(it);
  }
}

bool EventModule::HasAcknowledgeableServerEvents() {
  // An acknowledged alarm still standing is current but has nothing left to
  // acknowledge (backlog 1117).
  return CountUnackedEvents(node_event_provider()) != 0 &&
         CanAcknowledgeEvents(*services_.session_service);
}

Awaitable<void> EventModule::ConfirmAndAcknowledgeAll(
    DialogService& dialog_service) {
  // The server's events count only when this account may acknowledge them;
  // the Client's own local events always do (backlog 1070).
  const bool server_events = HasAcknowledgeableServerEvents();
  const size_t count =
      (server_events ? CountUnackedEvents(node_event_provider()) : 0) +
      local_events_.events().size();
  if (count == 0)
    co_return;

  const MessageBoxResult answer = co_await dialog_service.RunMessageBox(
      u16format(Translate("Acknowledge all {} unacknowledged events? Every "
                          "alarm on the whole system is acknowledged, for "
                          "every workstation."),
                count),
      Translate("Acknowledge All"), MessageBoxMode::QuestionYesNoDefaultNo);
  if (answer != MessageBoxResult::Yes)
    co_return;

  if (server_events)
    node_event_provider().AcknowledgeAllEvents();
  local_events_.AcknowledgeAll();
}

NodeEventProvider& EventModule::node_event_provider() {
  return *events_;
}

void EventModule::AddOpenCommand(unsigned command_id,
                                 const WindowInfo& window_info,
                                 const std::string_view& mode) {
  selection_commands_.AddCommand(
      {.command_id = command_id,
       .execute_handler =
           [&window_info, mode,
            executor = executor_](const SelectionCommandContext& context) {
             auto window_def =
                 context.opened_view.GetOpenWindowDefinition(&window_info);
             CoSpawn(executor, [mode,
                                main_window = context.main_window.GetRef(),
                                window_def = std::move(window_def)]() mutable {
               return OpenWindowDefinition(mode, main_window,
                                           std::move(window_def));
             });
           },
       .available_handler =
           [](const SelectionCommandContext& context) {
             return !context.selection.empty();
           }});
}
