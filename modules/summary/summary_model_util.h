#pragma once

#include "base/check.h"
#include "base/relative_time_range.h"
#include "base/struct_writer.h"
#include "base/time/calendar.h"
#include "common/aggregation.h"
#include "common/consumption.h"
#include "scada/date_time.h"
#include "scada/standard_node_ids.h"

#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace {

const size_t kMaxColumnCount = 1000;
const size_t kMaxRowCount = 10000;

}  // namespace

struct SummaryModelParams {
  bool operator==(const SummaryModelParams&) const = default;

  scada::Time start_time = scada::kNullTime;
  scada::Time end_time = scada::kNullTime;
  size_t row_count;
  // True when the period asked for more than kMaxRowCount rows, so
  // `end_time` falls short of it (backlog 871).
  bool truncated = false;
};

// The time a summary starting at `start_time` cuts its intervals from: the
// midnight that starts that day, moved back by whole 24 hours to near the usual
// origin (GetLocalAggregateStartTime), since the arithmetic needs every read,
// earlier comparison periods included, to come after it. The usual origin
// itself is off midnight wherever the UTC offset differs from the one of
// 1 Jan 2000: in Berlin, one-day rows ran from 01:00 to 01:00 all summer.
inline scada::Time SummaryIntervalOrigin(scada::Time start_time) {
  const scada::Time base = scada::GetLocalAggregateStartTime();
  const scada::Time midnight = scada::base::LocalMidnight(start_time);
  if (midnight <= base)
    return base;
  return base + (midnight - base) % scada::Duration{std::chrono::days(1)};
}

inline SummaryModelParams CalculateSummaryModelParams(
    const scada::RelativeTimeRange& time_range,
    scada::Duration interval,
    scada::Time now) {
  scada::base::Check(interval != scada::Duration::zero());

  auto [start_time, end_time] = scada::ToTimeRange(time_range, now);

  // Align bounds to the aggregation interval.
  const scada::Time origin_time = SummaryIntervalOrigin(start_time);

  // Round down.
  start_time =
      scada::GetAggregateInterval(start_time, origin_time, interval).first;

  // Round up.
  auto end_range = scada::GetAggregateInterval(end_time, origin_time, interval);
  end_time = end_time == end_range.first ? end_range.first : end_range.second;

  auto delta = end_time - start_time;
  int64_t row_count = delta / interval;
  const bool truncated = row_count > static_cast<int64_t>(kMaxRowCount);
  row_count = std::min(row_count, static_cast<int64_t>(kMaxRowCount));

  SummaryModelParams result;
  result.truncated = truncated;
  result.start_time = start_time;
  result.end_time = start_time + interval * row_count;
  result.row_count = static_cast<size_t>(row_count);

  scada::base::Check(!scada::IsNull(result.start_time));
  scada::base::Check(!scada::IsNull(result.end_time));
  scada::base::Check(result.start_time <= result.end_time);
  scada::base::Check(result.row_count <= kMaxRowCount);

  return result;
}

// The catalog key naming what a summary cell holds — the same word the
// Aggregation menu uses, so the corner caption and the menu agree.
// `consumption` is the Summary's own derived aggregate
// (SummaryModel::SetConsumption).
inline std::string_view AggregateTitleKey(const scada::NodeId& aggregate_type,
                                          bool consumption) {
  if (consumption)
    return "Consumption";
  if (aggregate_type == scada::id::AggregateFunction_Start)
    return "First";
  if (aggregate_type == scada::id::AggregateFunction_Count)
    return "Count";
  if (aggregate_type == scada::id::AggregateFunction_Minimum)
    return "Minimum";
  if (aggregate_type == scada::id::AggregateFunction_Maximum)
    return "Maximum";
  if (aggregate_type == scada::id::AggregateFunction_Average)
    return "Average";
  if (aggregate_type == scada::id::AggregateFunction_TimeAverage2)
    return "Time Average";
  if (aggregate_type == scada::id::AggregateFunction_Total ||
      aggregate_type == scada::id::AggregateFunction_Total2)
    return "Time Integral";
  return "Last";
}

// True when a cell of this aggregate is in the signal's own units and range,
// so comparing it with the signal's limits means something. A count, a time
// integral and a consumption are not readings and are never marked.
inline bool IsComparableWithLimits(const scada::NodeId& aggregate_type,
                                   bool consumption) {
  if (consumption)
    return false;
  return aggregate_type != scada::id::AggregateFunction_Count &&
         aggregate_type != scada::id::AggregateFunction_Total &&
         aggregate_type != scada::id::AggregateFunction_Total2;
}

inline std::ostream& operator<<(std::ostream& stream,
                                const SummaryModelParams& params) {
  StructWriter{stream}
      .AddField("start_time", ToString(params.start_time))
      .AddField("end_time", ToString(params.end_time))
      .AddField("row_count", ToString(params.row_count))
      .AddField("truncated", params.truncated ? "true" : "false");
  return stream;
}
