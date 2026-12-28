#pragma once

#include "base/any_executor.h"
#include "base/lifetime.h"

#include "aui/models/table_model.h"
#include "base/any_executor_timer.h"
#include "events/event_grouping.h"
#include "events/event_statistics.h"
#include "node_service/node_ref.h"
#include "scada/date_time_range.h"

#include <boost/signals2/connection.hpp>
#include <boost/signals2/signal.hpp>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <unordered_map>
#include <utility>
#include <vector>

class CurrentEventModel;
class HistoricalEventModel;
class LocalEventModel;
class NodeService;
namespace scada {
struct RelativeTimeRange;
}

enum EventColumnId {
  EventColumnSeverity,
  EventColumnTime,
  EventColumnItem,
  EventColumnValue,
  EventColumnMessage,
  EventColumnUser,
  EventColumnAckUser,
  EventColumnAckTime,
  // Reshell-only leading unacknowledged marker: a severity-coloured dot on
  // every row whose alarm is still pending, so the actionable rows read at a
  // glance (colour + shape, in addition to the "— pending —" cell). Appended
  // so existing column ids in saved state stay stable; shown first in the
  // view only under the opt-in token theme.
  EventColumnUnacked,
  // The row's ISA-18.2 alarm state in words (events/alarm_state.h): active or
  // returned to normal, acknowledged or not, or a plain event (backlog 1117).
  // Appended for the same reason as the marker above.
  EventColumnState,
  // The Audit log's reading of an audit event (events/audit_entry.h): the
  // action in words, what it was done to, and whether it took effect (backlog
  // 1127). Appended for the same reason as the marker above.
  EventColumnAuditAction,
  EventColumnAuditObject,
  EventColumnAuditResult,
  EventColumnCount
};

struct EventTableModelContext {
  // The executor is used for delayed update timer.
  const AnyExecutor executor_;
  NodeService& node_service_;
  CurrentEventModel& current_event_model_;
  HistoricalEventModel& historical_event_model_;
  LocalEventModel& local_event_model_;
  // If true, then show only current events. No historical events are shown.
  const bool current_events_ = true;
  // Whether the user may acknowledge the server's (current) events, asked at
  // the moment of acknowledging (CanAcknowledgeEvents, backlog 1070). Local
  // events are the Client's own and stay acknowledgeable whatever this says.
  // Unset means allowed.
  std::function<bool()> can_acknowledge_server_events_;
};

class EventTableModel : public scada::aui::TableModel,
                        private EventTableModelContext {
 public:
  enum EventType { CURRENT_EVENT, HISTORICAL_EVENT, LOCAL_EVENT };

  using ItemIds = std::set<scada::NodeId>;

  explicit EventTableModel(EventTableModelContext&& context);
  virtual ~EventTableModel();

  // Limits the rows to events raised by `scope` or by nodes beneath them,
  // apart from the operator's own object filter (filter_items). The Events
  // pane sets it to the active view's objects for its «Это окно» (this view)
  // scope; nullopt — the default — lists everything the other filters pass.
  // An empty set lists nothing: the view shows no object.
  void SetScope(std::optional<ItemIds> scope);
  const std::optional<ItemIds>& scope() const SCADA_LIFETIME_BOUND {
    return scope_node_ids_;
  }

  void Init(const scada::RelativeTimeRange& range, ItemIds filter_items);

  bool current_events() const { return current_events_; }

  // Whether an occurrence of `type` is waiting to be acknowledged here. A
  // historical row never is, whatever its record says: the journal cannot
  // acknowledge history (`AckEvent` ignores it), and an alarm that is still
  // pending is shown by its live row, which replaces the history copy. So an
  // unacknowledged history record has no live counterpart to act on, and
  // marking it pending offered a double-click that did nothing (backlog 889).
  static bool IsPending(EventType type, const scada::Event& event) {
    return !event.acked && type != HISTORICAL_EVENT;
  }
  bool IsRowPending(int row) const {
    return IsPending(rows_[row].type, *rows_[row].event);
  }
  // Pending, and of a kind the user may acknowledge: a current event needs
  // the server's permission (`can_acknowledge_server_events_`), a local one
  // does not.
  bool IsRowAcknowledgeable(int row) const {
    return IsRowPending(row) && MayAcknowledge(rows_[row].type);
  }

  EventType event_type_at(int row) const { return rows_[row].type; }
  const scada::Event& event_at(int row) const SCADA_LIFETIME_BOUND {
    return *rows_[row].event;
  }
  // True while the historical journal's request is running, or while the
  // current journal is acknowledging.
  bool working() const;

  // Fired whenever working() may have changed.
  boost::signals2::signal<void()> on_working_changed;

  // Fired after the rows are filtered anew, as after any filter change.
  boost::signals2::signal<void()> on_refiltered;

  const scada::RelativeTimeRange& time_range() const;
  void SetTimeRange(const scada::RelativeTimeRange& range);
  // The bounds the journal shows at `now` (TimeModel::GetShownTimeRange).
  scada::TimeRange GetShownTimeRange(scada::Time now) const;

  unsigned severity_min() const { return severity_min_; }
  void SetSeverityMin(unsigned severity);

  // When set, the journal hides already-acknowledged events, leaving only the
  // actionable (unacknowledged) ones — the active-alarm surface. No effect on
  // the current-events surface, which is unacknowledged by construction.
  bool unacknowledged_only() const { return unacknowledged_only_; }
  void SetUnacknowledgedOnly(bool value);

  // When set, the journal shows ONLY the audit trail — the AuditEventType
  // subtree (see events/audit_events.h). This is what makes an Audit log view
  // possible: the same journal, scoped to the events that record who did what.
  // When clear (every other journal), the audit trail is hidden instead, so
  // the two never overlap and the trail stays behind the Audit log's gate.
  //
  // Either way it is a filter over what was fetched, not a narrowing of the
  // fetch.
  bool audit_only() const { return audit_only_; }
  void SetAuditOnly(bool value);

  // Text the journal's message must contain to be shown — the journal's search
  // box. Matched case-blind over both of the client's alphabets
  // (FoldForSearch), as a substring of the event's message. Empty shows every
  // message. Like the other filters it narrows what was fetched, not the
  // fetch, so it applies to the current and local rows as well.
  const std::u16string& text_filter() const SCADA_LIFETIME_BOUND {
    return text_filter_;
  }
  void SetTextFilter(std::u16string_view text);

  const ItemIds& filter_items() const SCADA_LIFETIME_BOUND {
    return filter_node_ids_;
  }
  bool AddFilteredItem(const scada::NodeId& item);
  bool RemoveFilteredItem(const scada::NodeId& item);

  void Update();
  void LockUpdate();
  void UnlockUpdate();
  bool IsUpdateLocked() const { return lock_update_; }

  // Acknowledges the alarms at `rows` — every occurrence collapsed into them
  // when the rows are flood groups, so acknowledging a collapsed row never
  // leaves hidden unacknowledged alarms behind.
  //
  // Takes the whole selection at once because acknowledging notifies, and a
  // notification can remove rows or regroup them wholesale: indices resolved
  // before the first acknowledgement are stale by the second, which would
  // acknowledge alarms the operator never selected.
  void AcknowledgeRows(std::span<const int> rows);
  void AcknowledgeRow(int row) { AcknowledgeRows({&row, 1}); }

  // Acknowledges every alarm the journal currently shows — the rows that pass
  // its zone, minimum-severity, object and unacknowledged-only filters, with
  // every occurrence collapsed into a flood group counted as shown. This is
  // the journal's «Квитировать все»: an operator acknowledges only what they
  // can see, never an alarm a filter hides (backlog 869, decided 2026-10-04).
  void AcknowledgeShown();

  // One live occurrence to acknowledge, identified by event id rather than row
  // so it survives the regrouping an acknowledgement notification causes.
  struct AcknowledgeTarget {
    EventType type;
    scada::EventId event_id;
  };

  // Every unacknowledged live occurrence the journal shows and the user may
  // acknowledge — what AcknowledgeShown() acknowledges, in the same filter
  // scope. Its size is the count the journal's confirmation names
  // (backlog 1119).
  std::vector<AcknowledgeTarget> GetShownAcknowledgeTargets() const;

  // Acknowledges exactly `targets` — the occurrences the operator was asked
  // about, never one that arrived while the question was open (backlog 1119).
  void AcknowledgeTargets(std::span<const AcknowledgeTarget> targets);

  // Whether AcknowledgeShown() has anything to do: a shown live (current or
  // local) occurrence is unacknowledged. A historical row's acknowledged flag
  // is a record, not something the journal can change, so an unacknowledged
  // historical row alone does not count.
  bool CanAcknowledgeShown() const;

  // Whether something shown is waiting to be acknowledged but the user may not
  // acknowledge it — the reason CanAcknowledgeShown() is false, when it is.
  bool IsAcknowledgeShownForbidden() const;

  // Whether the journal's historical rows are currently collapsed into flood
  // groups. Decided by the model itself on each rebuild (see
  // kAlarmFloodThreshold), not set by the caller: the journal groups exactly
  // while the operator is buried. The live (current/local) rows never group —
  // see the note in RefilterNow().
  bool grouped() const { return grouped_; }

  // The displayed alarm backlog, for the journal's footer summary: how many
  // unacknowledged occurrences are on display (counting every member of a
  // collapsed row) and the highest raw severity among them (0 when none).
  struct AlarmSummary {
    int unacknowledged = 0;
    unsigned max_severity = 0;

    bool operator==(const AlarmSummary&) const = default;
  };
  AlarmSummary GetAlarmSummary() const;

  // The `unacknowledged` half of GetAlarmSummary(), in O(1): counted as the
  // journal changes rather than by walking every row and every folded repeat.
  // This is the signal the flood threshold is judged on, and it is asked for on
  // every notification — see RegroupIfFloodChanged(). GetAlarmSummary() still
  // walks, because a maximum severity cannot be maintained incrementally, and
  // the two agreeing is pinned by
  // EventJournalScalingTest.TheUnacknowledgedTallyTracksTheWalk.
  int CountUnacknowledged() const { return unacked_count_; }

  // Unacknowledged counts for the journal's Areas sidebar: the overall count
  // plus one count per entry of `areas` (an event belongs to an area when its
  // source or any containing node is that area). Ignores the active area
  // filter — the sidebar's counts stay meaningful for every area while one
  // of them is filtering the rows — but respects the severity and
  // unacknowledged-only filters, so each count matches what selecting that
  // area would show.
  struct AreaCounts {
    int total = 0;
    std::vector<int> per_area;

    bool operator==(const AreaCounts&) const = default;
  };
  AreaCounts CountUnacknowledgedByArea(
      std::span<const scada::NodeId> areas) const;

  // Occurrences collapsed into `row`, 1 when it stands for a single event.
  int group_count_at(int row) const;

  // Every occurrence the journal is holding, counting each member of a
  // collapsed row separately — what the rows would number if nothing were
  // grouped.
  int GetOccurrenceCount() const;

  // Renders `cell` for the `cell.row`-th *occurrence* in row order, expanding
  // collapsed rows back into one entry each. This is what a record of the
  // journal should contain — an export or a printout is evidence of what
  // happened, not of how the display chose to fold it — so those paths read
  // here rather than through GetCell().
  void GetOccurrenceCell(scada::aui::TableCell& cell);

  // One sample per occurrence the journal shows — every filter applied, each
  // member of a collapsed row on its own — for its statistics
  // (events/event_statistics.h).
  std::vector<events::EventStatisticsSample> GetStatisticsSamples() const;

  void CancelRequest();

  std::u16string MakeTitle() const;

  // aui::TableModel
  virtual int GetRowCount() override;
  virtual void GetCell(scada::aui::TableCell& cell) override;
  // The Item column's full path: the view elides it in the middle (backlog
  // 1126), so the tooltip is where the part it dropped can be read.
  virtual std::u16string GetTooltip(int row, int column_id) override;
  virtual int CompareCells(int row1, int row2, int column_id) override;

 private:
  // Whether the user may acknowledge events of `type`: always for a local
  // event, by `can_acknowledge_server_events_` for a current one, never for a
  // historical record.
  bool MayAcknowledge(EventType type) const;

  void AddRows(EventType type, std::span<const scada::Event* const> events);
  void RemoveRows(int first, int count);
  int FindRow(const scada::Event& event) const;

  // Row holding `event` — as its representative or as one of its collapsed
  // repeats — or -1 when no row holds it.
  int FindOccurrenceRow(const scada::Event& event) const;

  // Row of `type` whose alarm `event` is another occurrence of, or -1. Only
  // consulted while grouped.
  int FindAlarmGroupRow(EventType type, const scada::Event& event) const;

  // Drops one occurrence from a collapsed row, promoting the newest remaining
  // occurrence when the dropped one was on display. Returns false when `event`
  // was the row's only occurrence, leaving the row untouched for the caller to
  // remove or convert.
  bool RemoveOccurrence(int index, const scada::Event& event);

  // Moves `event` into the journal's history and folds it into the historical
  // rows. Used when a live group survives losing one occurrence to
  // acknowledgement: the storage pointer dies with the notification, so the
  // occurrence must be copied to keep it in the journal.
  void MoveOccurrenceToHistory(const scada::Event& event);

  // Recounts row `index` and folds the difference into `unacked_count_`. Call
  // after any change to what that row holds.
  //
  // The difference is taken against the row's *stored* count rather than
  // recomputed from the departing event, and that is the point: the storage
  // flips an event's `acked` before it notifies, so an occurrence being
  // removed here is already acknowledged and asking it would never decrement.
  // The stored count predates the flip, and a recount of what remains is
  // self-healing if anything else drifted.
  void RecountRowUnacked(int index);

  // Sums the rows' counts into `unacked_count_`. Only for a wholesale rebuild,
  // which is O(rows) anyway.
  void RecountAllUnacked();

  // Rebuilds when the backlog has crossed the flood threshold in either
  // direction, so rows collapse as a flood starts and expand once it is worked
  // off.
  void RegroupIfFloodChanged();

  // TODO: Remove this method. Keep only `OnCurrentEvents()`.
  void AckRows(int first, int count);

  // Acknowledges one live occurrence; a historical one is a no-op.
  void AckEvent(EventType type, scada::EventId event_id);

  bool IsEventShown(const scada::Event& event) const;

  // IsEventShown split so the sidebar counting can apply every filter except
  // the area one.
  bool PassesFilters(const scada::Event& event, bool include_area_filter) const;
  // The event's source, or any node containing it, is one of `areas`.
  bool IsUnderAnyOf(const scada::Event& event, const ItemIds& areas) const;

  void RefilterNow();
  void Refilter();

  void UpdateAffectedRows(const scada::NodeId& node_id);

  void OnCurrentEvents(std::span<const scada::Event* const> events);
  void OnLocalEvent(const scada::Event& event);

  void OnNodeSemanticChanged(const scada::NodeId& node_id);
  void OnModelChanged(const scada::ModelChangeEvent& event);

  // Filter.
  unsigned severity_min_ = 0;
  bool unacknowledged_only_ = false;
  bool audit_only_ = false;
  // As typed, for the search box and the saved window; and folded once, for
  // matching.
  std::u16string text_filter_;
  std::u16string folded_text_filter_;
  ItemIds filter_node_ids_;
  // See SetScope; nullopt when the rows are not scoped.
  std::optional<ItemIds> scope_node_ids_;

  // Rows displayed in grid.
  struct Row {
    Row(EventType type, const scada::Event& event)
        : type(type), event(&event), unacked(IsPending(type, event) ? 1 : 0) {}

    void Update(NodeService& node_service);
    bool IsAffected(const scada::NodeId& node_id) const;

    // Recomputes `unacked` from what the row currently holds. Call after
    // changing `event` or `repeats`; the constructor covers a fresh row.
    void RecountUnacked();

    EventType type;
    const scada::Event* event;
    // Further occurrences of the same alarm collapsed into this row (flood
    // grouping); empty when the row stands for a single event.
    std::vector<const scada::Event*> repeats;
    // Unacknowledged occurrences this row holds — its representative plus its
    // repeats. Kept per row so a mutation costs a recount of the one row it
    // touched instead of a walk of the journal (task 739).
    int unacked = 0;
    NodeRef node;
    NodeRef user;
    NodeRef acknowledged_user;
  };

  using Rows = std::vector<Row>;
  Rows rows_;

  // Appends `events` to `rows`: one row each, or — when `grouped` — one row per
  // collapsed alarm group.
  // Renders `cell` from `event` as it appears in `row`. `group_count` is the
  // occurrence count to show (1 when the event is being rendered on its own).
  void GetEventCell(const Row& row,
                    const scada::Event& event,
                    int group_count,
                    scada::aui::TableCell& cell) const;

  // The Audit log's Object cell: the account or role the audited call named,
  // then — for a call made on a Role — the role it joined or left
  // («ivanov → Operator»). With no named subject, the source node alone.
  std::u16string GetAuditObject(const Row& row,
                                const scada::Event& event) const;

  // The row and the event behind the `index`-th occurrence, in row order.
  std::pair<const Row*, const scada::Event*> OccurrenceAt(int index) const;

  void AppendRows(Rows& rows,
                  EventType type,
                  std::span<const scada::Event* const> events,
                  bool grouped) const;

  // Set on rebuild when the unacknowledged backlog constitutes a flood; applies
  // to the historical rows only.
  bool grouped_ = false;

  // Running sum of the rows' `unacked`, maintained by every path that changes
  // what a row holds. Not lazily cached like the lookup tables below: a lazy
  // cache would be invalidated by the very mutation that precedes each
  // RegroupIfFloodChanged() call and so would be recomputed every time, which
  // is the walk this replaces.
  int unacked_count_ = 0;

  bool lock_update_ = false;
  bool pending_update_ = false;

  // Lookup tables over `rows_` (task 721). Each is rebuilt from `rows_` on
  // demand after a change that moves rows or swaps the pointers a row holds,
  // and extended in place by the paths that only append or fold — which is
  // what keeps a flood linear: k arrivals cost one rebuild plus k lookups
  // rather than k scans of the journal. A removal invalidates rather than
  // patches, because every row behind it shifts; removals arrive in
  // operator-sized batches, arrivals in flood-sized ones.
  //
  // Every event pointer a row holds — its representative and its repeats —
  // to the row's index. Answers FindRow() and FindOccurrenceRow().
  mutable std::unordered_map<const scada::Event*, int> occurrence_rows_;
  // The first row of each (type, alarm), which is what FindAlarmGroupRow()
  // answers; only consulted while grouped.
  using AlarmGroupKey = std::pair<EventType, events::AlarmKey>;
  mutable std::map<AlarmGroupKey, int> alarm_group_rows_;
  mutable bool row_index_valid_ = false;
  // `occurrence_offsets_[i]` is the number of occurrences held by rows
  // `[0, i)`, so the back is the total and OccurrenceAt() is a binary search
  // rather than a walk from row 0 — the expanded (export) view asks per cell.
  mutable std::vector<int> occurrence_offsets_;
  mutable bool occurrence_offsets_valid_ = false;

  void EnsureRowIndex() const;
  void EnsureOccurrenceOffsets() const;
  // Registers the pointers row `index` holds; for a row just appended.
  void IndexRow(int index) const;
  void InvalidateRowIndex() { row_index_valid_ = false; }
  void InvalidateOccurrenceOffsets() { occurrence_offsets_valid_ = false; }

  AnyExecutorTimer refilter_delay_timer_{executor_};

  std::vector<boost::signals2::scoped_connection> connections_;
};
