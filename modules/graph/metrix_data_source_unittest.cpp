#include "graph/metrix_data_source.h"

#include "aui/test/app_environment.h"
#include "base/time/time_wire_codec.h"
#include "controller/test/controller_environment.h"
#include "timed_data/timed_data_fake.h"

#include <gmock/gmock.h>

#include <chrono>
#include <memory>
#include <vector>

using namespace std::chrono_literals;
using namespace testing;

namespace {

// Enumerates the points a line is drawn from. The value is the same in every
// test: only its quality tells what happened to the device.
class MetrixDataSourceGapTest : public Test {
 protected:
  void Add(scada::Duration source,
           unsigned qualifier = 0,
           scada::Duration server_delay = {}) {
    timed_data_->data_values.push_back(
        scada::DataValue{scada::Variant{1.0}, scada::Qualifier{qualifier},
                         start_ + source, start_ + source + server_delay});
  }

  std::vector<views::GraphPoint> Points() {
    MetrixDataSource data_source{env_.executor_};
    data_source.SetTimedData(TimedDataSpec{timed_data_});
    auto enumerator = data_source.EnumPoints(
        scada::base::EncodeDoubleT(start_),
        scada::base::EncodeDoubleT(start_ + 1h), true, true);
    std::vector<views::GraphPoint> points;
    for (views::GraphPoint point; enumerator->EnumNext(point);)
      points.push_back(point);
    return points;
  }

  // Matches a point by its seconds since the start.
  auto At(double seconds, bool good, bool gap) {
    return AllOf(
        Field(&views::GraphPoint::x,
              DoubleNear(scada::base::EncodeDoubleT(start_) + seconds, 0.001)),
        Field(&views::GraphPoint::good, good),
        Field(&views::GraphPoint::gap, gap));
  }

  AppEnvironment app_env_;
  ControllerEnvironment env_;
  const scada::Time start_ = scada::Now() - 1h;
  std::shared_ptr<FakeTimedData> timed_data_ =
      std::make_shared<FakeTimedData>();
};

TEST_F(MetrixDataSourceGapTest, AnUnchangedValueIsASolidLine) {
  Add(0s);
  Add(60s);
  EXPECT_THAT(Points(), ElementsAre(At(0, true, false), At(60, true, false)));
}

TEST_F(MetrixDataSourceGapTest, AnOutageIsAGapFromTheMomentItWasNoticed) {
  Add(0s);
  Add(10s, scada::Qualifier::OFFLINE, 3s);
  Add(60s);
  EXPECT_THAT(Points(), ElementsAre(At(0, true, false), At(10, true, false),
                                    At(13, true, true), At(60, true, false)));
}

TEST_F(MetrixDataSourceGapTest, AnOutageThatLastsIsAGapToo) {
  Add(10s, scada::Qualifier::OFFLINE);
  EXPECT_THAT(Points(), ElementsAre(At(10, true, true)));
}

// The next reading came before the outage was noticed.
TEST_F(MetrixDataSourceGapTest, AnOutageNoticedTooLateIsNoGap) {
  Add(10s, scada::Qualifier::OFFLINE, 30s);
  Add(20s);
  EXPECT_THAT(Points(), ElementsAre(At(10, true, false), At(20, true, false)));
}

TEST_F(MetrixDataSourceGapTest, AValueTheServerDidNotPollIsNotGood) {
  Add(0s);
  Add(10s, scada::Qualifier::STALE, 10s);
  Add(60s);
  EXPECT_THAT(Points(), ElementsAre(At(0, true, false), At(10, false, false),
                                    At(60, true, false)));
}

// An operator's value or a value from the backup source is as good as any.
TEST_F(MetrixDataSourceGapTest, OtherFlagsLeaveTheLineSolid) {
  Add(0s, scada::Qualifier::MANUAL);
  Add(10s, scada::Qualifier::BACKUP);
  EXPECT_THAT(Points(), ElementsAre(At(0, true, false), At(10, true, false)));
}

}  // namespace
