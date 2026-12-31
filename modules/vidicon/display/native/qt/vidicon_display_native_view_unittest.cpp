#include "vidicon/display/native/qt/vidicon_display_native_view.h"

#include "aui/models/menu_model.h"
#include "aui/test/app_environment.h"
#include "base/test/awaitable_test.h"
#include "controller/command_handler.h"
#include "controller/test/controller_environment.h"
#include "node_service/node_ref.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "timed_data/timed_data_mock.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

namespace {

using testing::_;
using testing::HasSubstr;
using testing::NiceMock;
using testing::Return;

// The shell's manual input command, as this view resolves it.
class FakeManualInputCommand final : public CommandHandler {
 public:
  bool IsCommandEnabled(unsigned command_id) const override { return enabled; }
  void ExecuteCommand(unsigned command_id) override {
    EXPECT_EQ(command_id, static_cast<unsigned>(ID_WRITE_MANUAL));
    ++count;
  }

  bool enabled = true;
  int count = 0;
};

class VidiconDisplayNativeViewTest : public testing::Test {
 protected:
  VidiconDisplayNativeViewTest() {
    ON_CALL(env_.controller_delegate_, IsActiveView())
        .WillByDefault(Return(true));
    ON_CALL(*unbound_, IsError()).WillByDefault(Return(true));
    ON_CALL(env_.controller_delegate_, OpenView(_))
        .WillByDefault([this](const WindowDefinition& definition) {
          opened_.push_back(definition.path.generic_string());
          opened_type_ = definition.type;
        });
    ON_CALL(env_.timed_data_service_, GetFormulaTimedData(_, _))
        .WillByDefault(Return(unbound_));
    ON_CALL(env_.timed_data_service_,
            GetFormulaTimedData(testing::Eq("{Breaker.1}"), _))
        .WillByDefault(Return(bound_));
    ON_CALL(*bound_, GetNode())
        .WillByDefault(
            Return(NodeRef{scada::NodeId{42, 1}, &env_.node_service_}));
    ON_CALL(env_.dialog_service_, RunMessageBox(_, _, _))
        .WillByDefault([this](std::u16string_view, std::u16string_view,
                              MessageBoxMode) -> Awaitable<MessageBoxResult> {
          ++errors_;
          co_return MessageBoxResult::Ok;
        });
  }

  static DisplayAction Open(std::string file) {
    return {.kind = DisplayActionKind::kOpenDisplay, .target = std::move(file)};
  }
  static DisplayAction ManualInput(std::string data_source) {
    return {.kind = DisplayActionKind::kManualInput,
            .target = std::move(data_source)};
  }

  AppEnvironment app_env_;
  ControllerEnvironment env_;
  std::shared_ptr<NiceMock<MockTimedData>> bound_ =
      std::make_shared<NiceMock<MockTimedData>>();
  std::shared_ptr<NiceMock<MockTimedData>> unbound_ =
      std::make_shared<NiceMock<MockTimedData>>();
  std::vector<std::string> opened_;
  std::string opened_type_;
  int errors_ = 0;

  VidiconDisplayNativeView view_{VidiconDisplayNativeViewContext{
      .executor_ = env_.executor_,
      .timed_data_service_ = env_.timed_data_service_,
      .controller_delegate_ = env_.controller_delegate_,
      .dialog_service_ = env_.dialog_service_,
      .node_event_provider_ = env_.node_event_provider_,
      .node_service_ = env_.node_service_,
      .session_service_ = env_.session_service_,
      .display_selection_registry_ = env_.display_selection_registry_,
      .blinker_manager_ = env_.blinker_manager_}};
};

TEST_F(VidiconDisplayNativeViewTest, ALinkOpensTheDisplayItNames) {
  view_.RunAction(Open("City\\Feeder 389.VDS"));

  EXPECT_EQ(opened_, std::vector<std::string>{"City/Feeder 389.VDS"});
  EXPECT_EQ(opened_type_, "VidiconDisplay");
  EXPECT_EQ(errors_, 0);
}

TEST_F(VidiconDisplayNativeViewTest, ALinkLeadsToDisplaysOfTheProjectOnly) {
  int expected_errors = 0;
  for (const char* file : {"..\\secret.vds", "a\\..\\..\\secret.vds",
                           "/etc/secret.vds", "report.pdf", "City", ""}) {
    view_.RunAction(Open(file));
    Drain(env_.executor_);
    EXPECT_EQ(errors_, ++expected_errors) << file;
  }

  EXPECT_TRUE(opened_.empty());
}

TEST_F(VidiconDisplayNativeViewTest, ManualInputIsTheShellsOwnCommand) {
  FakeManualInputCommand command;
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(ID_WRITE_MANUAL))
      .WillRepeatedly(Return(&command));

  view_.RunAction(ManualInput("{Breaker.1}"));
  Drain(env_.executor_);

  EXPECT_EQ(command.count, 1);
  // It is given to the object the item names, not the one clicked.
  EXPECT_EQ(view_.GetSelectionModel()->timed_data().node_id(),
            scada::NodeId(42, 1));

  command.enabled = false;
  view_.RunAction(ManualInput("{Breaker.1}"));
  Drain(env_.executor_);
  EXPECT_EQ(command.count, 1);
  EXPECT_EQ(errors_, 1);

  // An address that is no object of the server.
  command.enabled = true;
  view_.RunAction(ManualInput("{Gone}"));
  Drain(env_.executor_);
  EXPECT_EQ(command.count, 1);
  EXPECT_EQ(errors_, 2);
}

// The shell cannot tell what an object allows before the object is loaded.
TEST_F(VidiconDisplayNativeViewTest, ManualInputWaitsForTheObject) {
  FakeManualInputCommand command;
  command.enabled = false;
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(ID_WRITE_MANUAL))
      .WillRepeatedly(Return(&command));
  EXPECT_CALL(env_.node_service_, Fetch(scada::NodeId(42, 1), _))
      .WillOnce(
          [&](const scada::NodeId&, const NodeFetchStatus&) -> Awaitable<void> {
            command.enabled = true;
            co_return;
          });

  view_.RunAction(ManualInput("{Breaker.1}"));
  Drain(env_.executor_);

  EXPECT_EQ(command.count, 1);
  EXPECT_EQ(errors_, 0);
}

// The shell's command acts on the selection of the active view: that of another
// tab the operator went to meanwhile is not the object asked for.
TEST_F(VidiconDisplayNativeViewTest,
       ManualInputIsNotGivenToAnotherViewsObject) {
  FakeManualInputCommand command;
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(ID_WRITE_MANUAL))
      .WillRepeatedly(Return(&command));

  view_.RunAction(ManualInput("{Breaker.1}"));
  EXPECT_CALL(env_.controller_delegate_, IsActiveView())
      .WillRepeatedly(Return(false));
  Drain(env_.executor_);

  EXPECT_EQ(command.count, 0);
  EXPECT_EQ(errors_, 0);
}

// Another pane may be the active one while this view has the keyboard focus.
TEST_F(VidiconDisplayNativeViewTest, ManualInputMakesTheViewActive) {
  FakeManualInputCommand command;
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(ID_WRITE_MANUAL))
      .WillRepeatedly(Return(&command));
  bool active = false;
  EXPECT_CALL(env_.controller_delegate_, Focus()).WillOnce([&active] {
    active = true;
  });
  EXPECT_CALL(env_.controller_delegate_, IsActiveView())
      .WillRepeatedly([&active] { return active; });

  view_.RunAction(ManualInput("{Breaker.1}"));
  Drain(env_.executor_);

  EXPECT_EQ(command.count, 1);
}

TEST_F(VidiconDisplayNativeViewTest, ManualInputAskedForTwiceOpensOnce) {
  FakeManualInputCommand command;
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(ID_WRITE_MANUAL))
      .WillRepeatedly(Return(&command));

  view_.RunAction(ManualInput("{Breaker.1}"));
  view_.RunAction(ManualInput("{Breaker.1}"));
  Drain(env_.executor_);

  EXPECT_EQ(command.count, 1);
}

// The shell offers no command to an account without the Control right.
TEST_F(VidiconDisplayNativeViewTest, ManualInputNeedsTheRightToControl) {
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(ID_WRITE_MANUAL))
      .WillRepeatedly(Return(nullptr));

  view_.RunAction(ManualInput("{Breaker.1}"));
  Drain(env_.executor_);

  EXPECT_EQ(errors_, 1);
}

TEST_F(VidiconDisplayNativeViewTest, TheMenuShowsWhatTheDisplayOffers) {
  DisplayAction off = ManualInput("");
  off.caption = "Manual input";
  off.disabled = true;
  DisplayAction details = Open("details.vds");
  details.caption = "Details";
  details.separator_before = true;
  details.checked = true;
  EXPECT_CALL(env_.controller_delegate_, ShowPopupMenu(_, _, true))
      .WillOnce([](scada::aui::MenuModel* menu, const scada::aui::Point&,
                   bool) {
        ASSERT_NE(menu, nullptr);
        ASSERT_EQ(menu->GetItemCount(), 3);
        EXPECT_EQ(menu->GetLabelAt(0), u"Manual input");
        EXPECT_FALSE(menu->IsEnabledAt(0));
        EXPECT_EQ(menu->GetTypeAt(1), scada::aui::MenuModel::TYPE_SEPARATOR);
        EXPECT_EQ(menu->GetLabelAt(2), u"Details");
        EXPECT_TRUE(menu->IsEnabledAt(2));
        EXPECT_TRUE(menu->IsItemCheckedAt(2));
        menu->ActivatedAt(2);
      });

  view_.ShowMenu({}, {off, details});

  EXPECT_EQ(opened_, std::vector<std::string>{"details.vds"});
}

}  // namespace
