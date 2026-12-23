#include "modules/summary/summary_view.h"

#include "aui/test/app_environment.h"
#include "base/test/awaitable_test.h"
#include "common/report_table.h"
#include "controller/test/controller_environment.h"
#include "model/node_id_util.h"
#include "profile/window_definition.h"
#include "scada/co_result.h"

#include <boost/json.hpp>
#include <gmock/gmock.h>

using namespace testing;

namespace {

scada::ReportTime At(std::string_view text) {
  return scada::ParseReportTime(text).value();
}

// A day's report of two objects, one row long.
scada::DataValue MakeResult() {
  const scada::ReportTime start = At("2026-12-01T00:00:00+03:00");
  const scada::ReportTime end = At("2026-12-02T00:00:00+03:00");
  const scada::ReportTable table{
      .name = u"Daily",
      .period_start = start,
      .period_end = end,
      .time_zone = "Europe/Moscow",
      .function = "Average",
      .interval = std::chrono::days{1},
      .columns = {{u"Flow", scada::NodeId{1, 2}, start},
                  {u"Level", scada::NodeId{2, 2}, start}},
      .rows = {{start, {1.5, 2.0}}}};
  return scada::DataValue{
      scada::String{scada::WriteReportCsv(table)}, {}, end.time, end.time};
}

class SummaryViewReportTest : public Test {
 protected:
  SummaryViewReportTest() {
    ON_CALL(env_.history_service_, HistoryReadRaw(_, _))
        .WillByDefault([](scada::ServiceContext, scada::HistoryReadRawDetails)
                           -> scada::CoStatusOr<scada::HistoryReadRawResult> {
          co_return scada::HistoryReadRawResult{.values = {MakeResult()}};
        });
  }

  // Opens the window of a report, saved with the grid state `state`.
  void Open(const boost::json::value& state) {
    WindowDefinition definition;
    definition.AddItem("Report").SetString(
        "path", NodeIdToScadaString(scada::NodeId{1, 36}));
    definition.AddItem("State").attributes = state;
    ui_view_ = view_.Init(definition);
  }

  boost::json::value SaveGridState() {
    WindowDefinition definition;
    view_.Save(definition);
    const WindowItem* state = definition.FindItem("State");
    return state ? state->attributes : boost::json::value{};
  }

  static boost::json::value MakeState(int first, int second) {
    return {{"columns",
             {{{"ix", 0}, {"size", first}}, {{"ix", 1}, {"size", second}}}}};
  }

  AppEnvironment app_env_;
  ControllerEnvironment env_;
  SummaryView view_{env_.MakeControllerContext()};
  std::unique_ptr<UiView> ui_view_;
};

// The columns arrive with the results, later than the saved widths do.
TEST_F(SummaryViewReportTest, ColumnWidthsOutliveTheLoading) {
  const boost::json::value state = MakeState(131, 77);
  Open(state);
  EXPECT_EQ(SaveGridState(), state);

  Drain(env_.executor_);
  EXPECT_EQ(SaveGridState(), state);
}

// Widths saved for other objects are dropped: applied, they would hide the
// second column.
TEST_F(SummaryViewReportTest, WidthsOfOtherColumnsHideNothing) {
  Open({{"columns", {{{"ix", 0}, {"size", 131}}}}});
  Drain(env_.executor_);
  const boost::json::value saved = SaveGridState();
  const boost::json::array& columns = saved.at("columns").as_array();
  ASSERT_EQ(columns.size(), 2u);
  EXPECT_GT(columns[1].at("size").to_number<int>(), 0);
}

}  // namespace
