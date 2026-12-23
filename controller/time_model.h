#pragma once

#include "base/relative_time_range.h"

// The period a view shows, and the way to change it.
class TimeModel {
 public:
  virtual ~TimeModel() {}

  virtual scada::RelativeTimeRange GetTimeRange() const = 0;
  virtual void SetTimeRange(const scada::RelativeTimeRange& time_range) = 0;

  // The bounds of what the view shows at `now`, for a printout's header. A view
  // that resolves its period once, when it is set, overrides this: resolving
  // again could name another day or month than the rows hold.
  virtual scada::TimeRange GetShownTimeRange(scada::Time now) const {
    return scada::ToTimeRange(GetTimeRange(), now);
  }
};
