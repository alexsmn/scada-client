#include "time_range/opened_view_time_range_command.h"

#include "aui/dialog_service_mock.h"
#include "base/async_completion.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "controller/time_model.h"
#include "profile/profile.h"
#include "resources/common_resources.h"

#include <gmock/gmock.h>

#include <memory>

using namespace testing;

namespace {

class FakeTimeModel final : public TimeModel {
 public:
  scada::RelativeTimeRange GetTimeRange() const override { return range; }
  void SetTimeRange(const scada::RelativeTimeRange& time_range) override {
    range = time_range;
  }

  scada::RelativeTimeRange range = scada::RelativeTimeRange::Type::Day;
};

Awaitable<scada::RelativeTimeRange> PickWeekWhenComplete(
    scada::base::AsyncCompletion gate) {
  co_await gate.Wait();
  co_return scada::RelativeTimeRange::Type::Week;
}

class OpenedViewTimeRangeCommandTest : public Test {
 protected:
  std::unique_ptr<OpenedViewTimeRangeCommand> MakeCommand() {
    return std::make_unique<OpenedViewTimeRangeCommand>(
        OpenedViewTimeRangeCommandContext{
            .executor_ = executor_,
            .dialog_service_ = dialog_service_,
            .profile_ = profile_,
            .time_model_getter_ = [this] { return &model_; },
            .show_dialog_ =
                [gate = dialog_](DialogService&, TimeRangeContext&&) {
                  return PickWeekWhenComplete(gate);
                }});
  }

  TestExecutor executor_;
  NiceMock<MockDialogService> dialog_service_;
  Profile profile_;
  // Outlives the command here, so a late write to it is seen, not undefined.
  FakeTimeModel model_;
  scada::base::AsyncCompletion dialog_{executor_};
};

TEST_F(OpenedViewTimeRangeCommandTest, CustomAppliesThePickedRange) {
  auto command = MakeCommand();
  command->ExecuteCommand(ID_TIME_RANGE_CUSTOM);
  dialog_.Complete();
  Drain(executor_);

  EXPECT_EQ(model_.range, scada::RelativeTimeRange::Type::Week);
}

// Backlog 727: the command goes with its view, and the model with it.
TEST_F(OpenedViewTimeRangeCommandTest, ViewClosedUnderDialogChangesNothing) {
  auto command = MakeCommand();
  command->ExecuteCommand(ID_TIME_RANGE_CUSTOM);
  Drain(executor_);

  command.reset();
  dialog_.Complete();
  Drain(executor_);

  EXPECT_EQ(model_.range, scada::RelativeTimeRange::Type::Day);
}

}  // namespace
