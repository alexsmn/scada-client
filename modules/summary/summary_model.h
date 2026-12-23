#pragma once

#include "base/any_executor.h"
#include "base/cancelation.h"
#include "base/lifetime.h"

#include "aui/models/grid_model.h"
#include "base/boost_log.h"
#include "base/time/time.h"
#include "common/node_state.h"
#include "controller/contents_model.h"
#include "controller/period_comparison.h"
#include "controller/time_model.h"
#include "export/export_model.h"
#include "node_service/node_ref.h"
#include "scada/aggregate_filter.h"
#include "scada/date_time.h"

#include <functional>
#include <memory>
#include <optional>

namespace scada {
class DataValue;
}

class NodeService;
class TimedDataService;
class TimedDataSpec;
class WindowDefinition;

struct SummaryModelContext {
  AnyExecutor executor_;
  // The node service is only used when adding contained items.
  NodeService& node_service_;
  TimedDataService& timed_data_service_;
};

class SummaryModel : private SummaryModelContext,
                     public scada::aui::GridModel,
                     public ContentsModel,
                     public TimeModel,
                     public ExportModel {
 public:
  explicit SummaryModel(SummaryModelContext&& context);
  ~SummaryModel();

  const scada::RelativeTimeRange& time_range() const SCADA_LIFETIME_BOUND {
    return time_range_;
  }

  scada::Duration interval() const { return aggregate_filter_.interval; }
  void SetInterval(scada::Duration interval);

  const scada::NodeId& aggregate_type() const {
    return aggregate_filter_.aggregate_type;
  }
  // Choosing an aggregate turns consumption off.
  void SetAggregateType(scada::NodeId aggregate_type);

  // Whether the cells show a cumulative counter's consumption per interval
  // (ComputeConsumption) rather than an aggregate. Computed here from the Last
  // aggregate, which every Server supports, plus one interval before the
  // period to measure the first row from.
  bool consumption() const { return consumption_; }
  void SetConsumption();

  // Comparing adds, after each item's column, a column of the same item over
  // the window comparison_shift() earlier, same function and interval. The
  // added columns are not items: they are not saved as items, deleting one
  // deletes its item, and they come back with the comparison.
  PeriodComparison comparison() const { return comparison_; }
  void SetComparison(PeriodComparison comparison);
  // How far back the comparison columns read; zero for kNone.
  scada::Duration comparison_shift() const;
  // Whether `column` is a comparison column rather than an item's own.
  bool IsComparisonColumn(int column) const;

  void SetParams(const scada::RelativeTimeRange& time_range,
                 scada::AggregateFilter aggregate_filter);

  // Adds a column and returns its index, or -1 when the summary already holds
  // kMaxColumnCount columns; the refusal is counted in dropped_column_count().
  int AddColumn(std::string formula);
  void DeleteColumn(int index);
  int FindColumn(const scada::NodeId& node_id, int starting_index = 0) const;

  void Load(const WindowDefinition& definition);
  void Save(WindowDefinition& definition);

  scada::aui::HeaderModel& row_model();
  scada::aui::HeaderModel& column_model();

  TimedDataService& timed_data_service() { return timed_data_service_; }

  scada::DataValue GetDataValue(int row, int column) const;
  const TimedDataSpec& timed_data(int column) const;

  scada::Time GetRowTime(int row) const;

  // When the period needs more rows than the summary holds, the time its last
  // row ends at; nullopt when the whole period fits. The cap used to cut the
  // period silently (backlog 871).
  std::optional<scada::Time> truncated_at() const {
    return truncated_ ? std::optional{end_time_} : std::nullopt;
  }

  // How many columns the column cap has refused since the summary was opened:
  // items added past it, or saved items a reopen could not restore. Both used
  // to vanish without a word (backlog 962).
  size_t dropped_column_count() const { return dropped_column_count_; }

  // Called after the period, the interval or the dropped-column count
  // changes, so a view can show or hide its notice.
  std::function<void()> notice_changed_handler;
  int GetRowForTime(scada::Time time) const;

  // aui::GridModel
  virtual void GetCell(scada::aui::GridCell& cell) override;

  // ContentsModel
  virtual void AddContainedItem(const scada::NodeId& node_id,
                                unsigned flags) override;
  virtual void RemoveContainedItem(const scada::NodeId& node_id) override;
  virtual NodeIdSet GetContainedItems() const override;

  // TimeModel
  virtual scada::RelativeTimeRange GetTimeRange() const override;
  virtual void SetTimeRange(
      const scada::RelativeTimeRange& time_range) override;
  virtual scada::TimeRange GetShownTimeRange(scada::Time now) const override;

  // ExportModel
  virtual ExportData GetExportData() override;
  virtual std::u16string GetExportDescription() override;

  static bool IsCustomUnits(const scada::NodeId& aggregation_id);

  // The sentence a view and a printout show when the row cap cut the period.
  static std::u16string TruncationNotice(scada::Time cut);

  // The sentence a view shows when the column cap refused |dropped| items.
  static std::u16string ColumnLimitNotice(size_t dropped);

  // Everything the view's notice says now, or empty when it has nothing.
  std::u16string GetNotice() const;

  // What a cell holds — «Среднее», «Последнее» — in the Aggregation menu's
  // words, for the grid's corner (UX audit 2026-11-25, item 5.2).
  std::u16string GetAggregateCaption() const;

  // Whether the Server this summary reads from computes `aggregation_id` as
  // 2.6 defines it. Time Average and Time Integral do not on a Server before
  // 2.6 -- the first is missing there and the second is a plain sum, not an
  // integral (backlog 1015) -- so this summary's cells for them would be empty
  // or wrong. False until the Server has been asked.
  bool IsAggregateUnsupported() const;

  // Whether the cells are left blank: the aggregate is unsupported, or it
  // depends on the Server's version and the Server has not answered yet
  // (backlog 1029). Unlike IsAggregateUnsupported, true while pending -- the
  // notice says nothing until there is something to say, but no value a
  // 2.5.7 Server may have computed wrongly is shown, printed or exported.
  bool IsAggregateWithheld() const;

  // The aggregates whose 2.6 meaning a 2.5.7 Server lacks.
  static bool RequiresServer26(const scada::NodeId& aggregation_id);

  // The aggregates a Server before 2.6 computes, but not as 2.6 does: it
  // counts Bad samples into Average, Minimum, Maximum and Count, and seeds
  // Maximum so that an interval of negative values reads about 0 (fixed in
  // c89d3208a, `common/common/aggregation.cpp`; backlog 1071). Their cells are
  // shown
  // -- most intervals are right -- but the notice says they may be wrong.
  static bool UnreliableBeforeServer26(const scada::NodeId& aggregation_id);

  // Whether the Server is known to be from before 2.6 and the chosen
  // aggregate is one it computes unreliably. False until the Server answers.
  bool IsAggregateUnreliable() const;

 private:
  class Column;
  class ColumnModel;
  class RowModel;

  void OnCellChanged(int column, int row);
  void OnColumnChanged(int column);
  // Prefixes an arrow and takes the severity colour when `data_value` lies
  // beyond one of the column signal's limits.
  void MarkLimitBreach(const Column& column,
                       const scada::DataValue& data_value,
                       scada::aui::GridCell& cell) const;
  void OnColumnTitleChanged(int column);

  // Asks the Server whether it is from before 2.6, when the chosen aggregate
  // depends on it (RequiresServer26 or UnreliableBeforeServer26) and no answer
  // is in hand or in flight. See IsAggregateUnsupported.
  void ProbeServerVersionIfNeeded();
  // Decides the version from the probe's `status`, or decides nothing and
  // lets the next column change ask again when the failure is not "unknown
  // node" (backlog 1035).
  void OnServerVersionProbeAnswered(const scada::Status& status);
  void OnServerVersionProbed(bool before_2_6);

  // Whether `index` names a live column. The header models are queried by
  // section number by a `QHeaderView` that may still be holding a count from
  // before a `DeleteColumn`, so they ask this before indexing `columns_`.
  bool IsColumnIndex(int index) const {
    return index >= 0 && index < static_cast<int>(columns_.size());
  }

  BoostLogger logger_{LOG_NAME("SummaryModel")};

  bool path_title_ = true;

  std::vector<std::unique_ptr<Column>> columns_;

  scada::Time start_time_ = scada::kNullTime;
  bool truncated_ = false;
  size_t dropped_column_count_ = 0;
  // |end_time_| defines start of the last interval.
  scada::Time end_time_ = scada::kNullTime;
  scada::RelativeTimeRange time_range_;
  // What time_range_ meant when the rows were calculated.
  scada::TimeRange loaded_range_;
  scada::AggregateFilter aggregate_filter_;
  // Implies aggregate_filter_.aggregate_type == End.
  bool consumption_ = false;
  PeriodComparison comparison_ = PeriodComparison::kNone;

  // Gives every column its position again after columns were inserted or
  // removed, since a column notifies by it.
  void ReindexColumns();
  // Adds or removes the comparison columns to match comparison_.
  void RebuildComparisonColumns();

  size_t row_count_ = 0;

  std::unique_ptr<RowModel> row_model_;
  std::unique_ptr<ColumnModel> column_model_;

  // Unset until the probe answers; see ProbeServerVersionIfNeeded.
  std::optional<bool> server_before_2_6_;
  bool server_probe_started_ = false;
  // Last: cancels the probe before anything it touches is destroyed.
  Cancelation cancelation_;
};
