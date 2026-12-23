#pragma once

#include "aui/models/grid_model.h"
#include "aui/models/header_model.h"
#include "base/lifetime.h"
#include "common/report_table.h"
#include "controller/open_context.h"
#include "export/export_model.h"
#include "scada/co_result.h"
#include "scada/data_value.h"
#include "scada/status_or.h"

#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace scada {
class HistoryService;
}

// The most CSV text ReadReportResults takes in, in bytes. The usual 24 results
// are far below it; a report may be set to keep 1000 of 2 MiB each.
inline constexpr size_t kMaxReportResultsSize = 32 * 1024 * 1024;

// What ReadReportResults read.
struct ReportResults {
  // Newest first. Each value is one CSV document, stamped with the end of the
  // period it covers.
  std::vector<scada::DataValue> values;
  // Older results were left on the Server for size.
  bool older_left = false;
};

// Reads the results the Server keeps of the scheduled report `report_id`, from
// the newest back until there are no more or `max_size` bytes are reached.
scada::CoStatusOr<ReportResults> ReadReportResults(
    scada::HistoryService& history_service,
    scada::NodeId report_id,
    size_t max_size = kMaxReportResultsSize);

// The rows and columns of a scheduled report's finished results, one result at
// a time, for the Summary view to show, print and export. Unlike SummaryModel
// it computes nothing: the numbers are the ones the Server stored.
class ReportResultModel final : public scada::aui::GridModel,
                                public ExportModel {
 public:
  // Writes a value the way its object is shown elsewhere — decimals, units.
  using ValueFormatter =
      std::function<std::u16string(const scada::NodeId& node_id, double value)>;

  explicit ReportResultModel(ValueFormatter value_formatter);
  ~ReportResultModel() override;

  // Shows `results` as ReadReportResults gave them. What is
  // not a report is counted in GetNotice() rather than shown.
  void SetResults(const scada::StatusOr<ReportResults>& results);

  // The stored results, newest first, and which of them is shown.
  int result_count() const { return static_cast<int>(tables_.size()); }
  int selected() const { return selected_; }
  void Select(int index);
  // The period the result covers, "2026-12-01 00:00 – 2026-12-02 00:00", by the
  // report's own clock.
  std::u16string GetResultTitle(int index) const;

  // The shown result, or null when there is none.
  const scada::ReportTable* table() const SCADA_LIFETIME_BOUND;

  // Every object the results name, each once.
  std::vector<scada::NodeId> GetObjects() const;
  // Redraws the cells once the formats of the objects are known.
  // Only the cells' text changes: the selection and the column widths stay.
  void OnFormatsChanged() {
    NotifyRowsChanged(0, table() ? static_cast<int>(table()->rows.size()) : 0);
  }

  // What the cells hold, in the Function menu's words.
  std::u16string GetFunctionCaption() const;

  // Why the grid is empty, or what is missing from it. Empty when the results
  // are read and all are shown.
  std::u16string GetNotice() const;

  scada::aui::HeaderModel& row_model() SCADA_LIFETIME_BOUND;
  scada::aui::HeaderModel& column_model() SCADA_LIFETIME_BOUND;

  // The objects of `columns` over the time of `rows` (the whole period when
  // there are none), for opening them in another view. A comparison column
  // opens its object over the report's own period.
  OpenContext GetOpenContext(std::span<const int> columns,
                             std::span<const int> rows) const;

  // aui::GridModel
  void GetCell(scada::aui::GridCell& cell) override;

  // ExportModel
  ExportData GetExportData() override;
  std::u16string GetExportDescription() override;

 private:
  class RowModel;

  std::u16string GetColumnTitle(const scada::ReportTable::Column& column) const;
  void Refresh();

  const ValueFormatter value_formatter_;

  bool loaded_ = false;
  scada::Status status_{scada::StatusCode::Good};
  // How many stored results could not be read as a report.
  int unreadable_count_ = 0;
  bool older_left_ = false;

  // Newest first.
  std::vector<scada::ReportTable> tables_;
  int selected_ = 0;

  const std::unique_ptr<RowModel> row_model_;
  scada::aui::ColumnHeaderModel column_model_;
};
