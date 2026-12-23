#include "base/relative_time_range.h"

#include "base/test/test_time.h"
#if !defined(_WIN32)
#include "base/test/scoped_time_zone.h"
#endif

#include <gmock/gmock.h>

using namespace testing;

namespace scada {
namespace {

using Type = RelativeTimeRange::Type;

TimeRange Range(const char* from, const char* to) {
  return {TestTimeFromString(from), TestTimeFromString(to)};
}

// 15 Nov 2004 was a Monday.
TEST(RelativeTimeRange, PreviousDayIsYesterdayWhole) {
  EXPECT_EQ(ToTimeRange(Type::PreviousDay,
                        TestTimeFromString("15 Nov 2004 10:22:00")),
            Range("14 Nov 2004 00:00:00", "15 Nov 2004 00:00:00"));
}

TEST(RelativeTimeRange, PreviousWeekRunsMondayToMonday) {
  const TimeRange week = Range("8 Nov 2004 00:00:00", "15 Nov 2004 00:00:00");
  EXPECT_EQ(ToTimeRange(Type::PreviousWeek,
                        TestTimeFromString("15 Nov 2004 00:00:00")),
            week);
  EXPECT_EQ(ToTimeRange(Type::PreviousWeek,
                        TestTimeFromString("21 Nov 2004 23:59:59")),
            week);
}

TEST(RelativeTimeRange, PreviousMonthIsTheCalendarMonth) {
  EXPECT_EQ(ToTimeRange(Type::PreviousMonth,
                        TestTimeFromString("31 Mar 2004 10:00:00")),
            Range("1 Feb 2004 00:00:00", "1 Mar 2004 00:00:00"));
  EXPECT_EQ(ToTimeRange(Type::PreviousMonth,
                        TestTimeFromString("1 Jan 2005 00:00:00")),
            Range("1 Dec 2004 00:00:00", "1 Jan 2005 00:00:00"));
}

// A finished period must not be left open, or the Watch window would go on
// adding live rows to it.
TEST(RelativeTimeRange, OnlyAPeriodWithNoEndIsLeftOpen) {
  const Time now = TestTimeFromString("15 Nov 2004 10:22:00");
  EXPECT_EQ(ToTimeRangeWithOpenRange(Type::PreviousDay, now),
            Range("14 Nov 2004 00:00:00", "15 Nov 2004 00:00:00"));
  EXPECT_EQ(ToTimeRangeWithOpenRange(Type::Day, now).second, kMaxTime);
}

TEST(RelativeTimeRange, FollowsNow) {
  EXPECT_TRUE(RelativeTimeRange{Type::Month}.follows_now());
  EXPECT_TRUE(RelativeTimeRange{std::chrono::hours(1)}.follows_now());
  EXPECT_FALSE(RelativeTimeRange{Type::PreviousMonth}.follows_now());
  EXPECT_FALSE((RelativeTimeRange{Time{}, Time{}}.follows_now()));
}

#if !defined(_WIN32)
// Berlin's clocks went back on Sunday 31 Oct 2004, so that day has 25 hours,
// and forward on Sunday 28 Mar 2004, which has 23. A period still starts and
// ends at local midnight.
TEST(RelativeTimeRange, PeriodsStartAtMidnightAcrossAClockChange) {
  const ScopedTimeZone zone{"CET-1CEST,M3.5.0,M10.5.0/3"};

  const TimeRange long_day =
      ToTimeRange(Type::PreviousDay, TestTimeFromString("1 Nov 2004 10:00:00"));
  EXPECT_EQ(long_day, Range("31 Oct 2004 00:00:00", "1 Nov 2004 00:00:00"));
  EXPECT_EQ(long_day.second - long_day.first, std::chrono::hours(25));

  EXPECT_EQ(
      ToTimeRange(Type::Week, TestTimeFromString("28 Mar 2004 10:00:00")).first,
      TestTimeFromString("22 Mar 2004 00:00:00"));
  EXPECT_EQ(
      ToTimeRange(Type::Week, TestTimeFromString("31 Oct 2004 10:00:00")).first,
      TestTimeFromString("25 Oct 2004 00:00:00"));

  // The dates-only custom period ends at the midnight after its last day.
  const Time day = TestTimeFromString("28 Mar 2004 00:00:00");
  EXPECT_EQ(ToTimeRange(RelativeTimeRange{day, day, /*dates=*/true},
                        TestTimeFromString("1 Apr 2004 10:00:00")),
            Range("28 Mar 2004 00:00:00", "29 Mar 2004 00:00:00"));
}

// Where the clocks go forward at midnight a day has no 00:00. It used to end
// the process; the day starts at its first instant, 01:00.
TEST(RelativeTimeRange, ADayWithNoMidnightStartsAtItsFirstInstant) {
  // Forward at 00:00 on the first Sunday of September: 5 Sep 2004.
  const ScopedTimeZone zone{"<-04>4<-03>,M9.1.0/0,M4.1.0/0"};

  EXPECT_EQ(
      ToTimeRange(Type::PreviousDay, TestTimeFromString("6 Sep 2004 10:00:00")),
      Range("5 Sep 2004 01:00:00", "6 Sep 2004 00:00:00"));
}
#endif

TEST(RelativeTimeRange, AShownPeriodStaysTheOneLoaded) {
  const TimeRange loaded = Range("1 Dec 2004 00:00:00", "1 Jan 2005 00:00:00");
  const Time later = TestTimeFromString("1 Feb 2005 09:00:00");
  EXPECT_EQ(ShownTimeRange(Type::PreviousMonth, loaded, later), loaded);
  EXPECT_EQ(ShownTimeRange(Type::Month, loaded, later),
            (TimeRange{loaded.first, later}));
}

}  // namespace
}  // namespace scada
