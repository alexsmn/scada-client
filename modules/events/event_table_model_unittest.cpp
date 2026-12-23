#include "events/event_table_model.h"

#include "aui/translation.h"
#include "events/alarm_state.h"

#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "events/alarm_flood.h"
#include "events/audit_events.h"
#include "events/current_event_model.h"
#include "events/event_grouping.h"
#include "events/event_severity.h"
#include "events/expanded_event_model.h"
#include "events/historical_event_model.h"
#include "events/local_event_model.h"
#include "events/local_events.h"
#include "events/node_event_provider_mock.h"
#include "model/data_items_node_ids.h"
#include "model/namespaces.h"
#include "model/node_id_util.h"
#include "node_service/node_service_mock.h"
#include "node_service/static/static_node_service.h"
#include "scada/history_service_mock.h"
#include "scada/standard_node_ids.h"

#include "aui/test/recording_table_model_observer.h"
#include "base/utf_convert.h"

#include <chrono>
#include <gmock/gmock.h>
#include <iostream>
#include <set>
#include <span>

using namespace testing;

namespace {

struct TestNodeGenerator {
  scada::NodeId node_id(int index) const {
    return {static_cast<scada::NumericId>(index), scada::NamespaceIndexes::TIT};
  }

  scada::NodeId type_definition_id() const {
    return scada::data_items::id::AnalogItemType;
  }

  scada::LocalizedText display_name(int index) const {
    return UtfConvert<char16_t>(std::format("Event {}", index + 1));
  }

  const int count = 3;
};

NodeEventProvider::EventContainer GenerateEvents(const TestNodeGenerator& nodes,
                                                 int start,
                                                 int count) {
  NodeEventProvider::EventContainer events;
  for (int i = 0; i < count; ++i) {
    int index = i + start;
    scada::EventId event_id = static_cast<scada::EventId>(index + 1);
    scada::Event event{
        .event_id = event_id,
        .source_node_id = nodes.node_id(index % nodes.count),
        .message = UtfConvert<char16_t>(std::format("Event {}", index + 1))};
    events.try_emplace(event_id, std::move(event));
  }
  return events;
}

}  // namespace

class EventTableModelTest : public Test {
 protected:
  EventTableModelTest();
  ~EventTableModelTest();

  void Init();
  void ValidateEvents();

  TestExecutor executor_;

  StaticNodeService node_service_;

  // TODO: Use an interface instead of the `CurrentEventModel` implementation.
  StrictMock<MockNodeEventProvider> node_event_provider_;
  std::optional<CurrentEventModel> current_event_model_;

  // TODO: Use an interface instead of the `HistoricalEventModel`
  // implementation.
  StrictMock<scada::MockHistoryService> history_service_;
  HistoricalEventModel historical_event_model_{executor_, history_service_};

  // TODO: Use an interface instead of the `LocalEventModel`
  // implementation.
  LocalEvents local_events_;
  LocalEventModel local_event_model_{local_events_};

  std::optional<EventTableModel> event_table_model_;

  EventObserver* event_observer_ = nullptr;

  TestNodeGenerator test_nodes_{.count = 3};

  // `EventTableModel` requires stable event pointers. The container type is
  // mandated by `NodeEventProvider::current_events()`.
  NodeEventProvider::EventContainer test_events_ =
      GenerateEvents(test_nodes_, 0, 100);
};

EventTableModelTest::EventTableModelTest() {
  for (int i = 0; i < test_nodes_.count; ++i) {
    node_service_.Add(
        {.node_id = test_nodes_.node_id(i),
         .type_definition_id = test_nodes_.type_definition_id(),
         .attributes = {
             .browse_name = NodeIdToScadaString(test_nodes_.node_id(i)),
             .display_name = test_nodes_.display_name(i)}});
  }

  ON_CALL(node_event_provider_, current_events())
      .WillByDefault(ReturnRef(test_events_));

  EXPECT_CALL(node_event_provider_, AddObserver(_))
      .WillOnce([&](EventObserver& obs) { event_observer_ = &obs; });

  current_event_model_.emplace(node_event_provider_);

  event_table_model_.emplace(
      EventTableModelContext{.executor_ = executor_,
                             .node_service_ = node_service_,
                             .current_event_model_ = *current_event_model_,
                             .historical_event_model_ = historical_event_model_,
                             .local_event_model_ = local_event_model_,
                             .current_events_ = true});
}

EventTableModelTest::~EventTableModelTest() {
  EXPECT_CALL(node_event_provider_, RemoveObserver(_))
      .WillOnce(Assign(&event_observer_, nullptr));
}

void EventTableModelTest::Init() {
  EXPECT_CALL(node_event_provider_, current_events());

  event_table_model_->Init(/*range*/ {}, /*filter_items*/ {});

  ASSERT_THAT(event_observer_, NotNull());
}

void EventTableModelTest::ValidateEvents() {
  std::vector<const scada::Event*> actual_events;

  for (int i = 0; i < event_table_model_->GetRowCount(); ++i) {
    actual_events.emplace_back(&event_table_model_->event_at(i));
  }

  std::vector<const scada::Event*> expected_events;
  for (const auto& event :
       test_events_ | std::views::values |
           std::views::filter([](const auto& e) { return !e.acked; })) {
    expected_events.emplace_back(&event);
  }

  EXPECT_EQ(actual_events, expected_events);
}

TEST_F(EventTableModelTest, CurrentEvents_InitialEvents) {
  Init();
  ValidateEvents();
}

TEST_F(EventTableModelTest, CurrentEvents_NewUnackedEvents) {
  Init();

  auto new_events = GenerateEvents(test_nodes_, test_events_.size(), 10);

  std::vector<const scada::Event*> new_event_ptrs;
  for (const auto& [ack_id, event] : new_events) {
    new_event_ptrs.emplace_back(
        &test_events_.try_emplace(ack_id, event).first->second);
  }

  event_observer_->OnEvents(new_event_ptrs);

  ValidateEvents();
}

// The historical journal can be filtered to the actionable (unacknowledged)
// events — the mockup's "Unacknowledged only" control — while off it keeps the
// full history. Built in historical mode with an empty current surface so only
// the historical rows are under test; refilter is driven synchronously through
// the historical model's refilter_now signal (no async history read).
TEST(EventTableModelUnacknowledgedFilterTest,
     HidesAcknowledgedHistoricalEvents) {
  TestExecutor executor;

  StaticNodeService node_service;
  const scada::NodeId node_id{1, scada::NamespaceIndexes::TIT};
  node_service.Add(
      {.node_id = node_id,
       .type_definition_id = scada::data_items::id::AnalogItemType,
       .attributes = {.browse_name = "n1", .display_name = u"N1"}});

  NiceMock<MockNodeEventProvider> node_event_provider;
  NodeEventProvider::EventContainer empty_current;
  ON_CALL(node_event_provider, current_events())
      .WillByDefault(ReturnRef(empty_current));
  CurrentEventModel current_event_model{node_event_provider};

  NiceMock<scada::MockHistoryService> history_service;
  HistoricalEventModel historical_event_model{executor, history_service};
  LocalEvents local_events;
  LocalEventModel local_event_model{local_events};

  EventTableModel model{{.executor_ = executor,
                         .node_service_ = node_service,
                         .current_event_model_ = current_event_model,
                         .historical_event_model_ = historical_event_model,
                         .local_event_model_ = local_event_model,
                         .current_events_ = false}};

  historical_event_model.AddEvent({.event_id = 1, .source_node_id = node_id});
  historical_event_model.AddEvent({.event_id = 2, .source_node_id = node_id});
  historical_event_model.AddEvent(
      {.event_id = 3, .source_node_id = node_id, .acked = true});

  // Off: the full history (two unacked + one acked).
  historical_event_model.refilter_now();
  EXPECT_EQ(model.GetRowCount(), 3);

  // On: only the actionable (unacknowledged) events remain.
  model.SetUnacknowledgedOnly(true);
  EXPECT_EQ(model.GetRowCount(), 2);
  for (int row = 0; row < model.GetRowCount(); ++row)
    EXPECT_FALSE(model.event_at(row).acked);

  // Back off: the acknowledged event returns.
  model.SetUnacknowledgedOnly(false);
  EXPECT_EQ(model.GetRowCount(), 3);
}

// UX audit 2026-11-25, item 1.9: a journal history record is never pending
// here, so it keeps its severity as text and loses the saturated fill. Records
// used to keep it "because they record what was raised", and a day of handled
// history drowned the one live row.
TEST(EventTableModelHistoryColourTest, HistoryRecordKeepsSeverityAsText) {
  TestExecutor executor;

  StaticNodeService node_service;
  const scada::NodeId node_id{1, scada::NamespaceIndexes::TIT};
  node_service.Add(
      {.node_id = node_id,
       .type_definition_id = scada::data_items::id::AnalogItemType,
       .attributes = {.browse_name = "n1", .display_name = u"N1"}});

  NiceMock<MockNodeEventProvider> node_event_provider;
  NodeEventProvider::EventContainer empty_current;
  ON_CALL(node_event_provider, current_events())
      .WillByDefault(ReturnRef(empty_current));
  CurrentEventModel current_event_model{node_event_provider};

  NiceMock<scada::MockHistoryService> history_service;
  HistoricalEventModel historical_event_model{executor, history_service};
  LocalEvents local_events;
  LocalEventModel local_event_model{local_events};

  EventTableModel model{{.executor_ = executor,
                         .node_service_ = node_service,
                         .current_event_model_ = current_event_model,
                         .historical_event_model_ = historical_event_model,
                         .local_event_model_ = local_event_model,
                         .current_events_ = false}};

  historical_event_model.AddEvent({.event_id = 1,
                                   .severity = scada::kSeverityCritical,
                                   .source_node_id = node_id});
  historical_event_model.refilter_now();
  ASSERT_EQ(model.GetRowCount(), 1);
  ASSERT_EQ(model.event_type_at(0), EventTableModel::HISTORICAL_EVENT);

  scada::aui::TableCell cell{.row = 0, .column_id = EventColumnMessage};
  model.GetCell(cell);
  EXPECT_NE(cell.cell_color, scada::aui::EventRowColorsFor(
                                 scada::aui::EventBackground::kCritical)
                                 .background);
  EXPECT_EQ(cell.text_color, *scada::aui::SeverityTextColor(
                                 scada::aui::SeverityLevel::kCritical));

  // Not pending here, so not «не квитировано» either: the journal cannot
  // acknowledge history.
  scada::aui::TableCell state{.row = 0, .column_id = EventColumnState};
  model.GetCell(state);
  EXPECT_EQ(state.text, Translate("Event"));
}

// Task 155: the journal's "[Loading]" title marker is pushed, not polled, so
// the model must announce both edges of a historical read.
TEST(EventTableModelWorkingTest, ReportsTheHistoricalReadStartingAndEnding) {
  TestExecutor executor;
  StaticNodeService node_service;

  NiceMock<MockNodeEventProvider> node_event_provider;
  NodeEventProvider::EventContainer empty_current;
  ON_CALL(node_event_provider, current_events())
      .WillByDefault(ReturnRef(empty_current));
  CurrentEventModel current_event_model{node_event_provider};

  NiceMock<scada::MockHistoryService> history_service;
  HistoricalEventModel historical_event_model{executor, history_service};
  LocalEvents local_events;
  LocalEventModel local_event_model{local_events};

  EventTableModel model{{.executor_ = executor,
                         .node_service_ = node_service,
                         .current_event_model_ = current_event_model,
                         .historical_event_model_ = historical_event_model,
                         .local_event_model_ = local_event_model,
                         .current_events_ = false}};

  std::vector<bool> reported;
  boost::signals2::scoped_connection connection =
      model.on_working_changed.connect(
          [&] { reported.push_back(model.working()); });

  model.Update();
  EXPECT_THAT(reported, ElementsAre(true));

  Drain(executor);
  EXPECT_THAT(reported, ElementsAre(true, false));
  EXPECT_FALSE(model.working());
}

// The Audit log is this journal scoped to the AuditEventType subtree, and
// every other journal is the complement. The filter must be exact in both
// directions: an ordinary process event in the trail makes it not an audit
// log, a stored audit event missing from it makes the trail incomplete while
// still reading as complete, and an audit event in the operator journal
// bypasses the Audit log's administrator gate.
TEST_F(EventTableModelTest, HistoricalEvents_AuditOnlyFilter) {
  TestExecutor executor;

  StaticNodeService node_service;
  const scada::NodeId node_id{1, scada::NamespaceIndexes::TIT};
  node_service.Add(
      {.node_id = node_id,
       .type_definition_id = scada::data_items::id::AnalogItemType,
       .attributes = {.browse_name = "n1", .display_name = u"N1"}});

  NiceMock<MockNodeEventProvider> node_event_provider;
  NodeEventProvider::EventContainer empty_current;
  ON_CALL(node_event_provider, current_events())
      .WillByDefault(ReturnRef(empty_current));
  CurrentEventModel current_event_model{node_event_provider};

  NiceMock<scada::MockHistoryService> history_service;
  HistoricalEventModel historical_event_model{executor, history_service};
  LocalEvents local_events;
  LocalEventModel local_event_model{local_events};

  EventTableModel model{{.executor_ = executor,
                         .node_service_ = node_service,
                         .current_event_model_ = current_event_model,
                         .historical_event_model_ = historical_event_model,
                         .local_event_model_ = local_event_model,
                         .current_events_ = false}};

  const auto ns0 = [](scada::NumericId id) {
    return scada::NodeId{id, scada::NamespaceIndexes::NS0};
  };
  historical_event_model.AddEvent(
      {.event_type_id = ns0(scada::id::SystemEventType),
       .event_id = 1,
       .source_node_id = node_id});
  historical_event_model.AddEvent(
      {.event_type_id = ns0(scada::id::AuditUpdateMethodEventType),
       .event_id = 2,
       .source_node_id = node_id});
  historical_event_model.AddEvent(
      {.event_type_id = ns0(scada::id::AuditActivateSessionEventType),
       .event_id = 3,
       .source_node_id = node_id});

  historical_event_model.refilter_now();
  // The operator journal hides the audit trail (OPC UA Part 2 §4.14.1): only
  // the process event is listed.
  ASSERT_EQ(model.GetRowCount(), 1);
  EXPECT_FALSE(IsAuditEventType(model.event_at(0).event_type_id));

  model.SetAuditOnly(true);
  ASSERT_EQ(model.GetRowCount(), 2);
  for (int row = 0; row < model.GetRowCount(); ++row) {
    EXPECT_TRUE(IsAuditEventType(model.event_at(row).event_type_id));
  }

  // Acknowledgement has no meaning for an audit trail, so the audit scope must
  // not silently imply the unacknowledged-only filter as well.
  EXPECT_FALSE(model.unacknowledged_only());

  model.SetAuditOnly(false);
  EXPECT_EQ(model.GetRowCount(), 1);
}

// The Audit log reads a refused administrative call as who did what to whom
// with what result, and never bands it as a process alarm: the Server raises a
// refusal at Warning, and the journal used to paint it «Предупреждение 600»
// (backlog 1127).
TEST_F(EventTableModelTest, AuditOnly_ReadsActionObjectResultWithoutSeverity) {
  TestExecutor executor;

  StaticNodeService node_service;
  const scada::NodeId role_id{7, scada::NamespaceIndexes::SCADA};
  node_service.Add({.node_id = role_id,
                    .node_class = scada::NodeClass::Object,
                    .type_definition_id = scada::NodeId{scada::id::RoleType},
                    .attributes = {.browse_name = "Operators",
                                   .display_name = u"Operators"}});

  NiceMock<MockNodeEventProvider> node_event_provider;
  NodeEventProvider::EventContainer empty_current;
  ON_CALL(node_event_provider, current_events())
      .WillByDefault(ReturnRef(empty_current));
  CurrentEventModel current_event_model{node_event_provider};

  NiceMock<scada::MockHistoryService> history_service;
  HistoricalEventModel historical_event_model{executor, history_service};
  LocalEvents local_events;
  LocalEventModel local_event_model{local_events};

  EventTableModel model{{.executor_ = executor,
                         .node_service_ = node_service,
                         .current_event_model_ = current_event_model,
                         .historical_event_model_ = historical_event_model,
                         .local_event_model_ = local_event_model,
                         .current_events_ = false}};
  model.SetAuditOnly(true);

  historical_event_model.AddEvent(
      {.event_type_id = scada::NodeId{scada::id::AuditUpdateMethodEventType,
                                      scada::NamespaceIndexes::NS0},
       .event_id = 1,
       .severity = scada::kSeverityWarning,
       .source_node_id = role_id,
       .message = scada::ToLocalizedText(
           std::u16string_view{u"AddIdentity kozlov — Bad_UserAccessDenied"})});
  historical_event_model.refilter_now();
  ASSERT_EQ(model.GetRowCount(), 1);

  const auto cell = [&](int column_id) {
    scada::aui::TableCell result{.row = 0, .column_id = column_id};
    model.GetCell(result);
    return result;
  };
  EXPECT_EQ(cell(EventColumnAuditAction).text, u"Adding to a role");
  EXPECT_EQ(cell(EventColumnAuditObject).text, u"kozlov → Operators");
  EXPECT_EQ(cell(EventColumnAuditResult).text,
            u"✕ Denied: Bad_UserAccessDenied");

  const scada::aui::TableCell plain{};
  const scada::aui::TableCell result = cell(EventColumnAuditResult);
  EXPECT_EQ(result.cell_color, plain.cell_color);
  EXPECT_EQ(result.text_color, plain.text_color);
}

TEST_F(EventTableModelTest, CurrentEvents_AckEvents) {
  Init();

  const auto ack_time = scada::Now();
  const int ack_count = 10;

  std::vector<const scada::Event*> event_ptrs;
  for (auto& event :
       test_events_ | std::views::values | std::views::take(ack_count)) {
    event.acked = true;
    event.acknowledged_time = ack_time;
    event.acknowledged_user_id = {1, scada::NamespaceIndexes::USER};
    event_ptrs.emplace_back(&event);
  }

  event_observer_->OnEvents(event_ptrs);

  ValidateEvents();
}

// The journal reads as an alarm surface (UX backlog 2.2): a row states its
// alarm band in words and says outright when it still awaits an operator.
class EventJournalAlarmSurfaceTest : public EventTableModelTest {
 protected:
  void TearDown() override {
    scada::aui::SetSeverityTheme(scada::aui::SeverityTheme::kDark);
  }

  std::u16string CellText(int column_id, int row = 0) {
    scada::aui::TableCell cell{.row = row, .column_id = column_id};
    event_table_model_->GetCell(cell);
    return cell.text;
  }

  // Row 0's event, seeded before the model reads the event set.
  scada::Event& FirstEvent() { return test_events_.begin()->second; }

  scada::aui::Color CellBackground(int row = 0) {
    scada::aui::TableCell cell{.row = row, .column_id = EventColumnMessage};
    event_table_model_->GetCell(cell);
    return cell.cell_color;
  }

  static scada::aui::Color BackgroundFor(scada::aui::EventBackground kind) {
    return scada::aui::EventRowColorsFor(kind).background;
  }

  // The row index whose message cell reads `message`, or -1. Local rows are
  // appended alongside the current and historical ones and then sorted, so a
  // test that seeds one cannot assume where it lands.
  int RowWithMessage(std::u16string_view message) {
    for (int row = 0; row < event_table_model_->GetRowCount(); ++row) {
      if (CellText(EventColumnMessage, row) == message)
        return row;
    }
    return -1;
  }
};

// ISA-18.2's three alarm-list states on the events panel (backlog 1117): an
// acknowledged Condition still standing keeps its row — no pending dot, no
// fill, its state spelled out — instead of leaving the panel the moment it was
// acknowledged; one that cleared unread is drawn plain with its dot.
TEST_F(EventJournalAlarmSurfaceTest, ConditionRowsShowTheirAlarmState) {
  scada::Event& first = FirstEvent();
  first.severity = scada::kSeverityCritical;
  first.condition_id = first.source_node_id;
  first.active = true;
  Init();

  EXPECT_EQ(CellText(EventColumnState),
            events::AlarmStateLabel(events::AlarmState::kUnackedActive));
  EXPECT_EQ(CellBackground(),
            BackgroundFor(scada::aui::EventBackground::kCritical));
  const int rows = event_table_model_->GetRowCount();

  first.acked = true;
  first.acknowledged_time = scada::Now();
  const scada::Event* updated[] = {&first};
  event_observer_->OnEvents(updated);

  ASSERT_EQ(event_table_model_->GetRowCount(), rows);
  EXPECT_EQ(&event_table_model_->event_at(0), &first);
  EXPECT_FALSE(event_table_model_->IsRowPending(0));
  EXPECT_EQ(CellText(EventColumnState),
            events::AlarmStateLabel(events::AlarmState::kAckedActive));
  EXPECT_NE(CellBackground(),
            BackgroundFor(scada::aui::EventBackground::kCritical));

  first.acked = false;
  first.acknowledged_time = {};
  first.active = false;
  event_observer_->OnEvents(updated);
  EXPECT_TRUE(event_table_model_->IsRowPending(0));
  EXPECT_EQ(CellText(EventColumnState),
            events::AlarmStateLabel(events::AlarmState::kUnackedReturned));
  EXPECT_NE(CellBackground(),
            BackgroundFor(scada::aui::EventBackground::kCritical));
}

// A client-side error is an alarm like any other: `LocalEvents::ReportEvent`
// maps `SEV_ERROR` onto `scada::kSeverityCritical`, the journal bands on
// severity alone, so a local error arrives red. Backlog 135 asked for this and
// it was already true -- pinned here rather than deleted unpinned, because
// nothing else asserted that the LOCAL_EVENT source reaches the same colouring
// as the server feeds, and the mapping it relies on lives two files away.
TEST_F(EventJournalAlarmSurfaceTest, ALocalErrorIsBandedLikeAnyOtherAlarm) {
  local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"write failed");
  local_events_.ReportEvent(LocalEvents::SEV_WARNING, u"retrying");
  local_events_.ReportEvent(LocalEvents::SEV_INFO, u"connected");
  Init();

  const int error_row = RowWithMessage(u"write failed");
  ASSERT_NE(error_row, -1);
  EXPECT_EQ(CellBackground(error_row),
            BackgroundFor(scada::aui::EventBackground::kCritical));

  const int warning_row = RowWithMessage(u"retrying");
  ASSERT_NE(warning_row, -1);
  EXPECT_EQ(CellBackground(warning_row),
            BackgroundFor(scada::aui::EventBackground::kWarning));

  // A routine local event is not an alarm and keeps the palette's colours.
  const int info_row = RowWithMessage(u"connected");
  ASSERT_NE(info_row, -1);
  EXPECT_NE(CellBackground(info_row),
            BackgroundFor(scada::aui::EventBackground::kCritical));
  EXPECT_NE(CellBackground(info_row),
            BackgroundFor(scada::aui::EventBackground::kWarning));
}

// The row colour is the event's *severity*, whether or not it has been
// acknowledged: a pending critical alarm used to paint green (the
// unacknowledged colour won the classification), which reads as "normal" and
// spends saturated colour on something that is not a severity. Acknowledgement
// rides the dot column, the pending cell and the footer.
TEST_F(EventJournalAlarmSurfaceTest, PendingCriticalKeepsItsSeverityColour) {
  FirstEvent().severity = scada::kSeverityCritical;
  FirstEvent().acked = false;
  Init();

  EXPECT_EQ(CellBackground(),
            BackgroundFor(scada::aui::EventBackground::kCritical));
  EXPECT_NE(CellBackground(),
            BackgroundFor(scada::aui::EventBackground::kWarning));
}

// Acknowledging changes how loud a row is, not its severity: an acknowledged
// critical event loses the fill — it no longer demands anybody — and keeps the
// critical colour as text, so it still reads as critical. It used to keep the
// fill, so an acknowledged alarm differed from a live one only by a small dot
// (UX audit 2026-11-25, item 1.1).
TEST_F(EventJournalAlarmSurfaceTest, AcknowledgedCriticalKeepsItsColourAsText) {
  FirstEvent().severity = scada::kSeverityCritical;
  FirstEvent().acked = true;
  Init();

  EXPECT_NE(CellBackground(),
            BackgroundFor(scada::aui::EventBackground::kCritical));
  scada::aui::TableCell cell{.row = 0, .column_id = EventColumnMessage};
  event_table_model_->GetCell(cell);
  EXPECT_EQ(cell.text_color, *scada::aui::SeverityTextColor(
                                 scada::aui::SeverityLevel::kCritical));
  EXPECT_EQ(CellText(EventColumnState),
            events::AlarmStateLabel(events::AlarmState::kAckedEvent));
}

// A plain event's State cell says whether it still awaits an operator: the
// column read «Событие» on every row, which said nothing (UX audit 2026-11-25,
// item 1.2).
TEST_F(EventJournalAlarmSurfaceTest, PlainEventStateNamesItsAcknowledgement) {
  FirstEvent().severity = scada::kSeverityCritical;
  FirstEvent().acked = false;
  Init();

  EXPECT_EQ(CellText(EventColumnState),
            events::AlarmStateLabel(events::AlarmState::kUnackedEvent));
  EXPECT_NE(events::AlarmStateLabel(events::AlarmState::kUnackedEvent),
            events::AlarmStateLabel(events::AlarmState::kAckedEvent));
}

// A routine event is not an alarm, so the journal leaves it uncoloured even
// while it is pending — a calm surface draws the eye only to alarms
// (principles.md §1).
TEST_F(EventJournalAlarmSurfaceTest, PendingRoutineEventStaysUncoloured) {
  FirstEvent().severity = scada::kSeverityNormal;
  FirstEvent().acked = false;
  Init();

  EXPECT_NE(CellBackground(),
            BackgroundFor(scada::aui::EventBackground::kCritical));
  EXPECT_NE(CellBackground(),
            BackgroundFor(scada::aui::EventBackground::kWarning));
}

// The pending dot must stay readable on the severity-coloured row it marks:
// colouring it by severity too (as it once was) painted a red dot on a red
// critical row, erasing the very cue it exists to provide.
TEST_F(EventJournalAlarmSurfaceTest, PendingDotContrastsWithItsRow) {
  FirstEvent().severity = scada::kSeverityCritical;
  FirstEvent().acked = false;
  Init();

  scada::aui::TableCell cell{.row = 0, .column_id = EventColumnUnacked};
  event_table_model_->GetCell(cell);
  EXPECT_EQ(cell.text, u"●");
  EXPECT_NE(cell.text_color, cell.cell_color);
}

TEST_F(EventJournalAlarmSurfaceTest, SeverityCellNamesTheAlarmBand) {
  FirstEvent().severity = scada::kSeverityCritical;
  Init();

  // The band is named as well as numbered, so severity does not depend on the
  // row's colour alone.
  EXPECT_EQ(CellText(EventColumnSeverity),
            events::SeverityLevelLabel(scada::aui::SeverityLevel::kCritical) +
                u" 800");
}

// A routine event has no alarm band, so there is nothing to name — it stays the
// bare number rather than gaining a misleading label.
TEST_F(EventJournalAlarmSurfaceTest, RoutineSeverityCellStaysTheNumber) {
  FirstEvent().severity = scada::kSeverityNormal;
  Init();

  EXPECT_EQ(CellText(EventColumnSeverity), u"500");
}

TEST_F(EventJournalAlarmSurfaceTest, AckCellSaysAnAlarmIsStillPending) {
  Init();
  ASSERT_FALSE(event_table_model_->event_at(0).acked);

  EXPECT_FALSE(CellText(EventColumnAckTime).empty());
}

TEST_F(EventJournalAlarmSurfaceTest, AnAcknowledgedRowKeepsShowingItsAckTime) {
  scada::Event& event = FirstEvent();
  event.acked = true;
  event.acknowledged_time = scada::Now();
  Init();

  const std::u16string text = CellText(EventColumnAckTime);
  EXPECT_FALSE(text.empty());
  EXPECT_EQ(text.find(u"—"), std::u16string::npos);
}

// Severity sorts by the severity, not by the text of its cell — the column
// names the band, so a text sort would order alphabetically by label.
TEST_F(EventJournalAlarmSurfaceTest, SeverityColumnSortsNumerically) {
  auto event = test_events_.begin();
  event->second.severity = 100;
  scada::Event& high = event->second;
  scada::Event& low = (++event)->second;
  low.severity = 80;
  Init();

  int high_row = -1, low_row = -1;
  for (int row = 0; row < event_table_model_->GetRowCount(); ++row) {
    if (&event_table_model_->event_at(row) == &high)
      high_row = row;
    else if (&event_table_model_->event_at(row) == &low)
      low_row = row;
  }
  ASSERT_NE(high_row, -1);
  ASSERT_NE(low_row, -1);

  EXPECT_GT(
      event_table_model_->CompareCells(high_row, low_row, EventColumnSeverity),
      0);
}

// Alarm-flood grouping (UX backlog 2.5): while the operator is buried, repeats
// of one alarm collapse into a single counted row instead of a scroll.
class EventFloodGroupingTest : public Test {
 protected:
  EventFloodGroupingTest() {
    node_service_.Add(
        {.node_id = node_id_,
         .type_definition_id = scada::data_items::id::AnalogItemType,
         .attributes = {.browse_name = "n1", .display_name = u"N1"}});
  }

  // Adds `count` occurrences of the same alarm (same source and message), each
  // a second apart so they have distinct times.
  void AddRepeats(std::u16string message, int count, int first_id) {
    for (int i = 0; i < count; ++i) {
      historical_event_model_.AddEvent(
          {.event_id = static_cast<scada::EventId>(first_id + i),
           .time = scada::Time{} + std::chrono::seconds(i),
           .source_node_id = node_id_,
           .message = message});
    }
  }

  void Rebuild() { historical_event_model_.refilter_now(); }

  TestExecutor executor_;
  StaticNodeService node_service_;
  const scada::NodeId node_id_{1, scada::NamespaceIndexes::TIT};

  NiceMock<MockNodeEventProvider> node_event_provider_;
  NodeEventProvider::EventContainer empty_current_;
  CurrentEventModel current_event_model_{node_event_provider_};

  NiceMock<scada::MockHistoryService> history_service_;
  HistoricalEventModel historical_event_model_{executor_, history_service_};
  LocalEvents local_events_;
  LocalEventModel local_event_model_{local_events_};

  // What the journal's CanAcknowledgeEvents() check answers (backlog 1070).
  bool may_acknowledge_server_events_ = true;

  EventTableModel model_{{.executor_ = executor_,
                          .node_service_ = node_service_,
                          .current_event_model_ = current_event_model_,
                          .historical_event_model_ = historical_event_model_,
                          .local_event_model_ = local_event_model_,
                          .current_events_ = false,
                          .can_acknowledge_server_events_ = [this] {
                            return may_acknowledge_server_events_;
                          }}};
};

// A locale-qualified message (server-side catalog translation, ADR 0005 item
// 8b) renders its text in the Message cell — the locale tag never leaks into
// the journal.
TEST_F(EventFloodGroupingTest, ALocalizedMessageRendersItsText) {
  historical_event_model_.AddEvent(
      {.event_id = 1,
       .time = scada::Time{},
       .source_node_id = node_id_,
       .message = scada::LocalizedText{"ru", u"Значение в норме"}});
  Rebuild();

  ASSERT_EQ(model_.GetRowCount(), 1);
  scada::aui::TableCell cell{.row = 0, .column_id = EventColumnMessage};
  model_.GetCell(cell);
  EXPECT_EQ(cell.text, u"Значение в норме");
}

// A client-side event has no source node to name, so the object column carries
// the local-event label instead of an empty cell. It is a translated string:
// as a bare u"Local Event" literal it rendered English in a Russian journal,
// where the manual shows «Локальное событие».
TEST_F(EventFloodGroupingTest, ALocalEventIsAttributedToTheLocalEventSource) {
  local_events_.ReportEvent(LocalEvents::SEV_ERROR,
                            scada::LocalizedText{u"Разрыв связи с сервером"});
  Rebuild();

  ASSERT_EQ(model_.GetRowCount(), 1);
  scada::aui::TableCell cell{.row = 0, .column_id = EventColumnItem};
  model_.GetCell(cell);
  EXPECT_EQ(cell.text, Translate("Local Event"));
  EXPECT_FALSE(cell.text.empty());
}

// The journal's search box keeps the rows whose message contains the text,
// case-blind in either alphabet, and gives every row back once cleared.
TEST_F(EventFloodGroupingTest, TheSearchKeepsOnlyMatchingMessages) {
  historical_event_model_.AddEvent({.event_id = 1,
                                    .time = scada::Time{},
                                    .source_node_id = node_id_,
                                    .message = u"Авария насоса Н-2"});
  historical_event_model_.AddEvent(
      {.event_id = 2,
       .time = scada::Time{} + std::chrono::seconds(1),
       .source_node_id = node_id_,
       .message = u"Значение в норме"});
  historical_event_model_.AddEvent(
      {.event_id = 3,
       .time = scada::Time{} + std::chrono::seconds(2),
       .source_node_id = node_id_,
       .message = u"Pump failure"});
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 3);

  model_.SetTextFilter(u"АВАРИЯ");
  ASSERT_EQ(model_.GetRowCount(), 1);
  EXPECT_EQ(model_.event_at(0).message.text, u"Авария насоса Н-2");

  model_.SetTextFilter(u"pump");
  ASSERT_EQ(model_.GetRowCount(), 1);
  EXPECT_EQ(model_.event_at(0).message.text, u"Pump failure");

  model_.SetTextFilter(u"нет такого");
  EXPECT_EQ(model_.GetRowCount(), 0);

  model_.SetTextFilter(u"");
  EXPECT_EQ(model_.GetRowCount(), 3);
}

// A search that changes the journal names it as filtered, like the severity
// and object filters do.
TEST_F(EventFloodGroupingTest, ASearchMarksTheTitleAsFiltered) {
  const std::u16string unfiltered = model_.MakeTitle();
  model_.SetTextFilter(u"насос");
  EXPECT_NE(model_.MakeTitle(), unfiltered);
  model_.SetTextFilter(u"");
  EXPECT_EQ(model_.MakeTitle(), unfiltered);
}

// A rebuild filters the Client's own events like every other row. It used to
// let them all through, so after any filter change the search, the severity
// threshold and the Audit log's scope stopped applying to them — while an
// arrival was filtered as usual.
TEST_F(EventFloodGroupingTest, ARebuildFiltersLocalEventsToo) {
  local_events_.ReportEvent(LocalEvents::SEV_ERROR,
                            scada::LocalizedText{u"Разрыв связи с сервером"});
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 1);

  model_.SetTextFilter(u"насос");
  EXPECT_EQ(model_.GetRowCount(), 0);

  model_.SetTextFilter(u"");
  model_.SetAuditOnly(true);
  EXPECT_EQ(model_.GetRowCount(), 0);
}

// Backlog 1126: the view elides the Item column in the middle, so the tooltip
// must carry the whole path or the elided part could not be read at all. No
// other column has one: a tooltip repeating an unelided cell is noise.
TEST_F(EventFloodGroupingTest, TheItemTooltipCarriesTheFullPath) {
  historical_event_model_.AddEvent({.event_id = 1,
                                    .time = scada::Time{},
                                    .source_node_id = node_id_,
                                    .message = u"over limit"});
  Rebuild();

  ASSERT_EQ(model_.GetRowCount(), 1);
  scada::aui::TableCell cell{.row = 0, .column_id = EventColumnItem};
  model_.GetCell(cell);
  ASSERT_FALSE(cell.text.empty());
  EXPECT_EQ(model_.GetTooltip(0, EventColumnItem), cell.text);
  EXPECT_EQ(model_.GetTooltip(0, EventColumnMessage), u"");
}

// Backlog 889: the journal cannot acknowledge a history record, and an alarm
// that is still pending is shown by its live row instead of the history copy.
// So an unacknowledged record with no live row is not pending here: no dot, no
// «ожидает» cell, and nothing for «Квитировать все» or a double-click to do.
TEST_F(EventFloodGroupingTest, AnUnacknowledgedHistoryRecordIsNotPending) {
  historical_event_model_.AddEvent({.event_id = 1,
                                    .time = scada::Time{},
                                    .source_node_id = node_id_,
                                    .message = u"stale",
                                    .acked = false});
  Rebuild();

  ASSERT_EQ(model_.GetRowCount(), 1);
  EXPECT_FALSE(model_.IsRowPending(0));
  EXPECT_EQ(model_.CountUnacknowledged(), 0);
  EXPECT_FALSE(model_.CanAcknowledgeShown());

  scada::aui::TableCell dot{.row = 0, .column_id = EventColumnUnacked};
  model_.GetCell(dot);
  EXPECT_TRUE(dot.text.empty());
  scada::aui::TableCell ack_time{.row = 0, .column_id = EventColumnAckTime};
  model_.GetCell(ack_time);
  EXPECT_TRUE(ack_time.text.empty());
}

// Below the flood threshold nothing changes: a quiet journal is a plain list,
// one row per event, so grouping never surprises an operator who is not buried.
TEST_F(EventFloodGroupingTest, ABacklogBelowTheThresholdIsNotGrouped) {
  AddRepeats(u"comms lost", events::kAlarmFloodThreshold, /*first_id=*/1);
  Rebuild();

  EXPECT_FALSE(model_.grouped());
  EXPECT_EQ(model_.GetRowCount(), events::kAlarmFloodThreshold);
}

TEST_F(EventFloodGroupingTest, AFloodCollapsesRepeatsIntoOneCountedRow) {
  const int count = events::kAlarmFloodThreshold + 5;
  AddRepeats(u"comms lost", count, /*first_id=*/1);
  Rebuild();

  EXPECT_TRUE(model_.grouped());
  // The flood reads as one line carrying its count, not as `count` lines.
  ASSERT_EQ(model_.GetRowCount(), 1);
  EXPECT_EQ(model_.group_count_at(0), count);

  scada::aui::TableCell cell{.row = 0, .column_id = EventColumnMessage};
  model_.GetCell(cell);
  EXPECT_EQ(cell.text, events::FormatGroupedMessage(u"comms lost", count));
}

// Grouping must not swallow the alarm that only happened once — that is the one
// the flood would otherwise bury.
TEST_F(EventFloodGroupingTest, AOneOffAlarmStaysItsOwnRowDuringAFlood) {
  AddRepeats(u"comms lost", events::kAlarmFloodThreshold + 5, /*first_id=*/1);
  AddRepeats(u"transformer overheating", 1, /*first_id=*/100);
  Rebuild();

  ASSERT_EQ(model_.GetRowCount(), 2);

  int singles = 0;
  for (int row = 0; row < model_.GetRowCount(); ++row) {
    if (model_.group_count_at(row) == 1) {
      ++singles;
      EXPECT_EQ(model_.event_at(row).message, u"transformer overheating");
    }
  }
  EXPECT_EQ(singles, 1);
}

// The row shows the latest occurrence: during a flood the operator is looking
// at what is happening now, not at when the chattering started.
TEST_F(EventFloodGroupingTest, AGroupedRowShowsItsNewestOccurrence) {
  const int count = events::kAlarmFloodThreshold + 3;
  AddRepeats(u"comms lost", count, /*first_id=*/1);
  Rebuild();

  ASSERT_EQ(model_.GetRowCount(), 1);
  EXPECT_EQ(model_.event_at(0).time,
            scada::Time{} + std::chrono::seconds(count - 1));
}

// The live rows collapse too. Local events are the handle: they are
// unacknowledged on arrival, share a source and message, and — unlike the
// historical rows — can actually be acknowledged, so the whole lifecycle of a
// collapsed live row is observable here.
TEST_F(EventFloodGroupingTest, LiveRepeatsCollapseDuringAFlood) {
  const int count = events::kAlarmFloodThreshold + 4;
  for (int i = 0; i < count; ++i)
    local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  Rebuild();

  ASSERT_TRUE(model_.grouped());
  EXPECT_EQ(model_.GetRowCount(), 1);
  EXPECT_EQ(model_.group_count_at(0), count);
}

// An arrival during a flood bumps the count of the alarm it repeats instead of
// growing the list — the whole point of grouping.
TEST_F(EventFloodGroupingTest, AnArrivalFoldsIntoTheGroupItRepeats) {
  const int count = events::kAlarmFloodThreshold + 4;
  for (int i = 0; i < count; ++i)
    local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 1);

  local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");

  EXPECT_EQ(model_.GetRowCount(), 1);
  EXPECT_EQ(model_.group_count_at(0), count + 1);
  // The arrival is the newest occurrence, so it is the one on display.
  EXPECT_EQ(model_.event_at(0).event_id,
            local_events_.events().back()->event_id);
}

// A different alarm arriving mid-flood must not be folded away — it is exactly
// the one the flood would otherwise bury.
TEST_F(EventFloodGroupingTest, ADifferentAlarmArrivingMidFloodGetsItsOwnRow) {
  const int count = events::kAlarmFloodThreshold + 4;
  for (int i = 0; i < count; ++i)
    local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 1);

  local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"transformer overheating");

  ASSERT_EQ(model_.GetRowCount(), 2);
  EXPECT_EQ(model_.group_count_at(1), 1);
}

// Acknowledging one occupant of a collapsed row leaves the rest of the group in
// place. Removing the whole row would drop alarms nobody has acknowledged.
TEST_F(EventFloodGroupingTest, AcknowledgingOneOccurrenceKeepsTheRest) {
  const int count = events::kAlarmFloodThreshold + 4;
  for (int i = 0; i < count; ++i)
    local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  Rebuild();
  ASSERT_EQ(model_.group_count_at(0), count);

  local_events_.AcknowledgeEvent(local_events_.events().front()->event_id);

  ASSERT_EQ(model_.GetRowCount(), 1);
  EXPECT_EQ(model_.group_count_at(0), count - 1);
}

// Acknowledging the occurrence that is on display promotes another one, rather
// than leaving the row pointing at an event the storage has already destroyed.
TEST_F(EventFloodGroupingTest, AcknowledgingTheDisplayedOccurrencePromotes) {
  const int count = events::kAlarmFloodThreshold + 4;
  for (int i = 0; i < count; ++i)
    local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  Rebuild();
  const scada::EventId displayed = model_.event_at(0).event_id;

  local_events_.AcknowledgeEvent(displayed);

  ASSERT_EQ(model_.GetRowCount(), 1);
  EXPECT_NE(model_.event_at(0).event_id, displayed);
  EXPECT_EQ(model_.group_count_at(0), count - 1);
}

// Acknowledging a collapsed row acknowledges every occurrence it stands for —
// otherwise the operator clears what they can see and the rest of the count
// stays unacknowledged behind it.
TEST_F(EventFloodGroupingTest, AcknowledgingAGroupAcknowledgesEveryOccurrence) {
  const int count = events::kAlarmFloodThreshold + 4;
  for (int i = 0; i < count; ++i)
    local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 1);
  ASSERT_EQ(local_events_.events().size(), static_cast<size_t>(count));

  model_.AcknowledgeRow(0);

  EXPECT_TRUE(local_events_.events().empty());
  EXPECT_EQ(model_.GetRowCount(), 0);
}

// Grouping is a property of the situation, not a mode: once the backlog is
// worked back below the threshold the rows expand again on their own.
TEST_F(EventFloodGroupingTest, RowsExpandAgainOnceTheFloodIsWorkedOff) {
  const int count = events::kAlarmFloodThreshold + 4;
  for (int i = 0; i < count; ++i)
    local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  Rebuild();
  ASSERT_TRUE(model_.grouped());

  // Acknowledge just enough to end the flood.
  for (int i = 0; i < 4; ++i)
    local_events_.AcknowledgeEvent(local_events_.events().front()->event_id);

  EXPECT_FALSE(model_.grouped());
  EXPECT_EQ(model_.GetRowCount(), events::kAlarmFloodThreshold);
  for (int row = 0; row < model_.GetRowCount(); ++row)
    EXPECT_EQ(model_.group_count_at(row), 1);
}

// Acknowledging a multi-row selection must acknowledge exactly the alarms that
// were selected. Acknowledging the first row here drops the backlog out of
// flood, which expands the rows and renumbers them — so a loop that re-read row
// indices as it went would acknowledge the wrong alarm, or run off the end.
TEST_F(EventFloodGroupingTest, AcknowledgingAMultiRowSelectionIsIndexSafe) {
  const int count = events::kAlarmFloodThreshold + 4;
  for (int i = 0; i < count; ++i)
    local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"transformer overheating");
  Rebuild();
  ASSERT_TRUE(model_.grouped());
  ASSERT_EQ(model_.GetRowCount(), 2);

  const int selection[] = {0, 1};
  model_.AcknowledgeRows(selection);

  EXPECT_TRUE(local_events_.events().empty());
  EXPECT_EQ(model_.GetRowCount(), 0);
}

// A record of the journal must contain what happened, not how the display
// folded it: exports and printouts read the occurrences, so a collapsed row
// contributes one entry per occurrence and none of them carries a "×N".
TEST_F(EventFloodGroupingTest, ExpandedRowsCarryEveryOccurrence) {
  const int count = events::kAlarmFloodThreshold + 4;
  AddRepeats(u"comms lost", count, /*first_id=*/1);
  AddRepeats(u"transformer overheating", 1, /*first_id=*/100);
  Rebuild();

  // Displayed: one collapsed row plus the one-off.
  ASSERT_TRUE(model_.grouped());
  ASSERT_EQ(model_.GetRowCount(), 2);

  ExpandedEventModel expanded{model_};
  EXPECT_EQ(expanded.GetRowCount(), count + 1);

  int comms_lost = 0;
  for (int row = 0; row < expanded.GetRowCount(); ++row) {
    const std::u16string message =
        expanded.GetCellText(row, EventColumnMessage);
    // No occurrence is rendered with a count — each one stands alone.
    EXPECT_EQ(message.find(u"\u00d7"), std::u16string::npos) << row;
    if (message == u"comms lost")
      ++comms_lost;
  }
  EXPECT_EQ(comms_lost, count);
}

// Every occurrence keeps its own timestamp; the export must not repeat the
// representative's row `count` times.
// The statistics count what happened, not how the journal folded it: every
// member of a flood group is a sample, against the object the Object column
// names, and a search narrows the samples as it narrows the rows.
TEST_F(EventFloodGroupingTest, StatisticsSampleEveryShownOccurrence) {
  const int count = events::kAlarmFloodThreshold + 4;
  AddRepeats(u"comms lost", count, /*first_id=*/1);
  AddRepeats(u"transformer overheating", 1, /*first_id=*/100);
  Rebuild();
  ASSERT_TRUE(model_.grouped());

  std::vector<events::EventStatisticsSample> samples =
      model_.GetStatisticsSamples();
  ASSERT_EQ(samples.size(), static_cast<size_t>(count + 1));
  scada::aui::TableCell item{.row = 0, .column_id = EventColumnItem};
  model_.GetCell(item);
  ASSERT_FALSE(item.text.empty());
  for (const auto& sample : samples) {
    EXPECT_EQ(sample.object, node_id_);
    EXPECT_EQ(sample.object_name, item.text);
  }

  model_.SetTextFilter(u"transformer");
  EXPECT_EQ(model_.GetStatisticsSamples().size(), 1u);
}

TEST_F(EventFloodGroupingTest, ExpandedRowsKeepTheirOwnTimes) {
  const int count = events::kAlarmFloodThreshold + 4;
  AddRepeats(u"comms lost", count, /*first_id=*/1);
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 1);

  ExpandedEventModel expanded{model_};
  ASSERT_EQ(expanded.GetRowCount(), count);

  std::set<std::u16string> times;
  for (int row = 0; row < expanded.GetRowCount(); ++row)
    times.insert(expanded.GetCellText(row, EventColumnTime));
  EXPECT_EQ(times.size(), static_cast<size_t>(count));
}

// With nothing collapsed, expanding is a no-op — the export of a quiet journal
// is unchanged.
TEST_F(EventFloodGroupingTest, ExpandingAnUngroupedJournalChangesNothing) {
  AddRepeats(u"comms lost", 3, /*first_id=*/1);
  Rebuild();
  ASSERT_FALSE(model_.grouped());

  ExpandedEventModel expanded{model_};
  ASSERT_EQ(expanded.GetRowCount(), model_.GetRowCount());
  for (int row = 0; row < model_.GetRowCount(); ++row) {
    EXPECT_EQ(expanded.GetCellText(row, EventColumnMessage),
              model_.GetCellText(row, EventColumnMessage));
    EXPECT_EQ(expanded.GetCellText(row, EventColumnTime),
              model_.GetCellText(row, EventColumnTime));
  }
}

// The alarm chrome (journal footer + pending-dot column) reuses the flood
// fixture's historical journal: an empty current surface plus directly-seeded
// history.
using EventAlarmChromeTest = EventFloodGroupingTest;

// The footer summary counts the displayed unacknowledged occurrences and
// tracks the highest severity among them; acknowledged history stays out.
TEST_F(EventAlarmChromeTest, AlarmSummaryCountsPendingAndHighestSeverity) {
  // Pending means live: a history record is never pending (backlog 889).
  node_event_provider_.current_events_.try_emplace(
      1, scada::Event{.event_id = 1,
                      .severity = scada::kSeverityWarning,
                      .source_node_id = node_id_,
                      .message = u"warn"});
  node_event_provider_.current_events_.try_emplace(
      2, scada::Event{.event_id = 2,
                      .severity = scada::kSeverityCritical,
                      .source_node_id = node_id_,
                      .message = u"crit"});
  historical_event_model_.AddEvent({.event_id = 3,
                                    .severity = 1000,
                                    .source_node_id = node_id_,
                                    .message = u"done",
                                    .acked = true});
  Rebuild();

  EXPECT_EQ(
      model_.GetAlarmSummary(),
      (EventTableModel::AlarmSummary{
          .unacknowledged = 2, .max_severity = scada::kSeverityCritical}));
}

// An empty journal summarizes as the calm zero state.
TEST_F(EventAlarmChromeTest, EmptyJournalSummarizesCalm) {
  Rebuild();
  EXPECT_EQ(model_.GetAlarmSummary(), EventTableModel::AlarmSummary{});
}

// The leading pending-dot cell marks unacknowledged rows; acknowledged rows
// stay empty, so the actionable rows read at a glance.
TEST_F(EventAlarmChromeTest, PendingDotMarksUnacknowledgedRows) {
  node_event_provider_.current_events_.try_emplace(
      1, scada::Event{.event_id = 1,
                      .severity = scada::kSeverityCritical,
                      .source_node_id = node_id_,
                      .message = u"crit"});
  historical_event_model_.AddEvent({.event_id = 2,
                                    .source_node_id = node_id_,
                                    .message = u"done",
                                    .acked = true});
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 2);

  for (int row = 0; row < model_.GetRowCount(); ++row) {
    const bool pending = model_.GetCellText(row, EventColumnMessage) == u"crit";
    EXPECT_EQ(model_.GetCellText(row, EventColumnUnacked),
              pending ? std::u16string{u"\u25CF"} : std::u16string{});
  }
}

// A live unacknowledged alarm that also appears in the read history is one
// event, not two rows: the journal drops the historical copy by event id
// (regression: the alarm chrome surfaced live+history duplicates of every
// pending alarm).
TEST_F(EventAlarmChromeTest, LiveAlarmIsNotDuplicatedByItsHistoryCopy) {
  const scada::EventId event_id = 7;
  const scada::Event live{.event_id = event_id,
                          .severity = scada::kSeverityCritical,
                          .source_node_id = node_id_,
                          .message = u"crit"};
  node_event_provider_.current_events_.try_emplace(event_id, live);
  historical_event_model_.AddEvent(live);
  historical_event_model_.AddEvent({.event_id = 8,
                                    .source_node_id = node_id_,
                                    .message = u"other",
                                    .acked = true});
  Rebuild();

  ASSERT_EQ(model_.GetRowCount(), 2);
  EXPECT_EQ(
      model_.GetAlarmSummary(),
      (EventTableModel::AlarmSummary{
          .unacknowledged = 1, .max_severity = scada::kSeverityCritical}));
}

// The Areas sidebar's counts: unacknowledged occurrences attribute to the
// area containing their source, the total spans every area (and sources
// outside all of them), acknowledged events count nowhere — and the active
// area filter does not skew the other areas' counts.
TEST_F(EventAlarmChromeTest, CountsUnacknowledgedByArea) {
  const scada::NodeId area_a{100, scada::NamespaceIndexes::TIT};
  const scada::NodeId area_b{101, scada::NamespaceIndexes::TIT};
  const scada::NodeId in_a{102, scada::NamespaceIndexes::TIT};
  node_service_.Add({.node_id = area_a,
                     .type_definition_id = scada::id::FolderType,
                     .attributes = {.browse_name = "a", .display_name = u"A"}});
  node_service_.Add({.node_id = area_b,
                     .type_definition_id = scada::id::FolderType,
                     .attributes = {.browse_name = "b", .display_name = u"B"}});
  node_service_.Add(
      {.node_id = in_a,
       .type_definition_id = scada::id::FolderType,
       .parent_id = area_a,
       .reference_type_id = scada::id::Organizes,
       .attributes = {.browse_name = "n2", .display_name = u"N2"}});

  // Two pending alarms under area A (one direct, one via containment), one
  // acknowledged under A, and one pending outside every area.
  auto& live = node_event_provider_.current_events_;
  live.try_emplace(
      1, scada::Event{.event_id = 1, .source_node_id = in_a, .message = u"m1"});
  live.try_emplace(
      2,
      scada::Event{.event_id = 2, .source_node_id = area_a, .message = u"m2"});
  historical_event_model_.AddEvent(
      {.event_id = 3, .source_node_id = in_a, .message = u"m3", .acked = true});
  live.try_emplace(
      4, scada::Event{
             .event_id = 4, .source_node_id = node_id_, .message = u"m4"});
  Rebuild();

  const scada::NodeId areas[] = {area_a, area_b};
  EXPECT_EQ(model_.CountUnacknowledgedByArea(areas),
            (EventTableModel::AreaCounts{.total = 3, .per_area = {2, 0}}));

  // Filtering to area B leaves A's count intact.
  model_.AddFilteredItem(area_b);
  EXPECT_EQ(model_.CountUnacknowledgedByArea(areas),
            (EventTableModel::AreaCounts{.total = 3, .per_area = {2, 0}}));
}

// Backlog 869 (decided 2026-10-04): the journal's «Квитировать все»
// acknowledges what the journal shows and nothing a filter hides. A flood of
// critical repeats is shown (collapsed into one row, so every member counts);
// a warning below the severity filter and a critical alarm outside the object
// filter are pending but hidden, and must stay unacknowledged.
TEST_F(EventAlarmChromeTest, AcknowledgeShownSkipsWhatTheFiltersHide) {
  const scada::NodeId other_node{2, scada::NamespaceIndexes::TIT};
  node_service_.Add(
      {.node_id = other_node,
       .type_definition_id = scada::data_items::id::AnalogItemType,
       .attributes = {.browse_name = "n2", .display_name = u"N2"}});

  auto& live = node_event_provider_.current_events_;
  const int flood = events::kAlarmFloodThreshold + 2;
  std::set<scada::EventId> shown_ids;
  for (int i = 0; i < flood; ++i) {
    const auto id = static_cast<scada::EventId>(1 + i);
    live.try_emplace(
        id, scada::Event{.event_id = id,
                         .time = scada::Time{} + std::chrono::seconds(i),
                         .severity = scada::kSeverityCritical,
                         .source_node_id = node_id_,
                         .message = u"trip"});
    shown_ids.insert(id);
  }
  const scada::EventId below_severity = 100;
  live.try_emplace(below_severity,
                   scada::Event{.event_id = below_severity,
                                .severity = scada::kSeverityWarning,
                                .source_node_id = node_id_,
                                .message = u"warn"});
  const scada::EventId other_object = 101;
  live.try_emplace(other_object,
                   scada::Event{.event_id = other_object,
                                .severity = scada::kSeverityCritical,
                                .source_node_id = other_node,
                                .message = u"elsewhere"});

  model_.AddFilteredItem(node_id_);
  model_.SetSeverityMin(scada::kSeverityCritical);
  Rebuild();
  ASSERT_TRUE(model_.grouped());
  ASSERT_EQ(model_.GetRowCount(), 1);
  ASSERT_EQ(model_.group_count_at(0), flood);
  ASSERT_TRUE(model_.CanAcknowledgeShown());

  std::set<scada::EventId> acked;
  EXPECT_CALL(node_event_provider_, AcknowledgeEvent(_))
      .WillRepeatedly([&](scada::EventId id) { acked.insert(id); });
  EXPECT_CALL(node_event_provider_, AcknowledgeAllEvents()).Times(0);

  model_.AcknowledgeShown();

  EXPECT_EQ(acked, shown_ids);
  EXPECT_FALSE(acked.contains(below_severity));
  EXPECT_FALSE(acked.contains(other_object));
}

// The Events pane's «Это окно» scope (docs/client/ux/view-detail-
// consolidation.md, slice 2): only the active view's objects, apart from the
// operator's own object filter; an empty scope lists nothing, and clearing it
// lists everything again.
TEST_F(EventAlarmChromeTest, AScopeListsOnlyTheViewsObjects) {
  const scada::NodeId other_node{2, scada::NamespaceIndexes::TIT};
  node_service_.Add(
      {.node_id = other_node,
       .type_definition_id = scada::data_items::id::AnalogItemType,
       .attributes = {.browse_name = "n2", .display_name = u"N2"}});
  auto& live = node_event_provider_.current_events_;
  live.try_emplace(
      1, scada::Event{
             .event_id = 1, .source_node_id = node_id_, .message = u"in view"});
  live.try_emplace(2, scada::Event{.event_id = 2,
                                   .source_node_id = other_node,
                                   .message = u"elsewhere"});
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 2);

  model_.SetScope(EventTableModel::ItemIds{node_id_});
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 1);
  EXPECT_EQ(model_.GetCellText(0, EventColumnMessage), u"in view");
  EXPECT_TRUE(model_.filter_items().empty())
      << "the scope is not the operator's object filter";

  model_.SetScope(EventTableModel::ItemIds{});
  Rebuild();
  EXPECT_EQ(model_.GetRowCount(), 0) << "a view that shows no object";

  model_.SetScope(std::nullopt);
  Rebuild();
  EXPECT_EQ(model_.GetRowCount(), 2);
}

// With every pending alarm filtered out, the command has nothing to do and
// reports so — the footer's button and the menu item disable on it — even
// though the server still holds unacknowledged alarms.
TEST_F(EventAlarmChromeTest, NothingShownMeansNothingToAcknowledge) {
  node_event_provider_.current_events_.try_emplace(
      1, scada::Event{.event_id = 1,
                      .severity = scada::kSeverityWarning,
                      .source_node_id = node_id_,
                      .message = u"warn"});
  model_.SetSeverityMin(scada::kSeverityCritical);
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 0);

  EXPECT_FALSE(model_.CanAcknowledgeShown());

  EXPECT_CALL(node_event_provider_, AcknowledgeEvent(_)).Times(0);
  model_.AcknowledgeShown();
}

// A historical row's acknowledged flag is a record the journal cannot change,
// so an unacknowledged history row alone does not enable the command.
TEST_F(EventAlarmChromeTest, UnacknowledgedHistoryAloneIsNotAcknowledgeable) {
  historical_event_model_.AddEvent({.event_id = 1,
                                    .severity = scada::kSeverityCritical,
                                    .source_node_id = node_id_,
                                    .message = u"old"});
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 1);
  // Not pending either (backlog 889): nothing here could acknowledge it, so
  // counting it as waiting promised an action that did nothing.
  EXPECT_EQ(model_.GetAlarmSummary().unacknowledged, 0);

  EXPECT_FALSE(model_.CanAcknowledgeShown());
}

// Local events are part of what the journal shows, so they are acknowledged
// with the rest.
TEST_F(EventAlarmChromeTest, AcknowledgeShownIncludesLocalEvents) {
  local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  Rebuild();
  ASSERT_TRUE(model_.CanAcknowledgeShown());

  model_.AcknowledgeShown();

  EXPECT_TRUE(local_events_.events().empty());
  EXPECT_FALSE(model_.CanAcknowledgeShown());
}

// Backlog 1070: an account that may not acknowledge (no Operator role, no
// Configure right) is not offered the server's events — sending them would
// only be refused — and the journal can say that this is why.
TEST_F(EventAlarmChromeTest, ServerEventsNeedTheRightToAcknowledge) {
  may_acknowledge_server_events_ = false;
  node_event_provider_.current_events_.try_emplace(
      1, scada::Event{.event_id = 1,
                      .severity = scada::kSeverityCritical,
                      .source_node_id = node_id_,
                      .message = u"trip"});
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 1);
  ASSERT_TRUE(model_.IsRowPending(0));

  EXPECT_FALSE(model_.IsRowAcknowledgeable(0));
  EXPECT_FALSE(model_.CanAcknowledgeShown());
  EXPECT_TRUE(model_.IsAcknowledgeShownForbidden());

  EXPECT_CALL(node_event_provider_, AcknowledgeEvent(_)).Times(0);
  model_.AcknowledgeShown();
  model_.AcknowledgeRow(0);
}

TEST_F(EventAlarmChromeTest, ServerEventsAreAcknowledgeableWithTheRight) {
  node_event_provider_.current_events_.try_emplace(
      1, scada::Event{.event_id = 1,
                      .severity = scada::kSeverityCritical,
                      .source_node_id = node_id_,
                      .message = u"trip"});
  Rebuild();
  ASSERT_EQ(model_.GetRowCount(), 1);

  EXPECT_TRUE(model_.IsRowAcknowledgeable(0));
  EXPECT_TRUE(model_.CanAcknowledgeShown());
  EXPECT_FALSE(model_.IsAcknowledgeShownForbidden());

  EXPECT_CALL(node_event_provider_, AcknowledgeEvent(1));
  model_.AcknowledgeRow(0);
}

// Local events are the Client's own and acknowledged without the server, so
// they stay acknowledgeable for an account that may not acknowledge.
TEST_F(EventAlarmChromeTest, LocalEventsNeedNoRightToAcknowledge) {
  may_acknowledge_server_events_ = false;
  node_event_provider_.current_events_.try_emplace(
      1, scada::Event{.event_id = 1,
                      .severity = scada::kSeverityCritical,
                      .source_node_id = node_id_,
                      .message = u"trip"});
  local_events_.ReportEvent(LocalEvents::SEV_ERROR, u"comms lost");
  Rebuild();
  ASSERT_TRUE(model_.CanAcknowledgeShown());
  EXPECT_FALSE(model_.IsAcknowledgeShownForbidden());

  EXPECT_CALL(node_event_provider_, AcknowledgeEvent(_)).Times(0);
  model_.AcknowledgeShown();

  EXPECT_TRUE(local_events_.events().empty());
}

// It used to stop the client: the second read found the first one running.
TEST_F(EventFloodGroupingTest, AnotherPeriodCanBePickedWhileLoading) {
  model_.SetTimeRange(scada::RelativeTimeRange::Type::PreviousDay);
  model_.SetTimeRange(scada::RelativeTimeRange::Type::PreviousWeek);
  Drain(executor_);
  EXPECT_FALSE(historical_event_model_.working());
}

// "Previous Day" names another day after midnight; picking it again used to do
// nothing, and the journal had no other way to move on.
TEST_F(EventFloodGroupingTest, PickingARelativePeriodAgainReloadsIt) {
  model_.SetTimeRange(scada::RelativeTimeRange::Type::PreviousDay);
  Drain(executor_);

  EXPECT_CALL(history_service_, HistoryReadEvents(_, _, _, _, _));
  model_.SetTimeRange(scada::RelativeTimeRange::Type::PreviousDay);
  Drain(executor_);
}

// Task 721: the journal's per-arrival and per-paint work must be linear in the
// batch, not in the journal. A flood of thousands of repeats is exactly when
// grouping exists, and it was also when a per-event scan of every row and a
// per-cell walk from row 0 cost the most. These pin the row bookkeeping the
// lookups have to keep right across appends, folds, removals and rebuilds. The
// timings they print are the measurement the entry asked for, not an
// assertion: a loaded machine would fail any threshold worth asserting.
class EventJournalScalingTest : public Test {
 protected:
  EventJournalScalingTest() {
    node_service_.Add(
        {.node_id = node_id_,
         .type_definition_id = scada::data_items::id::AnalogItemType,
         .attributes = {.browse_name = "n1", .display_name = u"N1"}});
    ON_CALL(node_event_provider_, current_events())
        .WillByDefault(ReturnRef(live_));
    ON_CALL(node_event_provider_, AddObserver(_))
        .WillByDefault(
            [this](EventObserver& observer) { observer_ = &observer; });
    current_event_model_.emplace(node_event_provider_);
  }

  EventTableModel& MakeModel(bool current_events) {
    model_.emplace(EventTableModelContext{
        .executor_ = executor_,
        .node_service_ = node_service_,
        .current_event_model_ = *current_event_model_,
        .historical_event_model_ = historical_event_model_,
        .local_event_model_ = local_event_model_,
        .current_events_ = current_events});
    return *model_;
  }

  // Creates `count` live occurrences carrying `message`, each a second apart,
  // and delivers them to the journal in batches of `batch` — the shape of a
  // chattering source arriving over a subscription.
  std::vector<const scada::Event*> Deliver(std::u16string message,
                                           int count,
                                           int batch) {
    std::vector<const scada::Event*> all;
    std::vector<const scada::Event*> pending;
    for (int i = 0; i < count; ++i) {
      const scada::EventId id = next_id_++;
      const scada::Event& event =
          live_
              .try_emplace(id, scada::Event{.event_id = id,
                                            .time = scada::Time{} +
                                                    std::chrono::seconds(id),
                                            .source_node_id = node_id_,
                                            .message = message})
              .first->second;
      all.push_back(&event);
      pending.push_back(&event);
      if (static_cast<int>(pending.size()) == batch) {
        observer_->OnEvents(pending);
        pending.clear();
      }
    }
    if (!pending.empty())
      observer_->OnEvents(pending);
    return all;
  }

  // Acknowledges `events` in batches of `batch`, the way the storage does it:
  // an acknowledged event is *extracted* from the unacknowledged set before
  // the notification, and its pointer dies with that call. Holding the node
  // handles for the duration is what keeps the pointers the journal is handed
  // valid exactly as long as production keeps them.
  void Acknowledge(std::span<const scada::Event* const> events, int batch) {
    std::vector<NodeEventProvider::EventContainer::node_type> extracted;
    std::vector<const scada::Event*> pending;
    auto flush = [&] {
      observer_->OnEvents(pending);
      pending.clear();
      extracted.clear();
    };
    for (const scada::Event* event : events) {
      auto node = live_.extract(event->event_id);
      node.mapped().acked = true;
      node.mapped().acknowledged_time = node.mapped().time;
      pending.push_back(&node.mapped());
      extracted.push_back(std::move(node));
      if (static_cast<int>(pending.size()) == batch)
        flush();
    }
    if (!pending.empty())
      flush();
  }

  static int CountRowsWithMessage(scada::aui::TableModel& model,
                                  std::u16string_view message) {
    int count = 0;
    for (int row = 0; row < model.GetRowCount(); ++row) {
      if (model.GetCellText(row, EventColumnMessage) == message)
        ++count;
    }
    return count;
  }

  static void Report(const char* what,
                     std::chrono::steady_clock::time_point since) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                        std::chrono::steady_clock::now() - since)
                        .count();
    std::cout << "[ timing ] " << what << ": " << ms << " ms" << std::endl;
  }

  TestExecutor executor_;
  StaticNodeService node_service_;
  const scada::NodeId node_id_{1, scada::NamespaceIndexes::TIT};

  NiceMock<MockNodeEventProvider> node_event_provider_;
  EventObserver* observer_ = nullptr;
  std::optional<CurrentEventModel> current_event_model_;
  // Stable event storage, as `NodeEventProvider::current_events()` provides.
  NodeEventProvider::EventContainer live_;
  scada::EventId next_id_ = 1;

  NiceMock<scada::MockHistoryService> history_service_;
  HistoricalEventModel historical_event_model_{executor_, history_service_};
  LocalEvents local_events_;
  LocalEventModel local_event_model_{local_events_};
  std::optional<EventTableModel> model_;
};

// A synthetic flood: hundreds of one-off alarms, then thousands of repeats of
// one alarm arriving in subscription-sized batches, then a slice of them
// acknowledged. Every phase used to scan every row per event.
TEST_F(EventJournalScalingTest, AFloodFoldsAndUnfoldsCorrectlyAtScale) {
  EventTableModel& model = MakeModel(/*current_events=*/false);
  // A month of one-off alarms already in the journal, then a flood of one
  // alarm repeating, then a slice of it acknowledged.
  constexpr int kOneOffs = 5000;
  constexpr int kRepeats = 20000;
  constexpr int kBatch = 50;

  auto since = std::chrono::steady_clock::now();
  for (int i = 0; i < kOneOffs; ++i)
    Deliver(u"alarm " + UtfConvert<char16_t>(std::to_string(i)), 1, 1);
  const std::vector<const scada::Event*> repeats =
      Deliver(u"comms lost", kRepeats, kBatch);
  Report("deliver 5000 one-offs, then 20000 repeats in batches of 50", since);

  ASSERT_TRUE(model.grouped());
  EXPECT_EQ(model.GetRowCount(), kOneOffs + 1);
  EXPECT_EQ(model.GetOccurrenceCount(), kOneOffs + kRepeats);
  EXPECT_EQ(model.GetAlarmSummary().unacknowledged, kOneOffs + kRepeats);
  EXPECT_EQ(CountRowsWithMessage(model, u"comms lost"), 0);  // folded: "×3000"
  EXPECT_EQ(CountRowsWithMessage(
                model, events::FormatGroupedMessage(u"comms lost", kRepeats)),
            1);

  // Every occurrence is reachable through the expanded (export) view, and a
  // walk of it is a walk, not a quadratic scan.
  since = std::chrono::steady_clock::now();
  ExpandedEventModel expanded{model};
  ASSERT_EQ(expanded.GetRowCount(), kOneOffs + kRepeats);
  EXPECT_EQ(CountRowsWithMessage(expanded, u"comms lost"), kRepeats);
  Report("walk 25000 expanded rows", since);

  // Acknowledging a slice moves those occurrences into the history — the
  // journal keeps them, the backlog drops by exactly the slice.
  since = std::chrono::steady_clock::now();
  constexpr int kAcked = 2000;
  Acknowledge(std::span{repeats}.first(kAcked), kBatch);
  Report("acknowledge 2000 repeats in batches of 50", since);

  EXPECT_EQ(model.GetAlarmSummary().unacknowledged,
            kOneOffs + kRepeats - kAcked);
  EXPECT_EQ(model.GetOccurrenceCount(), kOneOffs + kRepeats);
  EXPECT_EQ(expanded.GetRowCount(), kOneOffs + kRepeats);
}

// The flood threshold is judged on a running tally rather than on a walk of
// every row and every folded repeat (task 739), so the tally and the walk must
// not be able to drift apart. `GetAlarmSummary()` still walks and is therefore
// an independent second opinion; this asserts they agree after every shape of
// mutation the journal has.
//
// The acknowledgement leg is the one that matters. `Acknowledge()` reproduces
// what the storage does — flip `acked`, *then* notify — so an occurrence
// reaching the removal paths is already acknowledged. A tally that decremented
// by asking the departing event would never fire and would drift upward,
// silently keeping the journal grouped after the flood had been worked off.
TEST_F(EventJournalScalingTest, TheUnacknowledgedTallyTracksTheWalk) {
  EventTableModel& model = MakeModel(/*current_events=*/false);

  auto agrees = [&model](const char* phase) {
    EXPECT_EQ(model.CountUnacknowledged(),
              model.GetAlarmSummary().unacknowledged)
        << "tally drifted from the walk after: " << phase;
  };

  agrees("an empty journal");

  // Below the threshold: one row per alarm, no folding.
  const std::vector<const scada::Event*> few = Deliver(u"low water", 3, 1);
  ASSERT_FALSE(model.grouped());
  EXPECT_EQ(model.CountUnacknowledged(), 3);
  agrees("three ungrouped arrivals");

  // Crossing the threshold rebuilds the journal grouped, which recomputes the
  // tally wholesale rather than maintaining it.
  const std::vector<const scada::Event*> flood = Deliver(u"comms lost", 30, 5);
  ASSERT_TRUE(model.grouped());
  EXPECT_EQ(model.CountUnacknowledged(), 33);
  agrees("a flood that regrouped the journal");

  // Arrivals now fold into an existing group rather than adding rows.
  const std::vector<const scada::Event*> folded = Deliver(u"comms lost", 10, 5);
  EXPECT_EQ(model.CountUnacknowledged(), 43);
  agrees("arrivals folded into a group");

  // A different alarm mid-flood takes a row of its own.
  Deliver(u"breaker open", 1, 1);
  agrees("a one-off arriving mid-flood");

  // Acknowledging part of a group: the row survives, minus those occurrences.
  Acknowledge(std::span{flood}.first(10), 5);
  agrees("part of a group acknowledged");

  // Acknowledging a whole ungrouped alarm removes its row outright.
  Acknowledge(few, 1);
  agrees("whole rows acknowledged");

  // Working the backlog below the threshold expands the rows again — another
  // wholesale rebuild, from the other direction. Only the one-off is left
  // standing, so this is comfortably under kAlarmFloodThreshold.
  Acknowledge(std::span{flood}.subspan(10), 5);
  Acknowledge(folded, 5);
  EXPECT_EQ(model.CountUnacknowledged(), 1);
  EXPECT_FALSE(model.grouped());
  agrees("the flood worked off and the rows expanded");

  // And the filters, which rebuild from the source models rather than from
  // the rows.
  model.SetSeverityMin(scada::kSeverityCritical);
  agrees("a severity filter that empties the journal");
  model.SetSeverityMin(0);
  agrees("the severity filter cleared");
  model.SetUnacknowledgedOnly(true);
  agrees("the unacknowledged-only filter");
}

// Row lookups must follow rows as they move: after a removal in the middle,
// an update to a later event has to reach the row it now occupies. A stale
// lookup would repaint the wrong row or, worse, index past the end.
TEST_F(EventJournalScalingTest, RowLookupsFollowRemovals) {
  EventTableModel& model = MakeModel(/*current_events=*/true);
  scada::aui::RecordingTableModelObserver observer{model};

  const std::vector<const scada::Event*> a = Deliver(u"A", 1, 1);
  const std::vector<const scada::Event*> b = Deliver(u"B", 1, 1);
  const std::vector<const scada::Event*> c = Deliver(u"C", 1, 1);
  ASSERT_EQ(model.GetRowCount(), 3);
  ASSERT_EQ(&model.event_at(2), c.front());

  // The live surface drops an acknowledged row outright.
  Acknowledge(b, 1);
  ASSERT_EQ(model.GetRowCount(), 2);
  ASSERT_EQ(&model.event_at(1), c.front());
  EXPECT_EQ(ExpandedEventModel{model}.GetRowCount(), 2);

  // An update to C now lands on row 1, where C moved to.
  observer.items_changed.clear();
  observer_->OnEvents(c);
  EXPECT_THAT(observer.items_changed, ElementsAre(Pair(1, 1)));

  // And an update to A still lands on row 0.
  observer.items_changed.clear();
  observer_->OnEvents(a);
  EXPECT_THAT(observer.items_changed, ElementsAre(Pair(0, 1)));

  // A new arrival appends after the survivors.
  observer.items_added.clear();
  Deliver(u"D", 1, 1);
  EXPECT_THAT(observer.items_added, ElementsAre(Pair(2, 1)));
  EXPECT_EQ(ExpandedEventModel{model}.GetRowCount(), 3);
}

// A view queries the model from inside its own change notifications — Qt asks
// for a row count within beginInsertRows — and a rebuild notifies before it
// swaps the rows in. A lookup table rebuilt at that moment describes the rows
// that are going away, so it must not survive the swap.
TEST_F(EventJournalScalingTest, AQueryDuringANotificationDoesNotStaleTheIndex) {
  EventTableModel& model = MakeModel(/*current_events=*/false);

  // Every notification asks the model what it holds, the way a view does.
  std::vector<boost::signals2::scoped_connection> probes;
  auto probe = [&model](int, int) {
    ExpandedEventModel{model}.GetRowCount();
    if (model.GetRowCount() > 0)
      model.GetCellText(0, EventColumnMessage);
  };
  probes.push_back(model.SubscribeItemsAdding(probe));
  probes.push_back(model.SubscribeItemsAdded(probe));
  probes.push_back(model.SubscribeItemsRemoving(probe));
  probes.push_back(model.SubscribeItemsRemoved(probe));

  const int count = events::kAlarmFloodThreshold + 4;
  const std::vector<const scada::Event*> wave =
      Deliver(u"comms lost", count, 3);
  ASSERT_TRUE(model.grouped());

  // A regroup notifies around the swap; the probe runs inside it.
  Acknowledge(std::span{wave}.first(count - 1), 3);
  ASSERT_FALSE(model.grouped());

  // The journal still holds every occurrence, and every one of them still
  // resolves to the row it is actually in.
  ExpandedEventModel expanded{model};
  EXPECT_EQ(expanded.GetRowCount(), count);
  EXPECT_EQ(model.GetOccurrenceCount(), count);
  EXPECT_EQ(CountRowsWithMessage(expanded, u"comms lost"), count);
  EXPECT_EQ(model.GetAlarmSummary().unacknowledged, 1);

  // A further arrival folds into the surviving live row rather than being
  // filed against a row index that no longer means what it did.
  Deliver(u"comms lost", 1, 1);
  EXPECT_EQ(model.GetOccurrenceCount(), count + 1);
  EXPECT_EQ(ExpandedEventModel{model}.GetRowCount(), count + 1);
}

// The alarm-group lookup must survive a rebuild in either direction: a flood
// that is worked off and then returns folds into a fresh live group, never
// into the historical row the earlier occurrences retired to.
TEST_F(EventJournalScalingTest, GroupLookupsSurviveRegrouping) {
  EventTableModel& model = MakeModel(/*current_events=*/false);

  const std::vector<const scada::Event*> first_wave =
      Deliver(u"comms lost", events::kAlarmFloodThreshold + 10, 5);
  Deliver(u"transformer overheating", 1, 1);
  ASSERT_TRUE(model.grouped());
  ASSERT_EQ(model.GetRowCount(), 2);

  // Worked off: the backlog leaves flood and the rows expand again.
  Acknowledge(first_wave, 5);
  ASSERT_FALSE(model.grouped());
  EXPECT_EQ(model.GetAlarmSummary().unacknowledged, 1);
  EXPECT_EQ(model.GetRowCount(), static_cast<int>(first_wave.size()) + 1);

  // The flood returns: the new occurrences fold into one live row, and the
  // acknowledged history keeps its own rows.
  const int second_wave_count = events::kAlarmFloodThreshold + 5;
  Deliver(u"comms lost", second_wave_count, 5);
  ASSERT_TRUE(model.grouped());

  int live_groups = 0;
  int historical_groups = 0;
  for (int row = 0; row < model.GetRowCount(); ++row) {
    const std::u16string message = model.GetCellText(row, EventColumnMessage);
    if (message ==
        events::FormatGroupedMessage(u"comms lost", second_wave_count)) {
      EXPECT_EQ(model.event_type_at(row), EventTableModel::CURRENT_EVENT);
      ++live_groups;
    } else if (message ==
               events::FormatGroupedMessage(
                   u"comms lost", static_cast<int>(first_wave.size()))) {
      EXPECT_EQ(model.event_type_at(row), EventTableModel::HISTORICAL_EVENT);
      ++historical_groups;
    }
  }
  EXPECT_EQ(live_groups, 1);
  EXPECT_EQ(historical_groups, 1);
  EXPECT_EQ(model.GetAlarmSummary().unacknowledged, second_wave_count + 1);
}
