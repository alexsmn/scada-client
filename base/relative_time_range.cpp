#include "base/relative_time_range.h"

#include "base/check.h"
#include "base/struct_writer.h"
#include "base/time/calendar.h"

#include <algorithm>
#include <chrono>
#include <string_view>

namespace {

const std::string_view kTimeRangeStrings[] = {
    "Custom", "Interval",    "Day",          "Week",
    "Month",  "PreviousDay", "PreviousWeek", "PreviousMonth",
};

static_assert(std::size(kTimeRangeStrings) ==
              static_cast<size_t>(scada::RelativeTimeRange::Type::Count));

// WARNING: The function operates with UTC time unlike `RelativeTimeRange` types
// using local time.
scada::Time AlignTime(scada::Time time, scada::Duration interval) {
  return time - (time - scada::Time{}) % interval;
}

// Returns the local midnight `days` calendar days before `midnight`, itself a
// local midnight; a negative `days` counts forward. Subtracting 24-hour days
// alone is an hour off across a daylight-saving change, so the result is taken
// from the middle of the target day and snapped back to its midnight.
scada::Time MidnightDaysBefore(scada::Time midnight, int days) {
  return scada::base::LocalMidnight(midnight - std::chrono::days(days) +
                                    std::chrono::hours(12));
}

// Returns the local midnight starting the week (from Monday) of `midnight`.
scada::Time WeekStart(scada::Time midnight) {
  // `day_of_week` counts from Sunday.
  const int day_of_week =
      (scada::base::LocalExplode(midnight).day_of_week + 6) % 7;
  return MidnightDaysBefore(midnight, day_of_week);
}

// Returns the local midnight starting the month of `midnight`.
scada::Time MonthStart(scada::Time midnight) {
  const int day_of_month = scada::base::LocalExplode(midnight).day_of_month;
  return MidnightDaysBefore(midnight, day_of_month - 1);
}

}  // namespace

namespace scada {

TimeRange ToTimeRangeWithOpenRange(const RelativeTimeRange& range, Time now) {
  auto result = ToTimeRange(range, now);

  if (!range.is_previous() && (IsNull(range.end) || range.end == kMaxTime)) {
    result.second = kMaxTime;
  }

  return result;
}

TimeRange ToTimeRange(const RelativeTimeRange& range, Time now) {
  Time from;
  Time to = range.end;

  switch (range.type) {
    case RelativeTimeRange::Type::Day:
      from = base::LocalMidnight(now);
      break;

    case RelativeTimeRange::Type::Week:
      from = WeekStart(base::LocalMidnight(now));
      break;

    case RelativeTimeRange::Type::Month:
      from = MonthStart(base::LocalMidnight(now));
      break;

    case RelativeTimeRange::Type::PreviousDay:
      to = base::LocalMidnight(now);
      from = MidnightDaysBefore(to, 1);
      break;

    case RelativeTimeRange::Type::PreviousWeek:
      to = WeekStart(base::LocalMidnight(now));
      from = MidnightDaysBefore(to, 7);
      break;

    case RelativeTimeRange::Type::PreviousMonth:
      to = MonthStart(base::LocalMidnight(now));
      from = MonthStart(MidnightDaysBefore(to, 1));
      break;

    case RelativeTimeRange::Type::Interval:
      from = AlignTime(now, range.interval);
      break;

    case RelativeTimeRange::Type::Custom:
      from = range.start;
      break;

    default:
      // Unknown type: time ranges can be restored from profile data
      // (ParseTimeRangeType yields Count for unrecognized strings); fall
      // back via the clamp below.
      break;
  }

  if (IsNull(to))
    to = now;

  if (range.dates) {
    from = base::LocalMidnight(from);
    // The midnight after the last day.
    to = MidnightDaysBefore(base::LocalMidnight(to), -1);
  }

  if (IsNull(from) || from >= to) {
    to = now;
    from = to - std::chrono::hours(1);
  }

  base::Check(!IsNull(from));
  base::Check(!IsNull(to));
  base::Check(from <= to);

  return {from, to};
}

TimeRange ShownTimeRange(const RelativeTimeRange& range,
                         const TimeRange& loaded,
                         Time now) {
  if (range.is_previous())
    return loaded;
  if (range.follows_now())
    return {loaded.first, std::max(loaded.second, now)};
  return ToTimeRange(range, now);
}

RelativeTimeRange::Type ParseTimeRangeType(std::string_view str) {
  auto i = std::ranges::find(kTimeRangeStrings, str);
  return i != std::end(kTimeRangeStrings)
             ? static_cast<RelativeTimeRange::Type>(
                   i - std::begin(kTimeRangeStrings))
             : RelativeTimeRange::Type::Count;
}

std::ostream& operator<<(std::ostream& stream, RelativeTimeRange::Type type) {
  return stream << ToString(type);
}

std::ostream& operator<<(std::ostream& stream, const RelativeTimeRange& range) {
  StructWriter{stream}
      .AddField("type", range.type)
      .AddField("start", range.start)
      .AddField("end", range.end)
      .AddField("dates", range.dates)
      .AddField("interval", range.interval);
  return stream;
}

}  // namespace scada

std::string ToString(scada::RelativeTimeRange::Type type) {
  auto index = static_cast<size_t>(type);
  return index < static_cast<size_t>(scada::RelativeTimeRange::Type::Count)
             ? std::string{kTimeRangeStrings[index]}
             : "Unknown";
}

std::string ToString(const scada::RelativeTimeRange& range) {
  return ToString(range.type);
}
