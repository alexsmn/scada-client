#include "vidicon/display/native/qt/vidicon_display_native_view.h"

#include "aui/models/menu_model.h"
#include "aui/test/app_environment.h"
#include "base/async_completion.h"
#include "base/test/awaitable_test.h"
#include "controller/command_handler.h"
#include "controller/test/controller_environment.h"
#include "node_service/node_ref.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "timed_data/timed_data_mock.h"

#include <QTest>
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

// The shell's command that opens a window, as this view resolves it.
class FakeWindowCommand final : public CommandHandler {
 public:
  bool IsCommandEnabled(unsigned command_id) const override { return enabled; }
  void ExecuteCommand(unsigned command_id) override {
    EXPECT_EQ(command_id, expected_id);
    ++count;
  }
  std::u16string GetCommandDisabledReason(unsigned command_id) const override {
    return enabled ? std::u16string{} : reason;
  }

  unsigned expected_id = ID_WRITE_MANUAL;
  bool enabled = true;
  std::u16string reason;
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
    ON_CALL(env_.node_service_, GetStatus(_))
        .WillByDefault(Return(scada::Status{scada::StatusCode::Good}));
    ON_CALL(env_.dialog_service_, RunMessageBox(_, _, _))
        .WillByDefault([this](std::u16string_view message, std::u16string_view,
                              MessageBoxMode) -> Awaitable<MessageBoxResult> {
          ++errors_;
          error_ = message;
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

  static DisplayAction Control(std::string data_source) {
    return {.kind = DisplayActionKind::kControl,
            .target = std::move(data_source)};
  }
  static DisplayAction Acknowledge(std::string data_source) {
    return {.kind = DisplayActionKind::kAcknowledge,
            .target = std::move(data_source)};
  }
  // Whether the account may call methods, and so acknowledge.
  void SetMayCall(bool may_call) {
    ON_CALL(env_.session_service_, GetAccessRights())
        .WillByDefault(Return(
            may_call ? 1u << static_cast<unsigned>(scada::AccessRight::kControl)
                     : 0u));
  }
  // The items of the menu `actions` make, by whether they can be chosen.
  std::vector<bool> EnabledItems(const std::vector<DisplayAction>& actions) {
    std::vector<bool> enabled;
    EXPECT_CALL(env_.controller_delegate_, ShowPopupMenu(_, _, true))
        .WillOnce([&enabled](scada::aui::MenuModel* menu,
                             const scada::aui::Point&, bool) {
          for (int i = 0; i < menu->GetItemCount(); ++i)
            enabled.push_back(menu->IsEnabledAt(i));
        });
    view_.ShowMenu({}, actions);
    return enabled;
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
  std::u16string error_;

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
  FakeWindowCommand command;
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
  FakeWindowCommand command;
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

// Not when its server is back, long after it was asked for.
TEST_F(VidiconDisplayNativeViewTest, ManualInputIsNotWaitedForWithoutEnd) {
  FakeWindowCommand command;
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(ID_WRITE_MANUAL))
      .WillRepeatedly(Return(&command));
  scada::base::AsyncCompletion loaded{env_.executor_};
  EXPECT_CALL(env_.node_service_, Fetch(scada::NodeId(42, 1), _))
      .WillOnce([&loaded](const scada::NodeId&, const NodeFetchStatus&) {
        return loaded.Wait();
      });
  view_.set_window_timeout(std::chrono::milliseconds{1});

  view_.RunAction(ManualInput("{Breaker.1}"));
  EXPECT_TRUE(QTest::qWaitFor([this] {
    Drain(env_.executor_);
    return errors_ != 0;
  }));
  loaded.Complete();
  Drain(env_.executor_);

  EXPECT_EQ(command.count, 0);
  EXPECT_EQ(errors_, 1);
}

// An operator who went to another view is not told of the window left behind.
TEST_F(VidiconDisplayNativeViewTest, AWindowLeftWaitingIsForgottenSilently) {
  scada::base::AsyncCompletion loaded{env_.executor_};
  EXPECT_CALL(env_.node_service_, Fetch(scada::NodeId(42, 1), _))
      .WillOnce([&loaded](const scada::NodeId&, const NodeFetchStatus&) {
        return loaded.Wait();
      });
  bool asked = false;
  EXPECT_CALL(env_.controller_delegate_, IsActiveView())
      .WillRepeatedly([&asked] {
        asked = true;
        return false;
      });
  view_.set_window_timeout(std::chrono::milliseconds{1});

  view_.RunAction(ManualInput("{Breaker.1}"));
  EXPECT_TRUE(QTest::qWaitFor([&asked] { return asked; }));
  Drain(env_.executor_);

  EXPECT_EQ(errors_, 0);
}

// The shell's command acts on the selection of the active view: that of another
// tab the operator went to meanwhile is not the object asked for.
TEST_F(VidiconDisplayNativeViewTest,
       ManualInputIsNotGivenToAnotherViewsObject) {
  FakeWindowCommand command;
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
  FakeWindowCommand command;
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
  FakeWindowCommand command;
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

// Nothing is written from the display, a write of the drawing's own included:
// the shell opens its window, with the rights and checks of that.
TEST_F(VidiconDisplayNativeViewTest, ControlIsTheShellsOwnCommand) {
  FakeWindowCommand command;
  command.expected_id = ID_WRITE;
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(ID_WRITE))
      .WillRepeatedly(Return(&command));
  // Whether it has an output to command is a property, one of its children.
  EXPECT_CALL(env_.node_service_,
              Fetch(scada::NodeId(42, 1), NodeFetchStatus::NodeAndChildren))
      .Times(testing::AtLeast(1))
      .WillRepeatedly(
          [](const scada::NodeId&, const NodeFetchStatus&) -> Awaitable<void> {
            co_return;
          });

  view_.RunAction(Control("{Breaker.1}"));
  Drain(env_.executor_);
  EXPECT_EQ(command.count, 1);
  EXPECT_EQ(errors_, 0);

  // Nothing is known of an object that was not read.
  ON_CALL(env_.node_service_, GetStatus(_))
      .WillByDefault(Return(scada::Status{scada::StatusCode::Bad_Timeout}));
  view_.RunAction(Control("{Breaker.1}"));
  Drain(env_.executor_);
  EXPECT_EQ(command.count, 1);
  EXPECT_EQ(errors_, 1);
  ON_CALL(env_.node_service_, GetStatus(_))
      .WillByDefault(Return(scada::Status{scada::StatusCode::Good}));

  command.enabled = false;
  command.reason = u"No output";
  view_.RunAction(Control("{Breaker.1}"));
  Drain(env_.executor_);
  EXPECT_EQ(command.count, 1);
  EXPECT_EQ(error_, u"No output");

  // Without the Control right there is no command.
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(ID_WRITE))
      .WillRepeatedly(Return(nullptr));
  view_.RunAction(Control("{Breaker.1}"));
  Drain(env_.executor_);
  EXPECT_EQ(errors_, 3);
}

TEST_F(VidiconDisplayNativeViewTest, AnAlarmTagsObjectIsAcknowledged) {
  SetMayCall(true);
  ON_CALL(*bound_, IsAlerting()).WillByDefault(Return(true));
  EXPECT_CALL(*bound_, Acknowledge()).Times(2);

  view_.RunAction(Acknowledge("{AE:Breaker.1}"));
  view_.RunAction(Acknowledge("{Breaker.1}"));

  // Nothing is waiting there.
  ON_CALL(*bound_, IsAlerting()).WillByDefault(Return(false));
  view_.RunAction(Acknowledge("{AE:Breaker.1}"));
  Drain(env_.executor_);
  EXPECT_EQ(errors_, 0);
}

// A formula raises no alarm: its operands do.
TEST_F(VidiconDisplayNativeViewTest, AFormulasOperandsAreAcknowledged) {
  SetMayCall(true);
  const auto operand = std::make_shared<NiceMock<MockTimedData>>();
  const std::vector<std::shared_ptr<TimedData>> operands{operand};
  ON_CALL(*bound_, GetOperands())
      .WillByDefault(
          Return(std::span<const std::shared_ptr<TimedData>>{operands}));
  EXPECT_THAT(EnabledItems({Acknowledge("{Breaker.1}")}),
              testing::ElementsAre(false));

  ON_CALL(*operand, IsAlerting()).WillByDefault(Return(true));
  // No window opens for several objects.
  EXPECT_THAT(EnabledItems({Acknowledge("{Breaker.1}"), Control("{Breaker.1}"),
                            ManualInput("{Breaker.1}")}),
              testing::ElementsAre(true, false, false));
  EXPECT_CALL(*bound_, Acknowledge());
  view_.RunAction(Acknowledge("{Breaker.1}"));
}

TEST_F(VidiconDisplayNativeViewTest, AClickDoesTheFirstThereIsAnythingToDoFor) {
  SetMayCall(true);
  EXPECT_CALL(*bound_, Acknowledge()).Times(1);
  const std::vector<DisplayAction> click{Acknowledge("{AE:Breaker.1}"),
                                         Open("a.vds")};

  view_.RunFirstAction(click);
  EXPECT_EQ(opened_, std::vector<std::string>{"a.vds"});

  ON_CALL(*bound_, IsAlerting()).WillByDefault(Return(true));
  view_.RunFirstAction(click);
  EXPECT_EQ(opened_.size(), 1u);

  // Nothing to do, and a reason for it.
  view_.RunFirstAction({Control("{Gone}")});
  Drain(env_.executor_);
  EXPECT_EQ(errors_, 1);

  // An account that may only watch still follows the link.
  SetMayCall(false);
  view_.RunFirstAction({Control("{Breaker.1}"), Open("b.vds")});
  Drain(env_.executor_);
  EXPECT_EQ(opened_.size(), 2u);
  EXPECT_EQ(errors_, 1);
  // With nothing waiting, it is the window that is refused aloud.
  ON_CALL(*bound_, IsAlerting()).WillByDefault(Return(false));
  EXPECT_CALL(env_.controller_delegate_, ResolveViewCommand(_))
      .WillRepeatedly(Return(nullptr));
  view_.RunFirstAction({Acknowledge("{AE:Breaker.1}"), Control("{Breaker.1}")});
  Drain(env_.executor_);
  EXPECT_EQ(errors_, 2);
}

TEST_F(VidiconDisplayNativeViewTest, AcknowledgingNeedsTheRight) {
  SetMayCall(false);
  ON_CALL(*bound_, IsAlerting()).WillByDefault(Return(true));
  EXPECT_CALL(*bound_, Acknowledge()).Times(0);

  view_.RunAction(Acknowledge("{AE:Breaker.1}"));
  Drain(env_.executor_);

  EXPECT_EQ(errors_, 1);
  EXPECT_THAT(EnabledItems({Acknowledge("{AE:Breaker.1}")}),
              testing::ElementsAre(false));
}

TEST_F(VidiconDisplayNativeViewTest, AnItemWithNothingToActOnIsDisabled) {
  SetMayCall(true);
  EXPECT_THAT(EnabledItems({Control("{Breaker.1}"), ManualInput("{Breaker.1}"),
                            Acknowledge("{AE:Breaker.1}"), Control("{Gone}"),
                            ManualInput("{Gone}"), Acknowledge("{AE:Gone}")}),
              testing::ElementsAre(true, true, false, false, false, false));

  ON_CALL(*bound_, IsAlerting()).WillByDefault(Return(true));
  EXPECT_THAT(EnabledItems({Acknowledge("{AE:Breaker.1}")}),
              testing::ElementsAre(true));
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
