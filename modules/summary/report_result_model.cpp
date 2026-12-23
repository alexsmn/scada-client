#include "modules/summary/report_result_model.h"

#include "aui/translation.h"
#include "base/relative_time_range.h"
#include "base/u16format.h"
#include "base/utf_convert.h"
#include "model/node_id_util.h"
#include "scada/history_service.h"
#include "scada/service_context.h"

#include <algorithm>
#include <iterator>
#include <tuple>
#include <utility>

namespace {

constexpr int kColumnWidth = 120;

std::u16string ClockText(const scada::ReportTime& time) {
  return UtfConvert<char16_t>(scada::FormatReportClock(time));
}

}  // namespace

scada::CoStatusOr<ReportResults> ReadReportResults(
    scada::HistoryService& history_service,
    scada::NodeId report_id,
    size_t max_size) {
  // From a saved window that no longer names one.
  if (report_id.is_null())
    co_return scada::StatusCode::Bad_WrongNodeId;

  // An OPC UA server refuses a raw read with no time range, so "all of them" is
  // spelled as one no result falls outside of; the day ahead allows for a
  // server whose clock is ahead of this one. A start later than the end asks
  // for the newest first. OPC UA Part 11 §6.5.3 ReadRawModifiedDetails,
  // https://reference.opcfoundation.org/Core/Part11/v105/docs/6.5.3
  using namespace std::chrono_literals;
  scada::HistoryReadRawDetails details{
      .node_id = scada::MakeNestedNodeId(report_id, "Results"),
      .from = scada::Now() + 24h,
      .to = scada::Time{std::chrono::sys_days{2000y / 1 / 1}}};
  ReportResults results;
  size_t size = 0;
  for (;;) {
    scada::StatusOr<scada::HistoryReadRawResult> page =
        co_await history_service.HistoryReadRaw(scada::ServiceContext{},
                                                details);
    if (!page.ok())
      co_return page.status();
    for (scada::DataValue& value : page->values) {
      size += value.value.get_or(scada::String{}).size();
      results.values.push_back(std::move(value));
    }
    if (page->continuation_point.empty())
      co_return results;
    if (size >= max_size) {
      results.older_left = true;
      // The answer does not matter: the results are already here.
      details.continuation_point = std::move(page->continuation_point);
      details.release_continuation_point = true;
      std::ignore = co_await history_service.HistoryReadRaw(
          scada::ServiceContext{}, details);
      co_return results;
    }
    details.continuation_point = std::move(page->continuation_point);
  }
}

// ReportResultModel::RowModel ------------------------------------------------

// The beginnings of the shown result's intervals.
class ReportResultModel::RowModel : public scada::aui::HeaderModel {
 public:
  explicit RowModel(const ReportResultModel& model) : model_{model} {
    SetFixedSize(true);
  }

  using HeaderModel::NotifyModelChanged;

  int GetCount() const override {
    const scada::ReportTable* table = model_.table();
    return table ? static_cast<int>(table->rows.size()) : 0;
  }

  int GetSize(int index) const override { return 18; }

  // A header may be asked for a row of the result shown before.
  std::u16string GetTitle(int index) const override {
    if (index < 0 || index >= GetCount())
      return {};
    return ClockText(model_.table()->rows[index].time);
  }

 private:
  const ReportResultModel& model_;
};

// ReportResultModel ----------------------------------------------------------

ReportResultModel::ReportResultModel(ValueFormatter value_formatter)
    : value_formatter_{std::move(value_formatter)},
      row_model_{std::make_unique<RowModel>(*this)} {}

ReportResultModel::~ReportResultModel() = default;

void ReportResultModel::SetResults(
    const scada::StatusOr<ReportResults>& results) {
  loaded_ = true;
  status_ =
      results.ok() ? scada::Status{scada::StatusCode::Good} : results.status();
  unreadable_count_ = 0;
  older_left_ = results.ok() && results->older_left;
  tables_.clear();
  selected_ = 0;
  if (results.ok()) {
    for (const scada::DataValue& value : results->values) {
      auto table = scada::ParseReportCsv(value.value.get_or(scada::String{}));
      if (table.ok())
        tables_.push_back(std::move(*table));
      else
        ++unreadable_count_;
    }
  }
  Refresh();
}

void ReportResultModel::Select(int index) {
  if (index < 0 || index >= result_count() || index == selected_)
    return;
  selected_ = index;
  Refresh();
}

void ReportResultModel::Refresh() {
  std::vector<scada::aui::TableColumn> columns;
  if (const scada::ReportTable* shown = table()) {
    for (const scada::ReportTable::Column& column : shown->columns) {
      columns.push_back({.id = static_cast<int>(columns.size()),
                         .title = GetColumnTitle(column),
                         .width = kColumnWidth,
                         .alignment = scada::aui::TableColumn::RIGHT});
    }
  }
  column_model_.SetColumns(static_cast<int>(columns.size()), columns.data());
  row_model_->NotifyModelChanged();
  NotifyModelChanged();
}

const scada::ReportTable* ReportResultModel::table() const {
  return tables_.empty() ? nullptr : &tables_[selected_];
}

std::u16string ReportResultModel::GetResultTitle(int index) const {
  const scada::ReportTable& result = tables_[index];
  return u16format(L"{} \u2013 {}", ClockText(result.period_start),
                   ClockText(result.period_end));
}

std::u16string ReportResultModel::GetColumnTitle(
    const scada::ReportTable::Column& column) const {
  if (!table()->IsComparison(column))
    return column.title;
  // As the live Summary names its comparison columns.
  return u16format(L"{} ({} {})", column.title, Translate("from"),
                   ClockText(column.period_start));
}

std::vector<scada::NodeId> ReportResultModel::GetObjects() const {
  std::vector<scada::NodeId> objects;
  for (const scada::ReportTable& result : tables_) {
    for (const scada::ReportTable::Column& column : result.columns) {
      if (std::ranges::find(objects, column.node_id) == objects.end())
        objects.push_back(column.node_id);
    }
  }
  return objects;
}

std::u16string ReportResultModel::GetFunctionCaption() const {
  const scada::ReportTable* shown = table();
  if (!shown)
    return {};
  // What the historian writes. A function added there later reads by its own
  // name until the client learns it.
  constexpr const char* kTitles[] = {"Average", "Time Average", "Time Integral",
                                     "Minimum", "Maximum",      "First",
                                     "Last",    "Count",        "Consumption"};
  for (const char* title : kTitles) {
    if (shown->function == title)
      return Translate(title);
  }
  return UtfConvert<char16_t>(shown->function);
}

std::u16string ReportResultModel::GetNotice() const {
  if (!loaded_)
    return Translate("Loading...");
  if (!status_)
    return u16format(Translate("The report's results could not be read: {}"),
                     ToString16(status_));
  std::u16string notice;
  if (tables_.empty() && unreadable_count_ == 0)
    return Translate("The report has no results yet.");
  if (unreadable_count_ != 0) {
    notice = u16format(Translate("Results that could not be read: {}"),
                       unreadable_count_);
  }
  if (older_left_) {
    if (!notice.empty())
      notice += u". ";
    notice += Translate("Older results were not loaded: they are too large");
  }
  return notice;
}

scada::aui::HeaderModel& ReportResultModel::row_model() {
  return *row_model_;
}

scada::aui::HeaderModel& ReportResultModel::column_model() {
  return column_model_;
}

OpenContext ReportResultModel::GetOpenContext(std::span<const int> columns,
                                              std::span<const int> rows) const {
  OpenContext context;
  const scada::ReportTable* shown = table();
  if (!shown)
    return context;

  for (int column : columns) {
    if (column < 0 || column >= static_cast<int>(shown->columns.size()))
      continue;
    const scada::NodeId& node_id = shown->columns[column].node_id;
    if (std::ranges::find(context.node_ids, node_id) == context.node_ids.end())
      context.node_ids.push_back(node_id);
  }

  scada::Time start = shown->period_start.time;
  scada::Time end = shown->period_end.time;
  if (!rows.empty()) {
    const auto [first, last] = std::ranges::minmax(rows);
    const int count = static_cast<int>(shown->rows.size());
    if (first >= 0 && last < count) {
      start = shown->rows[first].time.time;
      if (last + 1 < count)
        end = shown->rows[last + 1].time.time;
    }
  }
  context.time_range = scada::RelativeTimeRange{start, end};
  return context;
}

void ReportResultModel::GetCell(scada::aui::GridCell& cell) {
  cell.text.clear();
  const scada::ReportTable* shown = table();
  if (!shown || cell.row < 0 ||
      cell.row >= static_cast<int>(shown->rows.size()) || cell.column < 0 ||
      cell.column >= static_cast<int>(shown->columns.size())) {
    return;
  }
  const std::optional<double>& value =
      shown->rows[cell.row].values[cell.column];
  if (!value)
    return;
  // A count and a time integral are not in the object's units; the live
  // Summary shows them bare too.
  if (shown->function == "Count" || shown->function == "Time Integral")
    cell.text = ToString16(scada::Variant{*value});
  else
    cell.text = value_formatter_(shown->columns[cell.column].node_id, *value);
}

ExportModel::ExportData ReportResultModel::GetExportData() {
  return GridExportData{
      scada::aui::TableColumn{-1, Translate("Time (interval start)"), 100,
                              scada::aui::TableColumn::LEFT,
                              scada::aui::TableColumn::DataType::General},
      *this, *row_model_, column_model_};
}

std::u16string ReportResultModel::GetExportDescription() {
  const scada::ReportTable* shown = table();
  if (!shown)
    return {};
  return u16format(L"{}, {}, {}", shown->name, GetResultTitle(selected_),
                   GetFunctionCaption());
}
