#include "modules/reports/reports_module.h"

#include "aui/dialog_service_mock.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "common/node_state.h"
#include "controller/command_registry.h"
#include "controller/command_ui_registry.h"
#include "controller/selection_model.h"
#include "core/selection_command_context.h"
#include "main_window/main_window_mock.h"
#include "model/history_node_ids.h"
#include "model/namespaces.h"
#include "model/node_id_util.h"
#include "modules/events/local_events.h"
#include "modules/summary/summary_component.h"
#include "node_service/static/static_node_service.h"
#include "profile/profile.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "scada/access_rights.h"
#include "scada/method_service_mock.h"
#include "scada/session_service_mock.h"
#include "scada/standard_node_ids.h"
#include "test/fake_opened_view.h"
#include "timed_data/timed_data_service_fake.h"

#include <gmock/gmock.h>

#include <memory>

using namespace testing;

namespace {

namespace id = scada::history::id;

constexpr scada::NodeId kReportId{1, scada::NamespaceIndexes::REPORT};
constexpr scada::NodeId kOtherId{1, scada::NamespaceIndexes::HISTORICAL_DB};

// Whether `definition` is a Summary of the report's stored results.
MATCHER(ShowsReportResults, "") {
  const WindowItem* item = arg.FindItem("Report");
  return arg.type == kSummaryWindowInfo.name && item &&
         item->GetString("path") == NodeIdToScadaString(kReportId);
}

class ReportsModuleTest : public Test {
 protected:
  ReportsModuleTest() {
    node_service_.Add({.node_id = id::ReportType,
                       .node_class = scada::NodeClass::ObjectType});
    node_service_.Add({.node_id = id::HistoricalDatabaseType,
                       .node_class = scada::NodeClass::ObjectType});
    node_service_.Add(
        {.node_id = kReportId,
         .node_class = scada::NodeClass::Object,
         .type_definition_id = id::ReportType,
         .attributes = {.display_name = scada::LocalizedText{u"Water"}}});
    node_service_.Add({.node_id = kOtherId,
                       .node_class = scada::NodeClass::Object,
                       .type_definition_id = id::HistoricalDatabaseType});
    SetRights({scada::AccessRight::kControl});
    selection_.SelectNode(node_service_.GetNode(kReportId));
  }

  void SetRights(std::initializer_list<scada::AccessRight> rights) {
    std::uint32_t mask = 0;
    for (scada::AccessRight right : rights)
      mask |= 1u << static_cast<unsigned>(right);
    ON_CALL(session_service_, GetAccessRights()).WillByDefault(Return(mask));
  }

  SelectionCommandContext context() {
    return {.selection = selection_,
            .dialog_service = dialog_service_,
            .main_window = main_window_,
            .opened_view = opened_view_};
  }

  bool IsAvailable(unsigned command_id) {
    return commands_.FindCommand(command_id)->available_handler(context());
  }

  void Execute(unsigned command_id) {
    commands_.FindCommand(command_id)->execute_handler(context());
    Drain(executor_);
  }

  TestExecutor executor_;
  NiceMock<scada::MockMethodService> method_service_;
  StaticNodeService node_service_{
      scada::services{.method_service = &method_service_}};
  FakeTimedDataService timed_data_service_;
  SelectionModel selection_{SelectionModelContext{timed_data_service_}};
  NiceMock<scada::MockSessionService> session_service_;
  LocalEvents local_events_;
  Profile profile_;
  BasicCommandRegistry<SelectionCommandContext> commands_;
  UiCommandRegistry ui_command_registry_;
  NiceMock<MockDialogService> dialog_service_;
  NiceMock<MockMainWindow> main_window_;
  FakeOpenedView opened_view_;
  ReportsModule module_{
      ReportsModuleContext{.executor_ = executor_,
                           .session_service_ = session_service_,
                           .local_events_ = local_events_,
                           .profile_ = profile_,
                           .selection_commands_ = commands_,
                           .ui_command_registry_ = ui_command_registry_}};
};

TEST_F(ReportsModuleTest, CommandsBelongToAReport) {
  EXPECT_TRUE(IsAvailable(ID_OPEN_REPORT_RESULTS));
  EXPECT_TRUE(IsAvailable(ID_RUN_REPORT));

  selection_.SelectNode(node_service_.GetNode(kOtherId));
  EXPECT_FALSE(IsAvailable(ID_OPEN_REPORT_RESULTS));
  EXPECT_FALSE(IsAvailable(ID_RUN_REPORT));
}

// Reading results takes no more than reading history; building one is a Call.
TEST_F(ReportsModuleTest, ObserverReadsResultsAndRunsNothing) {
  SetRights({});
  EXPECT_TRUE(IsAvailable(ID_OPEN_REPORT_RESULTS));
  EXPECT_FALSE(IsAvailable(ID_RUN_REPORT));
}

TEST_F(ReportsModuleTest, ShowResultsOpensThemInASummary) {
  EXPECT_CALL(main_window_, OpenView(ShowsReportResults(), _));
  Execute(ID_OPEN_REPORT_RESULTS);
}

TEST_F(ReportsModuleTest, RunNowStartsTheReportThenShowsIt) {
  InSequence sequence;
  EXPECT_CALL(method_service_, Call(kReportId, id::ReportType_Start, _, _))
      .WillOnce([](auto&&...) {
        return scada::MakeMethodCallResult(scada::StatusCode::Good);
      });
  EXPECT_CALL(main_window_, OpenView(ShowsReportResults(), _));
  Execute(ID_RUN_REPORT);
}

// Building takes long enough for the operator to close the window meanwhile.
TEST_F(ReportsModuleTest, RunNowOpensNothingInAWindowThatClosed) {
  auto closing_window = std::make_unique<NiceMock<MockMainWindow>>();
  EXPECT_CALL(*closing_window, OpenView(_, _)).Times(0);
  EXPECT_CALL(method_service_, Call(kReportId, id::ReportType_Start, _, _))
      .WillOnce([&](auto&&...) {
        closing_window.reset();
        return scada::MakeMethodCallResult(scada::StatusCode::Good);
      });
  commands_.FindCommand(ID_RUN_REPORT)
      ->execute_handler({.selection = selection_,
                         .dialog_service = dialog_service_,
                         .main_window = *closing_window,
                         .opened_view = opened_view_});
  Drain(executor_);
  EXPECT_FALSE(closing_window);
}

// A long report outlasts the request and is no failure.
TEST_F(ReportsModuleTest, LongRunIsAnnouncedAsStillBuilding) {
  EXPECT_CALL(method_service_, Call(kReportId, id::ReportType_Start, _, _))
      .WillOnce([](auto&&...) {
        return scada::MakeMethodCallResult(scada::StatusCode::Bad_Timeout);
      });
  EXPECT_CALL(main_window_, OpenView(_, _)).Times(0);
  Execute(ID_RUN_REPORT);
  ASSERT_THAT(local_events_.events(), SizeIs(1));
}

// A refused run opens nothing: the newest result there is an older one.
TEST_F(ReportsModuleTest, FailedRunOpensNoResults) {
  EXPECT_CALL(method_service_, Call(kReportId, id::ReportType_Start, _, _))
      .WillOnce([](auto&&...) {
        return scada::MakeMethodCallResult(scada::StatusCode::Bad);
      });
  EXPECT_CALL(main_window_, OpenView(_, _)).Times(0);
  Execute(ID_RUN_REPORT);
}

}  // namespace
