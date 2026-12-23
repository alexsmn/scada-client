#include "modules/summary/report_result_model.h"

#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "model/node_id_util.h"
#include "scada/history_service_mock.h"

#include <gmock/gmock.h>

#include <format>

using namespace testing;
using namespace std::chrono_literals;

namespace {

const scada::NodeId kFlow{1, 2};
const scada::NodeId kLevel{2, 2};

scada::ReportTime At(std::string_view text) {
  return scada::ParseReportTime(text).value();
}

// A daily report of two 12-hour rows, the flow compared with the day before.
scada::ReportTable MakeTable(int day) {
  const auto at = [](int d, int hour) {
    return d == 0 ? At("2026-11-30T00:00:00+03:00")
                  : At(std::format("2026-12-{:02}T{:02}:00:00+03:00", d, hour));
  };
  return {.name = u"Daily",
          .period_start = at(day, 0),
          .period_end = at(day + 1, 0),
          .time_zone = "Europe/Moscow",
          .function = "Average",
          .interval = 720min,
          .columns = {{u"Flow", kFlow, at(day, 0)},
                      {u"Flow", kFlow, at(day - 1, 0)},
                      {u"Level", kLevel, at(day, 0)}},
          .rows = {{at(day, 0), {1.5, 2.0, std::nullopt}},
                   {at(day, 12), {double(day), 4.0, 5.0}}}};
}

scada::DataValue MakeResult(int day) {
  const scada::ReportTable table = MakeTable(day);
  return scada::DataValue{scada::String{scada::WriteReportCsv(table)},
                          {},
                          table.period_end.time,
                          table.period_end.time};
}

std::u16string FormatTestValue(const scada::NodeId& node_id, double value) {
  return ToString16(scada::Variant{value});
}

class ReportResultModelTest : public Test {
 protected:
  std::u16string Cell(int row, int column) {
    return model_.GetCellText(row, column);
  }

  ReportResultModel model_{&FormatTestValue};
};

TEST_F(ReportResultModelTest, ShowsTheNewestResultFirst) {
  model_.SetResults(ReportResults{{MakeResult(2), MakeResult(1)}});

  EXPECT_EQ(model_.result_count(), 2);
  EXPECT_EQ(model_.GetResultTitle(0),
            u"2026-12-02 00:00 \u2013 2026-12-03 00:00");
  EXPECT_EQ(model_.row_model().GetCount(), 2);
  EXPECT_EQ(model_.row_model().GetTitle(1), u"2026-12-02 12:00");
  EXPECT_EQ(model_.column_model().GetCount(), 3);
  EXPECT_EQ(model_.column_model().GetTitle(0), u"Flow");
  EXPECT_TRUE(model_.column_model().GetTitle(1).contains(u"2026-12-01"));
  EXPECT_EQ(Cell(1, 0), u"2");
  EXPECT_EQ(Cell(0, 2), u"");
  EXPECT_EQ(model_.GetNotice(), u"");
  EXPECT_THAT(model_.GetObjects(), ElementsAre(kFlow, kLevel));
}

// A time integral is in unit-seconds, so the object's own unit would be wrong.
TEST(ReportResultModelUnitsTest, TimeIntegralIsShownBare) {
  ReportResultModel model{
      [](const scada::NodeId&, double) { return std::u16string{u"5 kW"}; }};
  scada::ReportTable table = MakeTable(1);
  const auto show = [&](const char* function) {
    table.function = function;
    model.SetResults(ReportResults{{scada::DataValue{
        scada::String{scada::WriteReportCsv(table)}, {}, {}, {}}}});
    return model.GetCellText(1, 2);
  };
  EXPECT_EQ(show("Average"), u"5 kW");
  EXPECT_EQ(show("Time Integral"), u"5");
}

// A function a newer server adds is named as the server names it.
TEST_F(ReportResultModelTest, UnknownFunctionKeepsItsName) {
  scada::ReportTable table = MakeTable(1);
  table.function = "Median";
  model_.SetResults(ReportResults{{scada::DataValue{
      scada::String{scada::WriteReportCsv(table)}, {}, {}, {}}}});
  EXPECT_EQ(model_.GetFunctionCaption(), u"Median");
}

TEST_F(ReportResultModelTest, SelectsAnEarlierResult) {
  model_.SetResults(ReportResults{{MakeResult(2), MakeResult(1)}});
  model_.Select(1);
  EXPECT_EQ(Cell(1, 0), u"1");
  EXPECT_EQ(model_.row_model().GetTitle(0), u"2026-12-01 00:00");
  // Out of range changes nothing.
  model_.Select(2);
  EXPECT_EQ(model_.selected(), 1);
}

TEST_F(ReportResultModelTest, SaysWhyThereIsNothingToShow) {
  EXPECT_FALSE(model_.GetNotice().empty());
  EXPECT_EQ(model_.column_model().GetCount(), 0);

  model_.SetResults(ReportResults{});
  const std::u16string none = model_.GetNotice();
  EXPECT_FALSE(none.empty());

  model_.SetResults(scada::Status{scada::StatusCode::Bad_Timeout});
  EXPECT_FALSE(model_.GetNotice().empty());
  EXPECT_NE(model_.GetNotice(), none);
}

TEST_F(ReportResultModelTest, UnreadableResultIsCountedAndTheRestShown) {
  model_.SetResults(ReportResults{
      {MakeResult(1),
       scada::DataValue{scada::String{"not a report"}, {}, {}, {}}}});
  EXPECT_EQ(model_.result_count(), 1);
  EXPECT_TRUE(model_.GetNotice().contains(u'1'));
}

TEST_F(ReportResultModelTest, OpensObjectsOverTheSelectedRows) {
  model_.SetResults(ReportResults{{MakeResult(2)}});

  const int columns[] = {0, 1, 2};
  const int rows[] = {0};
  const OpenContext context = model_.GetOpenContext(columns, rows);
  // The comparison column is the same object.
  EXPECT_THAT(context.node_ids, ElementsAre(kFlow, kLevel));
  EXPECT_EQ(context.time_range,
            (scada::RelativeTimeRange{At("2026-12-02T00:00:00+03:00").time,
                                      At("2026-12-02T12:00:00+03:00").time}));
}

// A saved window whose report cannot be read asks the server nothing.
TEST(ReadReportResultsTest, NoReportIsAnError) {
  TestExecutor executor;
  StrictMock<scada::MockHistoryService> history_service;
  EXPECT_FALSE(
      WaitAwaitable(executor, ReadReportResults(history_service, {})).ok());
}

TEST(ReadReportResultsTest, FollowsContinuationPoints) {
  TestExecutor executor;
  StrictMock<scada::MockHistoryService> history_service;
  const scada::NodeId report_id{7, 36};
  const scada::ByteString continuation{'x'};
  const auto is_page = [&](const scada::ByteString& point) {
    return AllOf(
        Field(&scada::HistoryReadRawDetails::node_id,
              scada::MakeNestedNodeId(report_id, "Results")),
        // An OPC UA server refuses a read with no time range.
        Field(&scada::HistoryReadRawDetails::from, Gt(scada::Now())),
        Field(&scada::HistoryReadRawDetails::to, Ne(scada::kNullTime)),
        Field(&scada::HistoryReadRawDetails::continuation_point, point));
  };
  EXPECT_CALL(history_service, HistoryReadRaw(_, is_page({})))
      .WillOnce([](scada::ServiceContext, scada::HistoryReadRawDetails)
                    -> scada::CoStatusOr<scada::HistoryReadRawResult> {
        co_return scada::HistoryReadRawResult{.values = {MakeResult(2)},
                                              .continuation_point = {'x'}};
      });
  EXPECT_CALL(history_service, HistoryReadRaw(_, is_page(continuation)))
      .WillOnce([](scada::ServiceContext, scada::HistoryReadRawDetails)
                    -> scada::CoStatusOr<scada::HistoryReadRawResult> {
        co_return scada::HistoryReadRawResult{.values = {MakeResult(1)}};
      });

  const auto results =
      WaitAwaitable(executor, ReadReportResults(history_service, report_id));
  ASSERT_TRUE(results.ok());
  EXPECT_THAT(results->values, SizeIs(2));
  EXPECT_FALSE(results->older_left);
}

// A report may keep more than a client can hold.
TEST(ReadReportResultsTest, StopsAtTheSizeLimitAndSaysSo) {
  TestExecutor executor;
  StrictMock<scada::MockHistoryService> history_service;
  const auto releases = [](bool release) {
    return Field(&scada::HistoryReadRawDetails::release_continuation_point,
                 release);
  };
  EXPECT_CALL(history_service, HistoryReadRaw(_, releases(false)))
      .WillOnce([](scada::ServiceContext, scada::HistoryReadRawDetails)
                    -> scada::CoStatusOr<scada::HistoryReadRawResult> {
        co_return scada::HistoryReadRawResult{.values = {MakeResult(2)},
                                              .continuation_point = {'x'}};
      });
  EXPECT_CALL(history_service, HistoryReadRaw(_, releases(true)))
      .WillOnce([](scada::ServiceContext, scada::HistoryReadRawDetails)
                    -> scada::CoStatusOr<scada::HistoryReadRawResult> {
        co_return scada::HistoryReadRawResult{};
      });

  const auto results = WaitAwaitable(
      executor,
      ReadReportResults(history_service, scada::NodeId{7, 36}, /*max_size=*/1));
  ASSERT_TRUE(results.ok());
  EXPECT_THAT(results->values, SizeIs(1));
  EXPECT_TRUE(results->older_left);

  ReportResultModel model{FormatTestValue};
  model.SetResults(results);
  EXPECT_EQ(model.result_count(), 1);
  EXPECT_FALSE(model.GetNotice().empty());
}

}  // namespace
