#pragma once

#include "base/check.h"
#include "base/ostream_formatter.h"
#include "scada/date_time.h"
#include "scada/date_time_range.h"

#include <ostream>
#include <string>
#include <string_view>

namespace scada {

// A relative / named time range (Day, Week, Month, their finished Previous*
// counterparts, a fixed Interval, or an explicit Custom [start, end]). It
// resolves against a reference "now" into a concrete TimeRange (from/to) via
// ToTimeRange().
struct RelativeTimeRange {
  // `Day` might be merged into `Interval`, but it's kept for backward
  // compatibility.
  //
  // The `Previous*` types are whole finished local calendar periods: yesterday,
  // last Monday to Sunday, last month. Being relative, a saved window holding
  // one covers the right period each time it is opened, which is what makes a
  // favourited Summary a reusable report.
  enum class Type {
    Custom,
    Interval,
    Day,
    Week,
    Month,
    PreviousDay,
    PreviousWeek,
    PreviousMonth,
    Count
  };

  RelativeTimeRange() {}

  RelativeTimeRange(Type type) : type{type} {
    base::Check(type != Type::Custom && type != Type::Interval &&
                type != Type::Count);
  }

  RelativeTimeRange(Duration interval)
      : type{Type::Interval}, interval{interval} {
    base::Check(interval != Duration::zero());
  }

  RelativeTimeRange(Time start, Time end, bool dates = false)
      : type{Type::Custom}, start{start}, end{end}, dates{dates} {}

  bool is_interval() const { return type == Type::Interval; }
  bool is_custom() const { return type == Type::Custom; }

  // Whether the range is a finished calendar period, whose end does not move
  // with "now".
  bool is_previous() const {
    return type == Type::PreviousDay || type == Type::PreviousWeek ||
           type == Type::PreviousMonth;
  }

  // Whether the range ends at "now" and grows with it.
  bool follows_now() const { return !is_custom() && !is_previous(); }

  bool operator==(const RelativeTimeRange& other) const = default;

  Type type = Type::Day;

  // Only when `type == Type::Custom`.
  Time start = kNullTime;
  Time end = kNullTime;
  bool dates = false;

  // Only when `type == Type::Interval`.
  Duration interval = Duration::zero();
};

// Resolves the relative range against `now` into a concrete [from, to] interval.
TimeRange ToTimeRange(const RelativeTimeRange& range, Time now);
// The bounds a view shows at `now`, having loaded `range` as `loaded`. A
// finished period stays what was loaded, though by `now` its name may mean the
// next one (a window left open past midnight); a running one keeps its start
// and has grown to `now`.
TimeRange ShownTimeRange(const RelativeTimeRange& range,
                         const TimeRange& loaded,
                         Time now);
// As ToTimeRange, but leaves the end open (kMaxTime) for a range with no end of
// its own. A `Previous*` range has one, though `end` is unset.
TimeRange ToTimeRangeWithOpenRange(const RelativeTimeRange& range, Time now);

RelativeTimeRange::Type ParseTimeRangeType(std::string_view str);

// In scada:: so ADL finds these for `stream << range` (e.g. from StructWriter).
std::ostream& operator<<(std::ostream& stream, RelativeTimeRange::Type type);
std::ostream& operator<<(std::ostream& stream, const RelativeTimeRange& range);

}  // namespace scada

// Declared at global scope, like ToString(AttributeId) / ToString(Status) etc.:
// putting these in namespace scada would hide the other global ToString
// overloads from unqualified calls made inside namespace scada.
std::string ToString(scada::RelativeTimeRange::Type type);
std::string ToString(const scada::RelativeTimeRange& range);

// std::format support (used by base::AsOpt / AsList element rendering),
// delegating to the operator<< overloads above.
template <>
struct std::formatter<scada::RelativeTimeRange::Type> : OStreamFormatter {};

template <>
struct std::formatter<scada::RelativeTimeRange> : OStreamFormatter {};
