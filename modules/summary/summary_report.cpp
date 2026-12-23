#include "modules/summary/summary_report.h"

#include "aui/models/header_model.h"
#include "base/relative_time_range.h"
#include "model/history_node_ids.h"
#include "model/node_id_util.h"
#include "modules/summary/summary_model.h"
#include "scada/standard_node_ids.h"
#include "timed_data/timed_data_spec.h"

#include <chrono>
#include <utility>

namespace {

// The enumerations below are the model's (ReportPeriodType and its
// neighbours in common/model/nodesets/history.xml); their numbers are stored.

scada::Int32 ReportPeriodOf(scada::RelativeTimeRange::Type type) {
  switch (type) {
    case scada::RelativeTimeRange::Type::Week:
    case scada::RelativeTimeRange::Type::PreviousWeek:
      return 1;
    case scada::RelativeTimeRange::Type::Month:
    case scada::RelativeTimeRange::Type::PreviousMonth:
      return 2;
    default:
      return 0;
  }
}

scada::Int32 ReportFunctionOf(const SummaryModel& model) {
  if (model.consumption())
    return 8;
  constexpr scada::NumericId kFunctions[] = {
      scada::id::AggregateFunction_Average,
      scada::id::AggregateFunction_TimeAverage2,
      scada::id::AggregateFunction_Total,
      scada::id::AggregateFunction_Minimum,
      scada::id::AggregateFunction_Maximum,
      scada::id::AggregateFunction_Start,
      scada::id::AggregateFunction_End,
      scada::id::AggregateFunction_Count};
  for (scada::Int32 i = 0; i < std::ssize(kFunctions); ++i) {
    if (model.aggregate_type() == scada::NodeId{kFunctions[i]})
      return i;
  }
  return 0;
}

scada::Int32 ReportComparisonOf(PeriodComparison comparison) {
  switch (comparison) {
    case PeriodComparison::kDayEarlier:
      return 1;
    case PeriodComparison::kWeekEarlier:
      return 2;
    case PeriodComparison::kPreviousPeriod:
      return 3;
    case PeriodComparison::kNone:
      break;
  }
  return 0;
}

}  // namespace

std::optional<SummaryReport> MakeSummaryReport(SummaryModel& model,
                                               std::u16string name,
                                               std::string time_zone) {
  SummaryReport report;
  std::string items;
  for (int column = 0; column < model.column_model().GetCount(); ++column) {
    if (model.IsComparisonColumn(column))
      continue;
    const scada::NodeId node_id = model.timed_data(column).node_id();
    if (node_id.is_null()) {
      ++report.skipped_column_count;
      continue;
    }
    if (!items.empty())
      items += ';';
    items += NodeIdToScadaString(node_id);
  }
  if (items.empty())
    return std::nullopt;

  const scada::Int32 period = ReportPeriodOf(model.time_range().type);
  const auto interval =
      std::chrono::duration_cast<std::chrono::minutes>(model.interval());

  namespace id = scada::history::id;
  report.node_state = {
      .type_definition_id = id::ReportType,
      .parent_id = id::Reports,
      .attributes = {.display_name = scada::ToLocalizedText(std::move(name))},
      .properties = {
          {id::ReportType_Items, scada::String{std::move(items)}},
          {id::ReportType_Period, period},
          {id::ReportType_Interval,
           static_cast<scada::Int32>(interval.count())},
          {id::ReportType_Function, ReportFunctionOf(model)},
          {id::ReportType_Comparison, ReportComparisonOf(model.comparison())},
          {id::ReportType_TimeZone, scada::String{std::move(time_zone)}},
          // Daily, weekly and monthly are numbered as the periods are.
          {id::ReportType_Recurrence, period}}};
  return report;
}
