#include "modules/summary/summary_model.h"

#include "aui/color.h"
#include "aui/translation.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "base/test/test_time.h"
#include "common/aggregation.h"
#include "common/formula_util.h"
#include "controller/window_info.h"
#include "model/data_items_node_ids.h"
#include "modules/summary/summary_component.h"
#include "modules/summary/summary_model_util.h"
#include "node_service/static/static_node_service.h"
#include "node_service/test/fake_node_service.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "timed_data/timed_data_fake.h"
#include "timed_data/timed_data_service_fake.h"

#include <gmock/gmock.h>

using namespace testing;

namespace {

WindowItem MakeItem(std::string_view path) {
  return WindowItem{"Item"}.SetString("path", path).SetInt("width", 123);
}

scada::NodeState MakeNodeState(scada::NodeId node_id,
                               scada::NodeClass node_class,
                               scada::NodeId type_definition_id,
                               scada::NodeId parent_id = {},
                               scada::NodeId reference_type_id = {}) {
  return {.node_id = std::move(node_id),
          .node_class = node_class,
          .type_definition_id = std::move(type_definition_id),
          .parent_id = std::move(parent_id),
          .reference_type_id = std::move(reference_type_id)};
}

}  // namespace

class SummaryModelTest : public Test {
 protected:
  scada::aui::GridCell GetCellAt(int column_index, scada::Time time);

  TestExecutor executor_;
  StaticNodeService node_service_;
  FakeTimedDataService timed_data_service_;

  SummaryModel summary_model_{
      SummaryModelContext{executor_, node_service_, timed_data_service_}};
};

scada::aui::GridCell SummaryModelTest::GetCellAt(int column_index,
                                                 scada::Time time) {
  int row_index = summary_model_.GetRowForTime(time);

  scada::aui::GridCell cell{.row = row_index, .column = column_index};
  summary_model_.GetCell(cell);

  return cell;
}

TEST_F(SummaryModelTest, AddColumn) {
  timed_data_service_.AddTimedData("item1");
  timed_data_service_.AddTimedData("item2");

  summary_model_.Load(
      WindowDefinition{kSummaryWindowInfo}.AddItem(MakeItem("item1")));

  // ACT
  int column_index = summary_model_.AddColumn("item2");

  ASSERT_EQ(column_index, 1);
  EXPECT_EQ(summary_model_.column_model().GetCount(), 2);
  EXPECT_EQ(summary_model_.column_model().GetTitle(1), u"item2");
}

// Backlog 962: a summary saved with more columns than it holds lost the rest
// on reopen without a word. The cap stays, and now refuses at add time too,
// so what is saved can be restored, and both refusals are counted and said.
TEST_F(SummaryModelTest, ColumnCapRefusesAndCountsTheItemsPastIt) {
  WindowDefinition definition{kSummaryWindowInfo};
  for (size_t i = 0; i < kMaxColumnCount + 2; ++i) {
    auto formula = "item" + std::to_string(i);
    timed_data_service_.AddTimedData(formula);
    definition.AddItem(MakeItem(formula));
  }
  int notices = 0;
  summary_model_.notice_changed_handler = [&] { ++notices; };

  summary_model_.Load(definition);

  EXPECT_EQ(summary_model_.column_model().GetCount(),
            static_cast<int>(kMaxColumnCount));
  EXPECT_EQ(summary_model_.dropped_column_count(), 2u);
  EXPECT_GT(notices, 0);
  EXPECT_EQ(summary_model_.GetNotice(), SummaryModel::ColumnLimitNotice(2));

  // Adding past the cap is refused the same way.
  timed_data_service_.AddTimedData("extra");
  EXPECT_EQ(summary_model_.AddColumn("extra"), -1);
  EXPECT_EQ(summary_model_.dropped_column_count(), 3u);
  EXPECT_EQ(summary_model_.column_model().GetCount(),
            static_cast<int>(kMaxColumnCount));
}

TEST_F(SummaryModelTest, TheCapCountsColumnsNotOtherStoredItems) {
  // The cap used to count every item of the definition, so a stored time
  // range or grid state could push the last column out.
  WindowDefinition definition{kSummaryWindowInfo};
  definition.AddItem("State");
  for (size_t i = 0; i < kMaxColumnCount; ++i) {
    auto formula = "item" + std::to_string(i);
    timed_data_service_.AddTimedData(formula);
    definition.AddItem(MakeItem(formula));
  }

  summary_model_.Load(definition);

  EXPECT_EQ(summary_model_.column_model().GetCount(),
            static_cast<int>(kMaxColumnCount));
  EXPECT_EQ(summary_model_.dropped_column_count(), 0u);
  EXPECT_TRUE(summary_model_.GetNotice().empty());
}

TEST_F(SummaryModelTest, AddContainedItemExpandsGroupOnExecutor) {
  const scada::NodeId group_id{1, 1};
  const scada::NodeId organized_item_id{2, 1};
  const scada::NodeId component_group_id{3, 1};
  const scada::NodeId component_item_id{4, 1};

  node_service_.Add(MakeNodeState(group_id, scada::NodeClass::Object,
                                  scada::id::BaseObjectType));
  node_service_.Add(MakeNodeState(organized_item_id, scada::NodeClass::Variable,
                                  scada::id::BaseVariableType, group_id,
                                  scada::id::Organizes));
  node_service_.Add(MakeNodeState(component_group_id, scada::NodeClass::Object,
                                  scada::id::BaseObjectType, group_id,
                                  scada::id::HasComponent));
  node_service_.Add(MakeNodeState(component_item_id, scada::NodeClass::Variable,
                                  scada::id::BaseVariableType,
                                  component_group_id, scada::id::Organizes));
  timed_data_service_.AddTimedData(MakeNodeIdFormula(organized_item_id));
  timed_data_service_.AddTimedData(MakeNodeIdFormula(component_item_id));

  // Establish the model time range; columns connect their `TimedDataSpec`
  // with it, and a null range violates `TimedDataSpec::SetRange` invariants.
  summary_model_.Load(WindowDefinition{kSummaryWindowInfo});

  summary_model_.AddContainedItem(group_id, 0);
  EXPECT_EQ(summary_model_.column_model().GetCount(), 0);

  Drain(executor_);

  EXPECT_EQ(summary_model_.column_model().GetCount(), 2);
  std::vector<std::u16string> titles{summary_model_.column_model().GetTitle(0),
                                     summary_model_.column_model().GetTitle(1)};
  EXPECT_THAT(titles, UnorderedElementsAre(u"TS.2", u"TS.4"));
}

// Backlog 727: the view can close while the group it was given expands.
TEST_F(SummaryModelTest, ModelGoneWhileAGroupExpandsAddsNothing) {
  const scada::NodeId group_id{1, 1};
  const scada::NodeId item_id{2, 1};
  node_service_.Add(MakeNodeState(group_id, scada::NodeClass::Object,
                                  scada::id::BaseObjectType));
  node_service_.Add(MakeNodeState(item_id, scada::NodeClass::Variable,
                                  scada::id::BaseVariableType, group_id,
                                  scada::id::Organizes));
  timed_data_service_.AddTimedData(MakeNodeIdFormula(item_id));

  auto model = std::make_unique<SummaryModel>(
      SummaryModelContext{executor_, node_service_, timed_data_service_});
  model->Load(WindowDefinition{kSummaryWindowInfo});
  model->AddContainedItem(group_id, 0);
  model.reset();

  // Without the check this adds a column to the freed model and crashes.
  Drain(executor_);
}

TEST_F(SummaryModelTest, HourlySummaryForDayShows24Rows) {
  auto start_time = TestTimeFromString("15 Nov 2004 10:00:00 UTC");
  auto time_range =
      scada::RelativeTimeRange{start_time, start_time + std::chrono::hours(24)};

  auto timed_data = timed_data_service_.AddTimedData("item1");

  for (int i = 0; i < 24; ++i) {
    auto timestamp = start_time + std::chrono::hours(i);
    timed_data->data_values.emplace_back(/*value=*/i,
                                         /*qualifier=*/scada::Qualifier{},
                                         /*source_timestamp=*/timestamp,
                                         /*server_timestamp=*/timestamp);
  }

  // ACT
  summary_model_.Load(WindowDefinition{kSummaryWindowInfo}
                          .AddItem(MakeItem("item1"))
                          .AddItem("scada::RelativeTimeRange", time_range));

  EXPECT_EQ(summary_model_.GetTimeRange(), time_range);
  EXPECT_EQ(summary_model_.row_model().GetCount(), 24);
  EXPECT_EQ(summary_model_.GetRowTime(0), start_time);
  EXPECT_EQ(summary_model_.GetRowTime(23), start_time + std::chrono::hours(23));
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/0, /*column=*/0), u"0");
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/23, /*column=*/0), u"23");
}

// A cell beyond the signal's limit read like any other (UX audit 2026-11-25,
// item 5.2): «142 МВт» above an alarm limit of 138 went unflagged.
TEST_F(SummaryModelTest, ACellBeyondALimitIsMarkedWithAnArrowAndColour) {
  FakeNodeService nodes;
  nodes.Add(scada::NodeState{.node_id = scada::NodeId{800, 12},
                             .node_class = scada::NodeClass::VariableType});
  const NodeRef node = nodes.Add(scada::NodeState{
      .node_id = scada::NodeId{700, 12},
      .node_class = scada::NodeClass::Variable,
      .type_definition_id = scada::NodeId{800, 12},
      .properties = {{scada::data_items::id::AnalogItemType_LimitHiHi, 138.0},
                     {scada::data_items::id::AnalogItemType_LimitHi, 133.0},
                     {scada::data_items::id::AnalogItemType_LimitLo, 118.0}}});

  auto start_time = TestTimeFromString("15 Nov 2004 10:00:00 UTC");
  auto time_range =
      scada::RelativeTimeRange{start_time, start_time + std::chrono::hours(4)};
  auto timed_data = timed_data_service_.AddTimedData("item1");
  timed_data->node = node;
  timed_data->ready_ranges = {{start_time, start_time + std::chrono::hours(4)}};
  const double readings[] = {125, 135, 142, 110};
  for (int i = 0; i < 4; ++i) {
    auto timestamp = start_time + std::chrono::hours(i);
    timed_data->data_values.emplace_back(readings[i], scada::Qualifier{},
                                         timestamp, timestamp);
  }

  summary_model_.Load(WindowDefinition{kSummaryWindowInfo}
                          .AddItem(MakeItem("item1"))
                          .AddItem("scada::RelativeTimeRange", time_range));
  executor_.Poll();

  const auto cell = [&](int row) {
    scada::aui::GridCell grid_cell{.row = row, .column = 0};
    summary_model_.GetCell(grid_cell);
    return grid_cell;
  };
  EXPECT_EQ(cell(0).text, u"125");
  EXPECT_TRUE(scada::aui::IsTransparent(cell(0).text_color));
  EXPECT_EQ(cell(1).text, u"\u25B2 135");
  EXPECT_EQ(cell(2).text, u"\u25B2 142");
  EXPECT_FALSE(scada::aui::IsTransparent(cell(1).text_color));
  EXPECT_NE(scada::aui::ColorToString(cell(2).text_color),
            scada::aui::ColorToString(cell(1).text_color))
      << "an alarm breach and a warning breach must not look alike";
  EXPECT_EQ(cell(3).text, u"\u25BC 110");
}

// A count is not a reading: comparing it with the limits means nothing.
TEST(SummaryModelUtilTest,
     CountsIntegralsAndConsumptionAreNeverComparedToLimits) {
  EXPECT_TRUE(IsComparableWithLimits(scada::id::AggregateFunction_End, false));
  EXPECT_TRUE(
      IsComparableWithLimits(scada::id::AggregateFunction_Average, false));
  EXPECT_FALSE(
      IsComparableWithLimits(scada::id::AggregateFunction_Count, false));
  EXPECT_FALSE(
      IsComparableWithLimits(scada::id::AggregateFunction_Total, false));
  EXPECT_FALSE(IsComparableWithLimits(scada::id::AggregateFunction_End, true));
}

TEST_F(SummaryModelTest, TheAggregateIsNamedInTheMenusWords) {
  auto start_time = TestTimeFromString("15 Nov 2004 10:00:00 UTC");
  timed_data_service_.AddTimedData("item1");
  summary_model_.Load(
      WindowDefinition{kSummaryWindowInfo}
          .AddItem(MakeItem("item1"))
          .AddItem("scada::RelativeTimeRange",
                   scada::RelativeTimeRange{
                       start_time, start_time + std::chrono::hours(4)}));
  EXPECT_EQ(summary_model_.GetAggregateCaption(), Translate("Last"));
  summary_model_.SetAggregateType(scada::id::AggregateFunction_Average);
  EXPECT_EQ(summary_model_.GetAggregateCaption(), Translate("Average"));
  summary_model_.SetConsumption();
  EXPECT_EQ(summary_model_.GetAggregateCaption(), Translate("Consumption"));
}

// Consumption reads each hour's last counter reading and shows how much it
// grew since the last reading before it: the first row from the hour before
// the period, an hour with no reading as 0. It survives a save and reopen, and
// a printout names it rather than the Last it is read through.
TEST_F(SummaryModelTest, ConsumptionShowsHowMuchACounterGrewPerInterval) {
  const auto start_time = TestTimeFromString("15 Nov 2004 10:00:00 UTC");
  const auto time_range =
      scada::RelativeTimeRange{start_time, start_time + std::chrono::hours(4)};

  auto timed_data = timed_data_service_.AddTimedData("item1");
  const std::pair<int, double> readings[] = {
      {-1, 100}, {0, 110}, {2, 130}, {3, 175}};
  for (const auto& [hour, value] : readings) {
    const auto timestamp = start_time + std::chrono::hours(hour);
    timed_data->data_values.emplace_back(value, scada::Qualifier{}, timestamp,
                                         timestamp);
  }

  const auto window_def =
      WindowDefinition{kSummaryWindowInfo}
          .AddItem(MakeItem("item1"))
          .AddItem("scada::RelativeTimeRange", time_range)
          .AddItem("Interval", std::chrono::hours(1))
          .AddItem("AggregateType", scada::id::AggregateFunction_End)
          .AddItem(WindowItem{"Consumption"});
  summary_model_.Load(window_def);

  ASSERT_TRUE(summary_model_.consumption());
  ASSERT_EQ(summary_model_.row_model().GetCount(), 4);
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/0, /*column=*/0), u"10");
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/1, /*column=*/0), u"0");
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/2, /*column=*/0), u"20");
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/3, /*column=*/0), u"45");

  EXPECT_TRUE(summary_model_.GetExportDescription().starts_with(
      Translate("Consumption")));

  WindowDefinition saved{kSummaryWindowInfo};
  summary_model_.Save(saved);
  EXPECT_EQ(saved, window_def);

  // Choosing an aggregate turns it off and shows the readings again.
  summary_model_.SetAggregateType(scada::id::AggregateFunction_End);
  EXPECT_FALSE(summary_model_.consumption());
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/0, /*column=*/0), u"110");
}

// Comparing sets the same item's earlier window beside it, row for row: a day
// earlier here. The comparison column is not an item: it is not saved, and
// deleting it deletes the item with it.
TEST_F(SummaryModelTest, ComparisonSetsTheEarlierWindowBesideEachItem) {
  const auto start_time = TestTimeFromString("15 Nov 2004 10:00:00 UTC");
  const auto time_range =
      scada::RelativeTimeRange{start_time, start_time + std::chrono::hours(2)};

  auto timed_data = timed_data_service_.AddTimedData("item1");
  for (int hour : {-24, -23, 0, 1}) {
    const auto timestamp = start_time + std::chrono::hours(hour);
    timed_data->data_values.emplace_back(hour, scada::Qualifier{}, timestamp,
                                         timestamp);
  }

  const auto window_def =
      WindowDefinition{kSummaryWindowInfo}
          .AddItem(MakeItem("item1"))
          .AddItem("scada::RelativeTimeRange", time_range)
          .AddItem("Interval", std::chrono::hours(1))
          .AddItem("AggregateType", scada::id::AggregateFunction_End);
  summary_model_.Load(window_def);
  ASSERT_EQ(summary_model_.column_model().GetCount(), 1);

  summary_model_.SetComparison(PeriodComparison::kDayEarlier);
  ASSERT_EQ(summary_model_.column_model().GetCount(), 2);
  EXPECT_FALSE(summary_model_.IsComparisonColumn(0));
  EXPECT_TRUE(summary_model_.IsComparisonColumn(1));
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/0, /*column=*/0), u"0");
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/1, /*column=*/0), u"1");
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/0, /*column=*/1), u"-24");
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/1, /*column=*/1), u"-23");
  EXPECT_NE(summary_model_.column_model().GetTitle(1),
            summary_model_.column_model().GetTitle(0));

  // Saved as a setting, not as a second item.
  WindowDefinition saved{kSummaryWindowInfo};
  summary_model_.Save(saved);
  EXPECT_EQ(std::ranges::count_if(
                saved.items,
                [](const WindowItem& item) { return item.name_is("Item"); }),
            1);
  SummaryModel reopened{
      SummaryModelContext{executor_, node_service_, timed_data_service_}};
  reopened.Load(saved);
  EXPECT_EQ(reopened.comparison(), PeriodComparison::kDayEarlier);
  EXPECT_EQ(reopened.column_model().GetCount(), 2);

  // An item added while comparing brings its comparison column along.
  timed_data_service_.AddTimedData("item2");
  EXPECT_EQ(summary_model_.AddColumn("item2"), 2);
  EXPECT_EQ(summary_model_.column_model().GetCount(), 4);
  EXPECT_TRUE(summary_model_.IsComparisonColumn(3));

  summary_model_.DeleteColumn(1);
  EXPECT_EQ(summary_model_.column_model().GetCount(), 2);
  EXPECT_FALSE(summary_model_.IsComparisonColumn(0));

  summary_model_.SetComparison(PeriodComparison::kNone);
  EXPECT_EQ(summary_model_.column_model().GetCount(), 1);
}

// The previous period is as long as the shown one and ends where it starts.
TEST_F(SummaryModelTest, ThePreviousPeriodEndsWhereTheShownOneStarts) {
  const auto start_time = TestTimeFromString("15 Nov 2004 10:00:00 UTC");
  summary_model_.SetParams(
      scada::RelativeTimeRange{start_time, start_time + std::chrono::hours(6)},
      scada::AggregateFilter{scada::GetLocalAggregateStartTime(),
                             std::chrono::hours(1),
                             scada::NodeId{scada::id::AggregateFunction_End}});
  summary_model_.SetComparison(PeriodComparison::kPreviousPeriod);
  EXPECT_EQ(summary_model_.comparison_shift(), std::chrono::hours(6));
  summary_model_.SetComparison(PeriodComparison::kWeekEarlier);
  EXPECT_EQ(summary_model_.comparison_shift(), std::chrono::weeks(1));
}

// A printout names the method and interval the operator chose (backlog 875),
// and the export's row column says which end of the interval a row is — it
// was the literal English "Time" (backlog 912).
TEST_F(SummaryModelTest, ExportDescribesMethodAndInterval) {
  summary_model_.SetParams(
      scada::RelativeTimeRange{scada::RelativeTimeRange::Type::Day},
      scada::AggregateFilter{
          scada::GetLocalAggregateStartTime(), std::chrono::hours(1),
          scada::NodeId{scada::id::AggregateFunction_Maximum}});

  EXPECT_EQ(summary_model_.GetExportDescription(), u"Maximum, 1-Hour");

  auto export_data = summary_model_.GetExportData();
  auto* grid = std::get_if<ExportModel::GridExportData>(&export_data);
  ASSERT_NE(grid, nullptr);
  EXPECT_EQ(grid->row_title_column.title, u"Time (interval start)");
}

// The time-weighted aggregates (backlog 870) are named in a printout, and the
// integral is shown without the item's units, which it is not measured in.
TEST_F(SummaryModelTest, TimeWeightedAggregatesAreNamedAndUnitless) {
  summary_model_.SetParams(
      scada::RelativeTimeRange{scada::RelativeTimeRange::Type::Day},
      scada::AggregateFilter{
          scada::GetLocalAggregateStartTime(), std::chrono::hours(1),
          scada::NodeId{scada::id::AggregateFunction_TimeAverage2}});
  EXPECT_EQ(summary_model_.GetExportDescription(), u"Time Average, 1-Hour");

  EXPECT_TRUE(SummaryModel::IsCustomUnits(
      scada::NodeId{scada::id::AggregateFunction_Total}));
  EXPECT_FALSE(SummaryModel::IsCustomUnits(
      scada::NodeId{scada::id::AggregateFunction_TimeAverage2}));
}

// Backlog 1015: a 2.5.7 Server has no Time Average and answers Time Integral
// with a plain sum, with no error to say so. The summary asks the Server for a
// node 2.6 added -- unknown to this empty node service, as to a 2.5.7 Server --
// and then shows blank cells and says Server 2.6 is required.
TEST_F(SummaryModelTest, TimeIntegralOnAServerBefore26IsBlankAndExplained) {
  timed_data_service_.AddTimedData("item1");
  summary_model_.Load(
      WindowDefinition{kSummaryWindowInfo}.AddItem(MakeItem("item1")));
  int notices = 0;
  summary_model_.notice_changed_handler = [&] { ++notices; };

  summary_model_.SetAggregateType(
      scada::NodeId{scada::id::AggregateFunction_Total});
  EXPECT_FALSE(summary_model_.IsAggregateUnsupported());
  Drain(executor_);

  EXPECT_TRUE(summary_model_.IsAggregateUnsupported());
  EXPECT_GE(notices, 2);
  EXPECT_NE(summary_model_.GetNotice().find(u"2.6"), std::u16string::npos);
  EXPECT_NE(summary_model_.GetNotice().find(u"Time Integral"),
            std::u16string::npos);
  scada::aui::GridCell cell{.row = 0, .column = 0};
  summary_model_.GetCell(cell);
  EXPECT_TRUE(cell.text.empty());

  // The other methods still work on the same Server.
  summary_model_.SetAggregateType(
      scada::NodeId{scada::id::AggregateFunction_Start});
  EXPECT_FALSE(summary_model_.IsAggregateUnsupported());
  EXPECT_EQ(summary_model_.GetNotice().find(u"2.6"), std::u16string::npos);
}

// Backlog 1071: a Server before 2.6 counts Bad samples into Average, Minimum,
// Maximum and Count, and reads an all-negative Maximum as about 0 (both fixed
// by c89d3208a). The cells are shown, but the notice says they may be wrong,
// naming the method -- and only Maximum mentions the negative values.
TEST_F(SummaryModelTest, MaximumOnAServerBefore26IsShownWithACaveat) {
  timed_data_service_.AddTimedData("item1");
  summary_model_.Load(
      WindowDefinition{kSummaryWindowInfo}.AddItem(MakeItem("item1")));
  int notices = 0;
  summary_model_.notice_changed_handler = [&] { ++notices; };

  summary_model_.SetAggregateType(
      scada::NodeId{scada::id::AggregateFunction_Maximum});
  EXPECT_FALSE(summary_model_.IsAggregateUnreliable());
  EXPECT_FALSE(summary_model_.IsAggregateWithheld());
  EXPECT_EQ(summary_model_.GetNotice().find(u"2.6"), std::u16string::npos);
  Drain(executor_);

  EXPECT_TRUE(summary_model_.IsAggregateUnreliable());
  EXPECT_FALSE(summary_model_.IsAggregateUnsupported());
  EXPECT_FALSE(summary_model_.IsAggregateWithheld());
  EXPECT_GE(notices, 2);
  const std::u16string notice = summary_model_.GetNotice();
  EXPECT_NE(notice.find(u"Maximum: "), std::u16string::npos);
  EXPECT_NE(notice.find(u"2.6"), std::u16string::npos);
  EXPECT_NE(notice.find(u"below zero"), std::u16string::npos);
  EXPECT_NE(notice.find(u"Bad-quality"), std::u16string::npos);
  // Not the "requires 2.6" sentence: the values are there.
  EXPECT_EQ(notice.find(u"does not support"), std::u16string::npos);
}

TEST_F(SummaryModelTest, AverageMinimumCountOnAServerBefore26AreCaveated) {
  timed_data_service_.AddTimedData("item1");
  summary_model_.Load(
      WindowDefinition{kSummaryWindowInfo}.AddItem(MakeItem("item1")));
  summary_model_.SetAggregateType(
      scada::NodeId{scada::id::AggregateFunction_Average});
  Drain(executor_);

  for (auto [id, title] : {
           std::pair{scada::id::AggregateFunction_Average, u"Average: "},
           std::pair{scada::id::AggregateFunction_Minimum, u"Minimum: "},
           std::pair{scada::id::AggregateFunction_Count, u"Count: "},
       }) {
    SCOPED_TRACE(testing::Message() << id);
    summary_model_.SetAggregateType(scada::NodeId{id});
    EXPECT_TRUE(summary_model_.IsAggregateUnreliable());
    const std::u16string notice = summary_model_.GetNotice();
    EXPECT_NE(notice.find(title), std::u16string::npos);
    EXPECT_NE(notice.find(u"Bad-quality"), std::u16string::npos);
    EXPECT_EQ(notice.find(u"below zero"), std::u16string::npos);
  }

  // First and Last were right before 2.6.
  summary_model_.SetAggregateType(
      scada::NodeId{scada::id::AggregateFunction_End});
  EXPECT_FALSE(summary_model_.IsAggregateUnreliable());
  EXPECT_EQ(summary_model_.GetNotice().find(u"2.6"), std::u16string::npos);
}

TEST_F(SummaryModelTest, MaximumOnA26ServerHasNoCaveat) {
  node_service_.Add(
      scada::NodeState{.node_id = scada::data_items::id::DataItemControlType,
                       .node_class = scada::NodeClass::ObjectType});
  timed_data_service_.AddTimedData("item1");
  summary_model_.Load(
      WindowDefinition{kSummaryWindowInfo}.AddItem(MakeItem("item1")));

  summary_model_.SetAggregateType(
      scada::NodeId{scada::id::AggregateFunction_Maximum});
  Drain(executor_);

  EXPECT_FALSE(summary_model_.IsAggregateUnreliable());
  EXPECT_EQ(summary_model_.GetNotice().find(u"2.6"), std::u16string::npos);
}

// Backlog 1029: until the Server says which version it is, a Time Integral
// cell may hold a 2.5.7 Server's plain sum. It stays blank -- so a print or
// export taken in that window carries nothing wrong -- and shows once a 2.6
// Server answers. The notice says nothing while the check is pending.
TEST_F(SummaryModelTest, TimeIntegralIsBlankUntilTheServerVersionIsKnown) {
  node_service_.Add(
      scada::NodeState{.node_id = scada::data_items::id::DataItemControlType,
                       .node_class = scada::NodeClass::ObjectType});
  auto start_time = TestTimeFromString("15 Nov 2004 10:00:00 UTC");
  auto timed_data = timed_data_service_.AddTimedData("item1");
  for (int i = 0; i < 24; ++i) {
    auto timestamp = start_time + std::chrono::hours(i);
    timed_data->data_values.emplace_back(/*value=*/i,
                                         /*qualifier=*/scada::Qualifier{},
                                         /*source_timestamp=*/timestamp,
                                         /*server_timestamp=*/timestamp);
  }
  summary_model_.Load(
      WindowDefinition{kSummaryWindowInfo}
          .AddItem(MakeItem("item1"))
          .AddItem("scada::RelativeTimeRange",
                   scada::RelativeTimeRange{
                       start_time, start_time + std::chrono::hours(24)}));
  ASSERT_EQ(summary_model_.GetCellText(/*row=*/23, /*column=*/0), u"23");

  summary_model_.SetAggregateType(
      scada::NodeId{scada::id::AggregateFunction_Total});

  EXPECT_TRUE(summary_model_.IsAggregateWithheld());
  EXPECT_FALSE(summary_model_.IsAggregateUnsupported());
  EXPECT_EQ(summary_model_.GetCellText(/*row=*/23, /*column=*/0), u"");
  EXPECT_EQ(summary_model_.GetNotice().find(u"2.6"), std::u16string::npos);

  // The view has to be told: the values it drew blank are now there.
  int model_changes = 0;
  boost::signals2::scoped_connection connection =
      summary_model_.SubscribeModelChanged(
          [&](scada::aui::GridModel&) { ++model_changes; });
  Drain(executor_);

  EXPECT_FALSE(summary_model_.IsAggregateWithheld());
  EXPECT_GE(model_changes, 1);
  EXPECT_NE(summary_model_.GetCellText(/*row=*/23, /*column=*/0), u"");
}

// Backlog 1035: a probe that times out or loses the session says nothing about
// the Server. It used to be read as "2.6", so a 2.5.7 Server's plain sum was
// shown as a Time Integral and never asked about again. Now it decides
// nothing -- the cells stay withheld -- and the next column change asks again.
TEST_F(SummaryModelTest, AFailedVersionProbeDecidesNothingAndIsAskedAgain) {
  // A node service whose answer for the probe's node the test sets, so the
  // probe can fail for a reason other than "unknown node".
  FakeNodeService node_service;
  node_service.SetStatus(scada::data_items::id::DataItemControlType,
                         scada::Status{scada::StatusCode::Bad_Timeout});
  SummaryModel summary_model{
      SummaryModelContext{executor_, node_service, timed_data_service_}};
  timed_data_service_.AddTimedData("item1");
  timed_data_service_.AddTimedData("item2");
  summary_model.Load(
      WindowDefinition{kSummaryWindowInfo}.AddItem(MakeItem("item1")));

  summary_model.SetAggregateType(
      scada::NodeId{scada::id::AggregateFunction_Total});
  Drain(executor_);

  EXPECT_TRUE(summary_model.IsAggregateWithheld());
  EXPECT_FALSE(summary_model.IsAggregateUnsupported());
  EXPECT_EQ(summary_model.GetNotice().find(u"2.6"), std::u16string::npos);

  // The session serves again, and the Server turns out to be 2.5.7.
  node_service.SetStatus(scada::data_items::id::DataItemControlType,
                         scada::Status{scada::StatusCode::Bad_WrongNodeId});
  summary_model.AddColumn("item2");
  Drain(executor_);

  EXPECT_TRUE(summary_model.IsAggregateUnsupported());
  EXPECT_NE(summary_model.GetNotice().find(u"2.6"), std::u16string::npos);
}

TEST_F(SummaryModelTest, TimeAverageOnA26ServerIsShown) {
  node_service_.Add(
      scada::NodeState{.node_id = scada::data_items::id::DataItemControlType,
                       .node_class = scada::NodeClass::ObjectType});
  timed_data_service_.AddTimedData("item1");
  summary_model_.Load(
      WindowDefinition{kSummaryWindowInfo}.AddItem(MakeItem("item1")));

  summary_model_.SetAggregateType(
      scada::NodeId{scada::id::AggregateFunction_TimeAverage2});
  Drain(executor_);

  EXPECT_FALSE(summary_model_.IsAggregateUnsupported());
  EXPECT_EQ(summary_model_.GetNotice().find(u"2.6"), std::u16string::npos);
}

TEST_F(SummaryModelTest, Load) {
  timed_data_service_.AddTimedData("item1");
  timed_data_service_.AddTimedData("item2");

  auto time_range =
      scada::RelativeTimeRange{TestTimeFromString("15 Nov 2004 12:45:26 UTC"),
                               TestTimeFromString("16 Nov 2004 12:45:26 UTC")};

  auto window_def =
      WindowDefinition{kSummaryWindowInfo}
          .AddItem(MakeItem("item1"))
          .AddItem(MakeItem("item2"))
          .AddItem("scada::RelativeTimeRange", time_range)
          .AddItem("Interval", std::chrono::minutes(30))
          .AddItem("AggregateType", scada::id::AggregateFunction_Maximum);

  summary_model_.Load(window_def);

  EXPECT_EQ(scada::id::AggregateFunction_Maximum,
            summary_model_.aggregate_type());

  EXPECT_EQ(std::chrono::minutes(30), summary_model_.interval());
  EXPECT_EQ(time_range, summary_model_.time_range());

  ASSERT_EQ(summary_model_.row_model().GetCount(), 49);  // 30-min interval

  EXPECT_EQ(summary_model_.GetRowTime(0),
            TestTimeFromString("15 Nov 2004 12:30:00 UTC"));

  EXPECT_EQ(summary_model_.GetRowTime(48),
            TestTimeFromString("16 Nov 2004 12:30:00 UTC"));

  EXPECT_EQ(48, summary_model_.GetRowForTime(
                    TestTimeFromString("16 Nov 2004 12:56:43 UTC")));
}

TEST_F(SummaryModelTest, Save) {
  timed_data_service_.AddTimedData("item1");
  timed_data_service_.AddTimedData("item2");

  auto window_def =
      WindowDefinition{kSummaryWindowInfo}
          .AddItem(MakeItem("item1"))
          .AddItem(MakeItem("item2"))
          .AddItem("scada::RelativeTimeRange",
                   scada::RelativeTimeRange{
                       TestTimeFromString("15 Nov 2004 12:45:26 UTC"),
                       TestTimeFromString("16 Nov 2004 12:45:26 UTC")})
          .AddItem("Interval", std::chrono::minutes(30))
          .AddItem("AggregateType", scada::id::AggregateFunction_Maximum);

  summary_model_.Load(window_def);

  WindowDefinition window_definition{kSummaryWindowInfo};
  summary_model_.Save(window_definition);
  EXPECT_EQ(window_def, window_definition);
}

TEST_F(SummaryModelTest, CellsAreGreyWhileLoading) {
  auto timed_data = timed_data_service_.AddTimedData("item1");

  timed_data->ready_ranges = {{TestTimeFromString("15 Nov 2004 14:00:00 UTC"),
                               TestTimeFromString("15 Nov 2004 15:00:00 UTC")}};

  summary_model_.Load(
      WindowDefinition{kSummaryWindowInfo}
          .AddItem(MakeItem("item1"))
          .AddItem("scada::RelativeTimeRange",
                   scada::RelativeTimeRange{
                       TestTimeFromString("15 Nov 2004 12:45:26 UTC"),
                       TestTimeFromString("16 Nov 2004 12:45:26 UTC")})
          .AddItem("Interval", std::chrono::minutes(30))
          .AddItem("AggregateType", scada::id::AggregateFunction_Maximum));

  EXPECT_EQ(scada::aui::ColorRole::Disabled,
            GetCellAt(/*column_index=*/0,
                      TestTimeFromString("15 Nov 2004 13:30:00 UTC"))
                .color_role);

  EXPECT_EQ(scada::aui::ColorRole::Default,
            GetCellAt(/*column_index=*/0,
                      TestTimeFromString("15 Nov 2004 14:00:00 UTC"))
                .color_role);

  EXPECT_EQ(scada::aui::ColorRole::Default,
            GetCellAt(/*column_index=*/0,
                      TestTimeFromString("15 Nov 2004 14:30:00 UTC"))
                .color_role);

  EXPECT_EQ(scada::aui::ColorRole::Disabled,
            GetCellAt(/*column_index=*/0,
                      TestTimeFromString("15 Nov 2004 15:00:00 UTC"))
                .color_role);
}
