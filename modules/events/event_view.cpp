#include "events/event_view.h"

#include "aui/dialog_service.h"
#include "aui/models/table_column.h"
#include "aui/prompt_dialog.h"
#include "aui/resource_error.h"
#include "aui/show_message_box.h"
#include "aui/table.h"
#include "aui/translation.h"
#include "base/awaitable.h"
#include "base/excel.h"
#include "base/format.h"
#include "base/u16format.h"
#include "base/utf_convert.h"
#include "controller/controller_delegate.h"
#include "controller/selection_model.h"
#include "events/acknowledge_permission.h"
#include "events/current_event_model.h"
#include "events/event_table_model.h"
#include "events/historical_event_model.h"
#include "events/local_event_model.h"
#include "model/node_id_util.h"
#include "modules/time_range/time_range_dialog.h"
#include "node_service/node_service.h"
#include "profile/profile.h"
#include "profile/window_definition_util.h"
#include "resources/common_resources.h"
#include "ui/common/client_utils.h"

#include <algorithm>

#if defined(UI_QT)
#include "aui/severity_colors.h"
#include "events/qt/alarm_footer.h"
#include "events/qt/area_sidebar.h"
#include "events/qt/event_filter_bar.h"
#include "events/qt/event_statistics_dialog.h"
#include <QComboBox>
#include <QHeaderView>
#include <QSignalBlocker>

#include <QDialog>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QWidget>
#endif

namespace {

// Message-box title. A function, not a constant: Translate() reads the
// installed catalog and so needs a running QApplication.
std::u16string FilterTitle() {
  return Translate("Filter");
}

struct EventTableModelHolder {
  EventTableModelHolder(const ControllerContext& context,
                        LocalEvents& local_events,
                        bool is_panel)
      : current_event_model{context.node_event_provider_},
        historical_event_model{context.executor_, context.history_service_},
        local_event_model{local_events},
        event_table_model{{.executor_ = context.executor_,
                           .node_service_ = context.node_service_,
                           .current_event_model_ = current_event_model,
                           .historical_event_model_ = historical_event_model,
                           .local_event_model_ = local_event_model,
                           .current_events_ = is_panel,
                           .can_acknowledge_server_events_ =
                               [&session_service = context.session_service_] {
                                 return CanAcknowledgeEvents(session_service);
                               }}} {}

  CurrentEventModel current_event_model;
  HistoricalEventModel historical_event_model;
  LocalEventModel local_event_model;
  EventTableModel event_table_model;
};

std::shared_ptr<EventTableModel> CreateEventTableModel(
    const ControllerContext& context,
    LocalEvents& local_events,
    bool is_panel) {
  auto holder =
      std::make_shared<EventTableModelHolder>(context, local_events, is_panel);
  return {holder, &holder->event_table_model};
}

// The table model's filter takes 0 for "all events"; the scale's floor,
// kSeverityMin, hides nothing either, so it is normalised to 0 for the menu's
// All/Custom check to read it as All.
scada::EventSeverity ToModelSeverityMin(scada::EventSeverity severity) {
  return severity <= scada::kSeverityMin ? static_cast<scada::EventSeverity>(0)
                                         : severity;
}

scada::EventSeverity ParseSeverity(std::u16string_view str) {
  unsigned severity = 0;
  if (!Parse(str, severity) || severity > scada::kSeverityMax) {
    throw ResourceError{u16format(Translate("Enter a number from {} to {}."),
                                  scada::kSeverityMin, scada::kSeverityMax)};
  }

  // TODO: Checked cast.
  return static_cast<scada::EventSeverity>(severity);
}

// How many columns a saved table layout (`Table::SaveState`) describes; zero
// when it describes none.
size_t SavedColumnCount(const boost::json::value& state) {
  const boost::json::object* object = state.if_object();
  if (!object)
    return 0;
  const boost::json::value* columns = object->if_contains("columns");
  if (!columns || !columns->is_array())
    return 0;
  return columns->as_array().size();
}

}  // namespace

// EventView

EventView::EventView(const ControllerContext& context,
                     LocalEvents& local_events,
                     bool is_panel,
                     bool audit_only)
    : ControllerContext{context},
      is_panel_{is_panel},
      audit_only_{audit_only},
      model_{CreateEventTableModel(context, local_events, is_panel)} {
  const scada::aui::TableColumn kEventViewColumns[] = {
      // Sized to its content: a fixed width elided the milliseconds off every
      // row, whatever the font (backlog 1126).
      {.id = EventColumnTime,
       .title = Translate("Time"),
       .width = 150,
       .alignment = scada::aui::TableColumn::LEFT,
       .data_type = scada::aui::TableColumn::DataType::DateTime,
       .size_to_content = true},
      // A path whose rows share their prefix: give up its middle and its root
      // before the signal's own name; the model's tooltip carries the whole
      // path (backlog 1126). The separator is GetFullDisplayName's
      // (common/node_service/node_util.cpp).
      {.id = EventColumnItem,
       .title = Translate("Item"),
       .width = 170,
       .alignment = scada::aui::TableColumn::LEFT,
       .path_separator = u" : "},
      // What happened, beside the signal it happened to: it was after
      // Severity, State and Value, so on an ordinary window it sat behind the
      // horizontal scrollbar while the columns before it repeated what the
      // row colour already said (UX audit 2026-11-25, item 1.2).
      {EventColumnMessage, Translate("Message"), 300,
       scada::aui::TableColumn::LEFT},
      // Wide enough for the named alarm band, which spells the severity out
      // instead of leaving colour as its only signal.
      {EventColumnSeverity, Translate("Severity"), 165,
       scada::aui::TableColumn::RIGHT},
      // The ISA-18.2 state in words, so acknowledged-but-standing and
      // cleared-unread rows never depend on colour alone (backlog 1117).
      {EventColumnState, Translate("State"), 210,
       scada::aui::TableColumn::LEFT},
      {EventColumnValue, Translate("Value"), 100,
       scada::aui::TableColumn::RIGHT,
       scada::aui::TableColumn::DataType::General,
       /*monospace=*/true},
      {EventColumnUser, Translate("User"), 100, scada::aui::TableColumn::LEFT},
      {EventColumnAckUser, Translate("Acknowledged By"), 100,
       scada::aui::TableColumn::LEFT},
      {EventColumnAckTime, Translate("Acknowledge Time"), 150,
       scada::aui::TableColumn::LEFT,
       scada::aui::TableColumn::DataType::DateTime},
  };

  // The Audit log reads an audit event as who did what to what, with what
  // result (backlog 1127). It has no item, value, severity, alarm state or
  // acknowledgement: the journal's columns for those described a process
  // event, and put the actor where the signal goes.
  const scada::aui::TableColumn kAuditLogColumns[] = {
      // Sized to its content, as the journal's is (backlog 1126).
      {.id = EventColumnTime,
       .title = Translate("Time"),
       .width = 150,
       .alignment = scada::aui::TableColumn::LEFT,
       .data_type = scada::aui::TableColumn::DataType::DateTime,
       .size_to_content = true},
      {EventColumnUser, Translate("Who"), 120, scada::aui::TableColumn::LEFT},
      {EventColumnAuditAction, Translate("Action"), 210,
       scada::aui::TableColumn::LEFT},
      {EventColumnAuditObject, Translate("Object"), 220,
       scada::aui::TableColumn::LEFT},
      {EventColumnAuditResult, Translate("Result"), 260,
       scada::aui::TableColumn::LEFT},
  };

  std::vector<scada::aui::TableColumn> columns;
  if (audit_only) {
    columns.assign(std::begin(kAuditLogColumns), std::end(kAuditLogColumns));
  } else {
    size_t count = std::size(kEventViewColumns);
    if (is_panel)
      count -= 2;
    columns.assign(kEventViewColumns, kEventViewColumns + count);
  }
  // The exports carry the journal's record columns; the leading pending-dot
  // marker added below is display chrome and stays out of them.
  export_columns_ = columns;
  // Leading pending marker: a severity-coloured dot on every unacknowledged row
  // (see EventColumnUnacked), first so the actionable rows read at a glance.
  // Not on the Audit log, where nothing is pending.
  if (!audit_only) {
    columns.insert(columns.begin(), {EventColumnUnacked, u"", 28,
                                     scada::aui::TableColumn::CENTER});
  }

  // cppcheck-suppress noCopyConstructor
  // cppcheck-suppress noOperatorEq
  table_ = new scada::aui::Table{model_, std::move(columns), true};

#if defined(UI_QT)
  // Newest-first on the Time column, which the leading dot column precedes.
  table_->sortByColumn(audit_only ? 0 : 1, Qt::DescendingOrder);
  // The header and three rows at least. Docked at the bottom, the pane was
  // squeezed to its title bar by a tall workspace (UX audit 2026-11-25, item
  // 5.4), hiding the newest alarm behind a pane that looked empty.
  constexpr int kMinimumVisibleRows = 3;
  table_->setMinimumHeight(table_->horizontalHeader()->sizeHint().height() +
                           kMinimumVisibleRows *
                               table_->verticalHeader()->defaultSectionSize() +
                           2 * table_->frameWidth());
#endif

  table_->SetContextMenuHandler([this](const scada::aui::Point& point) {
    // Show the event view's own AUI menu model (works on Windows and macOS)
    // rather than the Windows-only `IDR_EVENT_POPUP` resource menu.
    controller_delegate_.ShowPopupMenu(&event_menu_model_.model(), point, true);
  });

  table_->SetSelectionChangeHandler([this] { OnSelectionChanged(); });

  // A double-click opens the row — the Inspector comes forward on the event
  // the selection already published — and never acknowledges it.
  // Acknowledging is read-then-act (EEMUA 191; docs/client/ux/principles.md
  // §3), and a double-click is the gesture that opens everywhere else in the
  // workbench, so an operator meaning to look must not clear the alarm
  // (backlog 1119, decided 2026-11-23). Acknowledge stays on the Inspector's
  // button, the context menu and the toolbar.
  table_->SetDoubleClickHandler([this] {
    if (!table_->GetSelectedRows().empty())
      controller_delegate_.RevealInspector();
  });

  table_->SetKeyPressHandler(
      [this](scada::aui::KeyCode key_code) { return OnKeyPressed(key_code); });

  selection_.multiple_handler = [this] { return GetSelectedNodeIds(); };

  command_registry_.AddCommand(
      Command{ID_ACKNOWLEDGE_CURRENT}
          .set_execute_handler([this] { AcknowledgeSelection(); })
          .set_enabled_handler([this] { return CanAcknowledgeSelection(); })
          .set_disabled_reason_handler([this] {
            if (table_->GetSelectedRows().empty())
              return Translate("Select an event to acknowledge");
            if (IsSelectionAcknowledgeForbidden())
              return AcknowledgeNotPermittedReason();
            return Translate("The selected events are already acknowledged");
          }));

  // The journal's «Квитировать все» (footer button and context menu)
  // acknowledges what the journal shows, after its zone, severity, object and
  // unacknowledged-only filters — never an alarm a filter hides (backlog 869,
  // decided 2026-10-04). More than one event asks first (backlog 1119); see
  // AcknowledgeShown(). The unscoped command stays registered globally in
  // EventModule for surfaces that show no filtered rows.
  command_registry_.AddCommand(
      Command{ID_ACKNOWLEDGE_ALL}
          .set_execute_handler([this] { AcknowledgeShown(); })
          .set_enabled_handler([this] { return model_->CanAcknowledgeShown(); })
          .set_disabled_reason_handler([this] {
            if (model_->IsAcknowledgeShownForbidden())
              return AcknowledgeNotPermittedReason();
            return Translate(
                "No event shown here is waiting to be acknowledged");
          }));

  command_registry_.AddCommand(
      Command{ID_UNACKNOWLEDGED_ONLY}
          .set_execute_handler([this] {
            model_->SetUnacknowledgedOnly(!model_->unacknowledged_only());
          })
          .set_checked_handler(
              [this] { return model_->unacknowledged_only(); }));

  command_registry_.AddCommand(
      Command{ID_SEVERITY_ALL}
          // Through SetSeverityMin, which also writes the panel's threshold
          // back to the profile (backlog 847).
          .set_execute_handler(
              [this] { SetSeverityMin(static_cast<scada::EventSeverity>(0)); })
          .set_checked_handler([this] { return !HasCustomSeverityMin(); }));

  command_registry_.AddCommand(
      Command{ID_SEVERITY_CUSTOM}
          .set_execute_handler([this] { SelectSeverity(); })
          .set_checked_handler([this] { return HasCustomSeverityMin(); }));
}

EventView::~EventView() {}

NodeIdSet EventView::GetContainedItems() const {
  return model_->filter_items();
}

void EventView::AcknowledgeSelection() {
  // The whole selection goes in one call: the model resolves every target
  // before acknowledging any of them, because acknowledging can remove rows or
  // regroup them and leave row indices stale mid-loop.
  model_->AcknowledgeRows(table_->GetSelectedRows());
}

void EventView::AcknowledgeShown() {
  std::vector<EventTableModel::AcknowledgeTarget> targets =
      model_->GetShownAcknowledgeTargets();
  if (targets.size() <= 1) {
    model_->AcknowledgeTargets(targets);
    return;
  }
  // The model is shared, not borrowed: the view may close while the question
  // is open, and the answer must then still reach nothing that is gone.
  CoSpawn(executor_,
          [model = model_, &dialog_service = dialog_service_,
           targets = std::move(targets)]() -> Awaitable<void> {
            return ConfirmAndAcknowledgeShown(dialog_service, model, targets);
          });
}

// static
Awaitable<void> EventView::ConfirmAndAcknowledgeShown(
    DialogService& dialog_service,
    std::shared_ptr<EventTableModel> model,
    std::vector<EventTableModel::AcknowledgeTarget> targets) {
  // Default No: Return must not clear a screen of alarms the operator has not
  // read (docs/client/ux/dialogs.md §4, backlog 1119). The count is the one
  // acknowledged: an event arriving while the question is open is not in
  // `targets` and stays unacknowledged.
  const MessageBoxResult answer = co_await dialog_service.RunMessageBox(
      u16format(Translate("Acknowledge the {} events shown in this journal? "
                          "Events hidden by its filters stay unacknowledged."),
                targets.size()),
      Translate("Acknowledge All"), MessageBoxMode::QuestionYesNoDefaultNo);
  if (answer != MessageBoxResult::Yes)
    co_return;
  model->AcknowledgeTargets(targets);
}

void EventView::OnSelectionChanged() {
  auto rows = table_->GetSelectedRows();
  if (rows.empty())
    selection_.Clear();
  else if (rows.size() >= 2)
    selection_.SelectMultiple();
  else {
    // Publish the event itself, with its source as the node selection —
    // node-scoped commands stay enabled and event-shaped surfaces (the
    // Inspector's alarm card) read the alarm.
    const scada::Event& event = model_->event_at(rows.front());
    selection_.SelectEvent(event, node_service_.GetNode(event.source_node_id));
  }
}

bool EventView::CanAcknowledgeSelection() const {
  auto rows = table_->GetSelectedRows();
  // Pending, not merely unacknowledged: a history row is never acknowledgeable
  // here, so offering it promised an action that silently did nothing
  // (backlog 889). And one the user may acknowledge: a server event from an
  // account without the right would only be refused (backlog 1070).
  for (auto i = rows.begin(); i != rows.end(); ++i) {
    if (model_->IsRowAcknowledgeable(*i))
      return true;
  }
  return false;
}

bool EventView::IsSelectionAcknowledgeForbidden() const {
  if (CanAcknowledgeSelection())
    return false;
  auto rows = table_->GetSelectedRows();
  return std::ranges::any_of(
      rows, [this](int row) { return model_->IsRowPending(row); });
}

std::unique_ptr<UiView> EventView::Init(const WindowDefinition& definition) {
  // Connected before Update(), which starts the historical request.
  working_connection_ = model_->on_working_changed.connect(
      [this] { controller_delegate_.SetWorking(model_->working()); });
  controller_delegate_.SetWorking(model_->working());
  refiltered_connection_ = model_->on_refiltered.connect(
      [this] { controller_delegate_.OnShowsCurrentAlarmsChanged(); });

  model_->LockUpdate();
  model_->Update();

  for (auto& window_item : definition.items) {
    if (window_item.name_is("Item")) {
      auto path = window_item.GetString("path");
      auto item_id = NodeIdFromScadaString(path);
      if (!item_id.is_null())
        model_->AddFilteredItem(item_id);
    }
  }

  if (!is_panel_) {
    // "Current" mode (the Overview page's alarm table, ID_OPEN_EVENTS): the
    // journal opens scoped to actionable events — the unacknowledged-only
    // filter pre-set rather than a separate surface, so the operator can
    // widen the scope from the filter bar. Previously this item was written
    // by every "current events" open path but consumed by nothing.
    if (const WindowItem* mode = definition.FindItem("mode");
        mode && mode->attributes.is_string() &&
        mode->attributes.as_string() == "Current") {
      model_->SetUnacknowledgedOnly(true);
    }
    // The Audit log is this journal scoped to the AuditEventType subtree.
    // Deliberately NOT also unacknowledged-only: an audit trail records what
    // happened, and acknowledgement has no meaning for it.
    if (audit_only_) {
      model_->SetAuditOnly(true);
    }
    if (auto time_range = RestoreTimeRange(definition))
      model_->SetTimeRange(*time_range);
    if (const WindowItem* search = definition.FindItem("Search"))
      model_->SetTextFilter(search->GetString16("text"));
  }

  // The panel's threshold is a filter on its own rows, restored from the
  // profile; the fetcher behind every other alarm surface is never narrowed
  // by it (backlog 889).
  if (is_panel_) {
    model_->SetSeverityMin(ToModelSeverityMin(
        static_cast<scada::EventSeverity>(profile_.event_panel_severity_min)));
  }

  // The pane's «Все / Это окно» scope, saved with the page. A page that saved
  // none — every page before 2026-11-28 — lists every event.
  if (is_panel_) {
    if (const WindowItem* scope = definition.FindItem("Scope");
        scope && scope->GetString("value") == "view") {
      SetViewScoped(true);
    }
  }

  // The saved layout addresses columns by position. The Audit log's column set
  // changed with backlog 1127, so a layout saved over the old one, and the
  // journal's default (a different set), would scramble it.
  if (auto* state = definition.FindItem("State");
      state && (!audit_only_ || SavedColumnCount(state->attributes) ==
                                    std::size(export_columns_))) {
    table_->RestoreState(state->attributes);
  } else if (!is_panel_ && !audit_only_) {
    table_->RestoreState(profile_.event_journal.default_state);
  }

  model_->UnlockUpdate();

  if (!is_panel_)
    controller_delegate_.SetTitle(MakeTitle());

#if defined(UI_QT)
  // The journal filter bar: discoverable chrome for the filters, complementing
  // the right-click context menu (which is cross-platform via
  // `event_menu_model_`). Only on the full journal, not the docked panel.
  if (!is_panel_) {
    auto* container = new QWidget;
    auto* layout = new QVBoxLayout{container};
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    // The area currently applied through the sidebar, so switching areas only
    // touches that scope and leaves other filter items intact.
    auto applied_area = std::make_shared<std::optional<scada::NodeId>>();
    auto apply_area = [this,
                       applied_area](const std::optional<scada::NodeId>& area) {
      if (*applied_area == area)
        return;
      if (*applied_area)
        model_->RemoveFilteredItem(**applied_area);
      if (area)
        model_->AddFilteredItem(*area);
      *applied_area = area;
      controller_delegate_.SetTitle(MakeTitle());
    };
    // The area choice, a filter like the others in the bar: every top-level
    // area with its unacknowledged count. Not on the Audit log: an audit entry
    // is about an account or a role, not a plant area, and the per-area
    // pending counts are counts of alarms (backlog 1127).
    QComboBox* area_filter =
        audit_only_
            ? nullptr
            : MakeEventAreaFilter(EventAreaSidebarContext{
                  .executor = executor_,
                  .model = *model_,
                  .browse_areas =
                      [this] { return BrowseEventAreas(node_service_); },
                  .counts =
                      [this](std::span<const scada::NodeId> areas) {
                        return model_->CountUnacknowledgedByArea(areas);
                      },
                  .on_area = apply_area});
    layout->addWidget(MakeEventFilterBar(EventFilterBarContext{
        .executor = executor_,
        .node_service = node_service_,
        // The audit log hides the unacknowledged-only toggle for the same
        // reason it hides the footer: acknowledgement has no meaning here.
        .show_unacknowledged_only = !audit_only_,
        .unacknowledged_only = model_->unacknowledged_only(),
        .severity_min = model_->severity_min(),
        .severity_max = scada::kSeverityMax,
        .time_range = model_->time_range(),
        .text_filter = model_->text_filter(),
        .on_unacknowledged_only =
            [this](bool value) { model_->SetUnacknowledgedOnly(value); },
        .on_severity_min =
            [this](unsigned severity) {
              SetSeverityMin(static_cast<scada::EventSeverity>(severity));
            },
        .on_time_range =
            [this](const scada::RelativeTimeRange& time_range) {
              SetTimeRange(time_range);
            },
        .on_text_filter =
            [this](const std::u16string& text) {
              model_->SetTextFilter(text);
              controller_delegate_.SetTitle(MakeTitle());
            },
        // Not on the Audit log: its rows are calls on accounts and roles, and
        // a count per alarm band would band them as the journal refuses to.
        .on_statistics =
            audit_only_ ? std::function<void()>{} : [this, container] {
              MakeEventStatisticsDialog(events::ComputeEventStatistics(
                                            model_->GetStatisticsSamples()),
                                        MakeTitle(), container)
                  ->show();
            },
        .area_filter = area_filter,
    }));
    layout->addWidget(table_->CreateParentIfNecessary(), 1);
    // Alarm footer: the displayed backlog summary plus Acknowledge-all, so
    // the journal's actionable state and the action on it sit together.
    //
    // Omitted on the audit log. An audit entry records that something
    // happened; there is nothing to acknowledge, and offering the action —
    // or an unacknowledged backlog count over a trail that has none — would
    // describe the surface as something it is not.
    if (!audit_only_) {
      layout->addWidget(MakeAlarmFooter(AlarmFooterContext{
          .model = *model_,
          .summary = [this] { return model_->GetAlarmSummary(); },
          .acknowledge_all = [this]() -> CommandHandler* {
            return command_registry_.GetCommandHandler(ID_ACKNOWLEDGE_ALL);
          }}));
    }
    return std::unique_ptr<UiView>{container};
  }

  // The Events pane: the scope choice above the rows. «Все события» (all
  // events) is what the pane always listed; «События этого окна» (this
  // view's events) narrows it to the objects of the active view. The status
  // strip's alarm cluster keeps counting every event whatever the pane shows,
  // so a scope never hides an alarm's count.
  if (is_panel_) {
    auto* container = new QWidget;
    auto* layout = new QVBoxLayout{container};
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    auto* bar = new QWidget;
    bar->setObjectName(QStringLiteral("eventPanelScopeBar"));
    auto* bar_layout = new QHBoxLayout{bar};
    bar_layout->setContentsMargins(6, 2, 6, 2);
    bar_layout->setSpacing(2);
    // A drop-down rather than two toggle buttons: under the native macOS style
    // a checked tool button looks almost like an unchecked one, and which
    // scope is on must never be guessed at.
    auto* scope = new QComboBox;
    scope->setObjectName(QStringLiteral("eventPanelScope"));
    scope->addItem(QString::fromStdU16String(Translate("All events")));
    scope->addItem(QString::fromStdU16String(Translate("This view's events")));
    scope->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    bar_layout->addWidget(scope);
    bar_layout->addStretch(1);
    const auto sync = [scope, this] {
      const QSignalBlocker blocker{scope};
      scope->setCurrentIndex(view_scoped_ ? 1 : 0);
    };
    sync();
    scope_changed_handler_ = sync;
    QObject::connect(scope, &QComboBox::currentIndexChanged, bar,
                     [this](int index) { SetViewScoped(index == 1); });
    layout->addWidget(bar);
    layout->addWidget(table_->CreateParentIfNecessary(), 1);
    return std::unique_ptr<UiView>{container};
  }
#endif

  return std::unique_ptr<UiView>{table_->CreateParentIfNecessary()};
}

void EventView::SetViewScoped(bool scoped) {
  if (view_scoped_ == scoped) {
    if (scope_changed_handler_)
      scope_changed_handler_();
    return;
  }
  view_scoped_ = scoped;
  if (scoped) {
    contents_connection_ = controller_delegate_.SubscribeContentsChanged(
        [this](const NodeIdSet&) { UpdateViewScope(); });
    contained_item_connection_ =
        controller_delegate_.SubscribeContainedItemChanged(
            [this](const scada::NodeId&, bool) { UpdateViewScope(); });
    UpdateViewScope();
  } else {
    contents_connection_.disconnect();
    contained_item_connection_.disconnect();
    model_->SetScope(std::nullopt);
  }
  // The pane's title says which scope it is in, so a narrowed list never
  // reads as the whole picture.
  controller_delegate_.SetTitle(scoped ? Translate("Events: this view")
                                       : Translate("Events"));
  if (scope_changed_handler_)
    scope_changed_handler_();
}

void EventView::UpdateViewScope() {
  ContentsModel* contents = controller_delegate_.GetActiveContentsModel();
  model_->SetScope(contents ? contents->GetContainedItems() : NodeIdSet{});
}

bool EventView::OnKeyPressed(scada::aui::KeyCode key_code) {
  switch (key_code) {
    case scada::aui::KeyCode::Escape:
      model_->CancelRequest();
      return true;

    default:
      return false;
  }
}

std::u16string EventView::MakeTitle() const {
  return model_->MakeTitle();
}

bool EventView::ShowsCurrentAlarms() const {
  return !is_panel_ && !audit_only_ && model_->unacknowledged_only() &&
         !HasCustomSeverityMin() && model_->text_filter().empty() &&
         model_->filter_items().empty();
}

void EventView::Save(WindowDefinition& definition) {
  definition.AddItem("State").attributes = table_->SaveState();

  // The mode the journal is in now, which Init reads. Without it a journal of
  // the current alarms reopened with its page as one of all events.
  if (!is_panel_ && model_->unacknowledged_only())
    definition.AddItem("mode").Set(std::string{"Current"});

  if (!is_panel_)
    SaveTimeRange(definition, model_->time_range());

  if (!is_panel_ && !model_->text_filter().empty())
    definition.AddItem("Search").SetString("text", model_->text_filter());

  if (is_panel_ && view_scoped_)
    definition.AddItem("Scope").SetString("value", "view");

  for (auto& item : model_->filter_items()) {
    WindowItem& window_item = definition.AddItem("Item");
    window_item.SetString("path", NodeIdToScadaString(item));
  }

  if (!is_panel_)
    profile_.event_journal.default_state = table_->SaveState();
}

void EventView::ExportToExcel() {
  // Expanded for the same reason as GetExportData() above.
  int rows = expanded_model_.GetRowCount();
  if (!rows) {
    ShowMessageBox(executor_, dialog_service_, Translate("No data to export."),
                   Translate("Export"), MessageBoxMode::Info);
    return;
  }

  try {
    ExcelSheetModel sheet{rows + 1, EventColumnCount};

    // The record columns only — no display-only pending-dot column.
    const auto& columns = export_columns_;

    for (size_t i = 0; i < columns.size(); ++i)
      sheet.SetData(1, i + 1, UtfConvert<wchar_t>(columns[i].title));

    for (int row = 0; row < expanded_model_.GetRowCount(); ++row) {
      for (size_t col = 0; col < columns.size(); ++col) {
        auto text = expanded_model_.GetCellText(row, columns[col].id);
        sheet.SetData(2 + row, col + 1, UtfConvert<wchar_t>(text));
      }
    }

    Excel excel;
    excel.NewWorkbook();
    excel.NewSheet(sheet);
    excel.SetVisible();

  } catch (HRESULT /*err*/) {
    ShowMessageBox(executor_, dialog_service_, Translate("Export error."),
                   Translate("Export"), MessageBoxMode::Error);
  }
}

void EventView::AddContainedItem(const scada::NodeId& node_id, unsigned flags) {
  if (is_panel_)
    return;

  if (model_->AddFilteredItem(node_id))
    NotifyContainedItemChanged(node_id, true);
}

void EventView::RemoveContainedItem(const scada::NodeId& node_id) {
  if (is_panel_)
    return;

  if (model_->RemoveFilteredItem(node_id))
    NotifyContainedItemChanged(node_id, false);
}

scada::RelativeTimeRange EventView::GetTimeRange() const {
  return model_->time_range();
}

scada::TimeRange EventView::GetShownTimeRange(scada::Time now) const {
  return model_->GetShownTimeRange(now);
}

CommandHandler* EventView::GetCommandHandler(unsigned command_id) {
  return command_registry_.GetCommandHandler(command_id);
}

void EventView::SetTimeRange(const scada::RelativeTimeRange& time_range) {
  model_->SetTimeRange(time_range);
  controller_delegate_.SetTitle(MakeTitle());
}

void EventView::SelectSeverity() {
  CoSpawn(executor_, cancelation_, [this]() -> Awaitable<void> {
    co_await SelectSeverityAsync();
    co_return;
  });
}

Awaitable<void> EventView::SelectSeverityAsync() {
  const CancelationRef alive = cancelation_.ref();
  unsigned initial_severity = model_->severity_min();
  auto prompt = Translate("Minimum severity threshold (0 = all events):");

  // Wait for the prompt dialog. A user cancel surfaces as a rejection here,
  // matching the old ignored asynchronous result.
  auto text = co_await RunPromptDialog(dialog_service_, prompt,
                                       /*title=*/FilterTitle(),
                                       WideFormat(initial_severity));
  // The view can be closed under the dialog.
  if (alive.canceled())
    co_return;

  // Parse + apply. Preserve the original behavior where a bad value
  // pops up an error message box via `ShowResourceError` and then
  // rejects the coroutine with the same exception.
  // MSVC rejects `co_await` inside a `catch` block, so the exception is
  // captured here and awaited after the `try` has unwound.
  std::exception_ptr parse_error;
  try {
    SetSeverityMin(ParseSeverity(text));
  } catch (...) {
    parse_error = std::current_exception();
  }
  if (parse_error) {
    co_await ShowResourceError<void>(dialog_service_, /*title=*/FilterTitle(),
                                     parse_error);
  }
  co_return;
}

bool EventView::HasCustomSeverityMin() const {
  return model_->severity_min() != 0;
}

void EventView::SetSeverityMin(scada::EventSeverity severity) {
  severity = ToModelSeverityMin(severity);
  model_->SetSeverityMin(severity);
  if (is_panel_) {
    // The panel has no title to mark; its threshold is saved instead, and the
    // status bar's «Важность: N» follows it. 0 means "all events" in the UI,
    // and the profile keeps the scale's floor, kSeverityMin (1), which matches
    // every event on the 1-1000 scale (0 is not a valid severity — OPC UA
    // Part 5 §6.4.2,
    // https://reference.opcfoundation.org/Core/Part5/v105/docs/6.4.2).
    profile_.event_panel_severity_min =
        severity == 0 ? scada::kSeverityMin : severity;
    profile_.NotifyChange();
  } else {
    controller_delegate_.SetTitle(MakeTitle());
  }
}

NodeIdSet EventView::GetSelectedNodeIds() const {
  NodeIdSet node_ids;
  for (auto row : table_->GetSelectedRows()) {
    const scada::Event& event = model_->event_at(row);
    if (!event.source_node_id.is_null())
      node_ids.insert(event.source_node_id);
  }
  return node_ids;
}

TimeModel* EventView::GetTimeModel() {
  return model_->current_events() ? nullptr : this;
}

ExportModel::ExportData EventView::GetExportData() {
  // Both forms: the rows as displayed, and the same events expanded out of
  // their flood groups. A flood group is a way of *displaying* a wall of
  // repeats, not of recording it, so the record-shaped consumers (spreadsheet,
  // printout) take the expanded form and the CSV dialog offers the choice.
  // `export_columns_` excludes the display-only pending-dot column.
  return TableExportData{*model_, export_columns_, /*row_range=*/std::nullopt,
                         &expanded_model_};
}
