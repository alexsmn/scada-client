#include "modules/summary/summary_report.h"

#include "base/test/test_executor.h"
#include "model/history_node_ids.h"
#include "modules/summary/summary_component.h"
#include "modules/summary/summary_model.h"
#include "node_service/static/static_node_service.h"
#include "profile/window_definition.h"
#include "scada/standard_node_ids.h"
#include "timed_data/timed_data_fake.h"
#include "timed_data/timed_data_service_fake.h"

#include <gmock/gmock.h>

using namespace testing;
using namespace std::chrono_literals;

namespace {

namespace id = scada::history::id;

class SummaryReportTest : public Test {
 protected:
  void AddObject(const std::string& formula, const scada::NodeId& node_id) {
    node_service_.Add({.node_id = node_id,
                       .node_class = scada::NodeClass::Variable,
                       .type_definition_id = scada::id::BaseVariableType});
    timed_data_service_.AddTimedData(formula)->node =
        node_service_.GetNode(node_id);
  }

  scada::Variant Property(const SummaryReport& report,
                          const scada::NodeId& property_id) {
    for (const auto& [prop_id, value] : report.node_state.properties) {
      if (prop_id == property_id)
        return value;
    }
    return {};
  }

  TestExecutor executor_;
  StaticNodeService node_service_;
  FakeTimedDataService timed_data_service_;
  SummaryModel model_{
      SummaryModelContext{executor_, node_service_, timed_data_service_}};
};

TEST_F(SummaryReportTest, RepeatsWhatTheSummaryShows) {
  AddObject("{TIT.1}", {1, 2});
  AddObject("{TIT.2}", {2, 2});
  timed_data_service_.AddTimedData("{TIT.1} * 2");
  model_.Load(WindowDefinition{kSummaryWindowInfo});
  model_.AddColumn("{TIT.1}");
  model_.AddColumn("{TIT.1} * 2");
  model_.AddColumn("{TIT.2}");
  model_.SetTimeRange(scada::RelativeTimeRange::Type::PreviousMonth);
  model_.SetInterval(24h);
  model_.SetConsumption();
  model_.SetComparison(PeriodComparison::kPreviousPeriod);

  const std::optional<SummaryReport> report =
      MakeSummaryReport(model_, u"Water", "Europe/Moscow");
  ASSERT_TRUE(report);
  EXPECT_EQ(report->skipped_column_count, 1);
  EXPECT_EQ(report->node_state.parent_id, id::Reports);
  EXPECT_EQ(Property(*report, id::ReportType_Items),
            scada::Variant{scada::String{"TIT.1;TIT.2"}});
  EXPECT_EQ(Property(*report, id::ReportType_Period), scada::Variant{2});
  EXPECT_EQ(Property(*report, id::ReportType_Recurrence), scada::Variant{2});
  EXPECT_EQ(Property(*report, id::ReportType_Interval), scada::Variant{1440});
  EXPECT_EQ(Property(*report, id::ReportType_Function), scada::Variant{8});
  EXPECT_EQ(Property(*report, id::ReportType_Comparison), scada::Variant{3});
  EXPECT_EQ(Property(*report, id::ReportType_TimeZone),
            scada::Variant{scada::String{"Europe/Moscow"}});
}

TEST_F(SummaryReportTest, NeedsAnObject) {
  timed_data_service_.AddTimedData("1 + 2");
  model_.Load(WindowDefinition{kSummaryWindowInfo});
  model_.AddColumn("1 + 2");
  EXPECT_FALSE(MakeSummaryReport(model_, u"Sum", "Europe/Moscow"));
}

}  // namespace
