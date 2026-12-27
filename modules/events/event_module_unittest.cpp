#include "events/event_module.h"

#include "aui/dialog_service_mock.h"
#include "aui/test/app_environment.h"
#include "base/awaitable.h"
#include "base/boost_log.h"
#include "base/check.h"
#include "base/test/awaitable_test.h"
#include "controller/command_ui_registry.h"
#include "controller/selection_model.h"
#include "controller/test/controller_environment.h"
#include "controller/window_info.h"
#include "core/global_command_context.h"
#include "core/selection_command_context.h"
#include "events/acknowledge_permission.h"
#include "events/event_fetcher.h"
#include "events/local_events.h"
#include "main_window/main_window_mock.h"
#include "main_window/opened_view/opened_view_interface.h"
#include "resources/common_resources.h"
#include "scada/access_rights.h"
#include "test/fake_opened_view.h"
#include "timed_data/timed_data_mock.h"
#include "timed_data/timed_data_spec.h"

#include <gmock/gmock.h>

#include "base/debug_util.h"

using namespace testing;

class EventModuleTest : public Test {
 protected:
  AppEnvironment app_env_;
  ControllerEnvironment controller_env_;
  UiCommandRegistry ui_command_registry_;

  // Our own server, so the event fetcher takes the SCADA path: acknowledges go
  // to Server as one batch call. The mock session would otherwise answer
  // IsScada() false, which the fetcher reads as a third-party server (backlog
  // 1055). Set before `event_module_`, which reads it when it is built.
  const bool our_server_ = [this] {
    ON_CALL(controller_env_.session_service_, IsScada())
        .WillByDefault(Return(true));
    return true;
  }();

  LocalEvents local_events_;
  EventModule event_module_{EventModuleContext{
      .executor_ = controller_env_.executor_,
      .logger_ = std::make_shared<BoostLogger>(LOG_NAME("Test")),
      .profile_ = controller_env_.profile_,
      .services_ = controller_env_.services(),
      .controller_registry_ = controller_env_.controller_registry_,
      .global_commands_ = controller_env_.global_commands_,
      .selection_commands_ = controller_env_.selection_commands_,
      .ui_command_registry_ = ui_command_registry_,
      .local_events_ = local_events_}};
};

TEST_F(EventModuleTest, CreateControllers) {
  controller_env_.TestController(ID_EVENT_VIEW);
  controller_env_.TestController(ID_EVENT_JOURNAL_VIEW);
}

namespace {

// Minimal `OpenedViewInterface` fake for command-handler tests. The
// `event_module` `AddOpenCommand` migration only needs a way to feed a
// pre-resolved `WindowDefinition` into the coroutine; everything else is
// inert.
}  // namespace

// Regression coverage for the `AddOpenCommand` coroutine path: dispatching
// the command must await `GetOpenWindowDefinition`, inject the configured
// `mode` item, and call `MainWindowInterface::OpenView` with the result.
TEST_F(EventModuleTest, OpenEventsCommandRoutesToMainWindowOpenView) {
  WindowDefinition base_def{"EventJournal"};
  base_def.set_title(u"Events Journal");

  FakeOpenedView opened_view{base_def, WindowInfo{.name = "EventJournal"}};
  StrictMock<MockMainWindow> main_window;
  StrictMock<MockDialogService> dialog_service;
  SelectionModel selection{{controller_env_.timed_data_service_}};

  WindowDefinition opened;
  EXPECT_CALL(main_window, OpenView(_, _))
      .WillOnce(
          [&opened](const WindowDefinition& def,
                    bool /*activate*/) -> Awaitable<OpenedViewInterface*> {
            opened = def;
            co_return nullptr;
          });

  const auto* command =
      controller_env_.selection_commands_.FindCommand(ID_OPEN_EVENTS);
  ASSERT_THAT(command, NotNull());
  ASSERT_TRUE(command->execute_handler);

  command->execute_handler(
      SelectionCommandContext{.selection = selection,
                              .dialog_service = dialog_service,
                              .main_window = main_window,
                              .opened_view = opened_view});

  EXPECT_EQ(opened_view.open_definition_await_count, 0);
  EXPECT_TRUE(opened.type.empty());

  // Drain the executor so the spawned coroutine runs to completion. Two
  // polls are enough: one for the initial co_spawn dispatch, one for the
  // post-await resumption. Pump a few extras for safety against
  // implementation-detail churn in the helpers.
  for (int i = 0; i < 4; ++i) {
    controller_env_.executor_.Poll();
  }

  EXPECT_EQ(opened_view.open_definition_await_count, 1);
  EXPECT_EQ(opened.type, base_def.type);
  const auto* mode_item = opened.FindItem("mode");
  ASSERT_THAT(mode_item, NotNull());
  EXPECT_TRUE(mode_item->attributes.is_string());
  EXPECT_EQ(mode_item->attributes.as_string(), "Current");
}

// Backlog 848: when the Server refuses an acknowledgement the operator is told,
// as a local error event, instead of the event silently staying
// unacknowledged.
TEST_F(EventModuleTest, RefusedAcknowledgementIsReportedAsALocalEvent) {
  EXPECT_CALL(controller_env_.method_service_, Call)
      .WillOnce([](auto, auto, auto, auto) {
        return scada::MakeMethodCallResult(
            scada::StatusCode::Bad_UserAccessDenied);
      });

  event_module_.node_event_provider().AcknowledgeEvent(17);
  Drain(controller_env_.executor_);

  const LocalEvents::Events& events = event_module_.local_events().events();
  ASSERT_THAT(events, SizeIs(1));
  EXPECT_EQ(events[0]->severity, scada::kSeverityCritical);
}

// Many refusals at once are one entry that says how many, not a flood of
// critical entries on top of the alarms.
TEST_F(EventModuleTest, ManyRefusedAcknowledgementsAreOneLocalEvent) {
  EXPECT_CALL(controller_env_.method_service_, Call)
      .WillRepeatedly([](auto, auto, auto, auto) {
        return scada::MakeMethodCallResult(
            scada::StatusCode::Bad_UserAccessDenied);
      });

  for (scada::EventId event_id = 1; event_id <= 12; ++event_id)
    event_module_.node_event_provider().AcknowledgeEvent(event_id);
  Drain(controller_env_.executor_);

  const LocalEvents::Events& events = event_module_.local_events().events();
  ASSERT_THAT(events, SizeIs(1));
  EXPECT_NE(events[0]->message.text.find(u"(12)"), std::u16string::npos);
}

// Backlog 933: the global «Квитировать все» acknowledges every alarm on the
// system for every workstation, so it asks first — naming how many — and a
// "No" acknowledges nothing.
class EventModuleAcknowledgeAllTest : public EventModuleTest {
 protected:
  void SetUp() override {
    event_module_.local_events().ReportEvent(LocalEvents::SEV_ERROR, u"First");
    event_module_.local_events().ReportEvent(LocalEvents::SEV_WARNING,
                                             u"Second");
  }

  // Runs the command as the main menu would, answering the confirmation with
  // `answer`, and returns the message the operator was shown.
  std::u16string RunAcknowledgeAll(MessageBoxResult answer) {
    const auto* command =
        controller_env_.global_commands_.FindCommand(ID_ACKNOWLEDGE_ALL);
    EXPECT_THAT(command, NotNull());
    if (!command)
      return {};

    std::u16string shown;
    EXPECT_CALL(dialog_service_, RunMessageBox(_, _, _))
        .WillOnce([&shown, answer](std::u16string_view message,
                                   std::u16string_view, MessageBoxMode) {
          shown = std::u16string{message};
          return MakeAnswer(answer);
        });

    EXPECT_TRUE(command->enabled_handler(GlobalCommandContext{
        .main_window = main_window_, .dialog_service = dialog_service_}));
    command->execute_handler(GlobalCommandContext{
        .main_window = main_window_, .dialog_service = dialog_service_});
    Drain(controller_env_.executor_);
    return shown;
  }

  static Awaitable<MessageBoxResult> MakeAnswer(MessageBoxResult answer) {
    co_return answer;
  }

  NiceMock<MockMainWindow> main_window_;
  StrictMock<MockDialogService> dialog_service_;
};

TEST_F(EventModuleAcknowledgeAllTest, NoLeavesEverythingUnacknowledged) {
  const std::u16string shown = RunAcknowledgeAll(MessageBoxResult::No);

  EXPECT_NE(shown.find(u"2"), std::u16string::npos)
      << "the confirmation must say how many events it acknowledges";
  EXPECT_THAT(event_module_.local_events().events(), SizeIs(2));
}

TEST_F(EventModuleAcknowledgeAllTest, YesAcknowledgesEverything) {
  RunAcknowledgeAll(MessageBoxResult::Yes);

  EXPECT_THAT(event_module_.local_events().events(), IsEmpty());
}

// Backlog 1070: the server authorizes acknowledgement as a Call, which an
// account with neither the Operator role nor the Configure right lacks — so
// the commands must not offer it to such an account.
class EventModuleAcknowledgePermissionTest : public EventModuleTest {
 protected:
  void SetAccessRights(std::uint32_t access_rights) {
    ON_CALL(controller_env_.session_service_, GetAccessRights())
        .WillByDefault(Return(access_rights));
  }

  // Selects an object whose events are waiting to be acknowledged.
  void SelectAlertingObject() {
    auto data = std::make_shared<NiceMock<MockTimedData>>();
    ON_CALL(*data, IsAlerting()).WillByDefault(Return(true));
    selection_.SelectTimedData(TimedDataSpec{data});
  }

  SelectionCommandContext selection_context() {
    return {.selection = selection_,
            .dialog_service = dialog_service_,
            .main_window = main_window_,
            .opened_view = opened_view_};
  }

  const BasicCommand<SelectionCommandContext>& acknowledge_command() {
    const auto* command =
        controller_env_.selection_commands_.FindCommand(ID_ACKNOWLEDGE_CURRENT);
    scada::base::Check(command != nullptr,
                       "ID_ACKNOWLEDGE_CURRENT is registered");
    return *command;
  }

  SelectionModel selection_{{controller_env_.timed_data_service_}};
  NiceMock<MockDialogService> dialog_service_;
  NiceMock<MockMainWindow> main_window_;
  FakeOpenedView opened_view_{WindowDefinition{"EventJournal"},
                              WindowInfo{.name = "EventJournal"}};
};

TEST_F(EventModuleAcknowledgePermissionTest,
       AnOperatorMayAcknowledgeTheSelectedObject) {
  SetAccessRights(scada::AccessRightBit(scada::AccessRight::kControl));
  SelectAlertingObject();

  EXPECT_TRUE(acknowledge_command().enabled_handler(selection_context()));
}

TEST_F(EventModuleAcknowledgePermissionTest,
       AViewOnlyAccountMayNotAndIsToldWhy) {
  SetAccessRights(0);
  SelectAlertingObject();

  EXPECT_FALSE(acknowledge_command().enabled_handler(selection_context()));
  EXPECT_EQ(acknowledge_command().disabled_reason_handler(selection_context()),
            AcknowledgeNotPermittedReason());
}

// Local events are the Client's own, acknowledged without the server, so a
// view-only account can still clear them with «Квитировать все».
TEST_F(EventModuleAcknowledgePermissionTest,
       AViewOnlyAccountStillAcknowledgesLocalEvents) {
  SetAccessRights(0);
  event_module_.local_events().ReportEvent(LocalEvents::SEV_ERROR, u"Local");
  const auto* command =
      controller_env_.global_commands_.FindCommand(ID_ACKNOWLEDGE_ALL);
  ASSERT_THAT(command, NotNull());
  const GlobalCommandContext context{.main_window = main_window_,
                                     .dialog_service = dialog_service_};
  EXPECT_CALL(dialog_service_, RunMessageBox(_, _, _))
      .WillOnce([](auto, auto, auto) -> Awaitable<MessageBoxResult> {
        co_return MessageBoxResult::Yes;
      });
  EXPECT_CALL(controller_env_.method_service_, Call).Times(0);

  ASSERT_TRUE(command->enabled_handler(context));
  command->execute_handler(context);
  Drain(controller_env_.executor_);

  EXPECT_THAT(event_module_.local_events().events(), IsEmpty());
}

// ...and it is kept out of the generic context menu, where it would sit beside
// an object's own «Квитирование», while still reaching the main menu.
TEST_F(EventModuleTest, AcknowledgeAllIsNotInTheGenericContextMenu) {
  const CommandDescriptor* descriptor =
      ui_command_registry_.command_manager().FindCommand(ID_ACKNOWLEDGE_ALL);
  ASSERT_THAT(descriptor, NotNull());
  EXPECT_FALSE(descriptor->show_in_context_menu);

  EXPECT_THAT(
      ui_command_registry_.GetMenuContributions(MainMenuId::More),
      Contains(Field(&MenuContribution::command_id, ID_ACKNOWLEDGE_ALL)));
}

// The severity filter's 0-100 -> 1-1000 migration (ADR 0005 phase 1). These
// build their own module because the threshold is read once, in the
// constructor, so the profile has to carry its value before that runs.
class EventModuleSeverityMigrationTest : public Test {
 protected:
  // Seeds the profile, then reports the threshold the module ends up with.
  // Each call gets its own environment: EventModule registers its controller
  // factories on construction, and registering the same WindowInfo twice is
  // a hard error, so the environments cannot be shared across cases.
  unsigned SeverityMinFor(boost::json::object profile_data) {
    return Thresholds(std::move(profile_data)).panel;
  }

  struct ThresholdsResult {
    unsigned panel = 0;
    unsigned fetcher = 0;
  };

  // Both thresholds the module ends up with: the panel's, and the fetcher's
  // that every other alarm surface reads.
  ThresholdsResult Thresholds(boost::json::object profile_data) {
    ControllerEnvironment controller_env;
    UiCommandRegistry ui_command_registry;
    LocalEvents local_events;
    controller_env.profile_.data() = std::move(profile_data);
    EventModule module{EventModuleContext{
        .executor_ = controller_env.executor_,
        .logger_ = std::make_shared<BoostLogger>(LOG_NAME("Test")),
        .profile_ = controller_env.profile_,
        .services_ = controller_env.services(),
        .controller_registry_ = controller_env.controller_registry_,
        .global_commands_ = controller_env.global_commands_,
        .selection_commands_ = controller_env.selection_commands_,
        .ui_command_registry_ = ui_command_registry,
        .local_events_ = local_events}};
    return {.panel = controller_env.profile_.event_panel_severity_min,
            .fetcher =
                static_cast<unsigned>(module.event_fetcher().severity_min())};
  }

  AppEnvironment app_env_;
};

// The regression: a profile that never stored a threshold must keep showing
// everything. Rescaling the default turned it into 10 and silently hid the
// severity-1 device-watch stream.
TEST_F(EventModuleSeverityMigrationTest, AbsentThresholdIsNotRescaled) {
  EXPECT_EQ(SeverityMinFor({}), static_cast<unsigned>(scada::kSeverityMin));
  // A profile carrying unrelated keys is still one that stored no threshold.
  EXPECT_EQ(SeverityMinFor({{"severityScale", 100}}),
            static_cast<unsigned>(scada::kSeverityMin));
}

// A threshold the user did store on the old scale still migrates, which is
// what the rescale exists for.
TEST_F(EventModuleSeverityMigrationTest, StoredOldScaleThresholdIsRescaled) {
  EXPECT_EQ(SeverityMinFor({{"severityMin", 50}}), 500u);
  EXPECT_EQ(SeverityMinFor({{"severityMin", 1}}), 10u);
}

// Once the marker is present the value is already on the 1-1000 scale and
// must pass through untouched, however many times the profile is reloaded.
TEST_F(EventModuleSeverityMigrationTest, NewScaleThresholdPassesThrough) {
  EXPECT_EQ(SeverityMinFor({{"severityMin", 500}, {"severityScale", 1000}}),
            500u);
  EXPECT_EQ(SeverityMinFor({{"severityMin", 1}, {"severityScale", 1000}}), 1u);
}

// Backlog 889: the stored threshold is the events panel's alone. It used to be
// applied to the fetcher, so an event below it reached no counter, tile,
// escalation, flashing or global «Квитировать все» either.
TEST_F(EventModuleSeverityMigrationTest, StoredThresholdLeavesTheFetcherOpen) {
  const ThresholdsResult thresholds =
      Thresholds({{"severityMin", 500}, {"severityScale", 1000}});
  EXPECT_EQ(thresholds.panel, 500u);
  EXPECT_EQ(thresholds.fetcher, static_cast<unsigned>(scada::kSeverityMin));
}

// Values from a corrupt or hand-edited profile must not escape the scale or
// overflow the multiply.
TEST_F(EventModuleSeverityMigrationTest, OutOfRangeThresholdIsClamped) {
  EXPECT_EQ(SeverityMinFor({{"severityMin", 0}}),
            static_cast<unsigned>(scada::kSeverityMin));
  EXPECT_EQ(SeverityMinFor({{"severityMin", -5}}),
            static_cast<unsigned>(scada::kSeverityMin));
  EXPECT_EQ(SeverityMinFor({{"severityMin", 999999}}),
            static_cast<unsigned>(scada::kSeverityMax));
}
