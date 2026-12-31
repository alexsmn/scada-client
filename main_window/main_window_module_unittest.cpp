#include "main_window/main_window_module.h"

#include "aui/dialog_service_mock.h"
#include "aui/test/app_environment.h"
#include "base/boost_log.h"
#include "base/test/awaitable_test.h"
#include "controller/command_ui_registry.h"
#include "controller/controller_fake.h"
#include "controller/test/controller_environment.h"
#include "core/default_node_command_registry.h"
#include "core/progress_host_impl.h"
#include "events/event_module.h"
#include "events/local_events.h"
#include "favorites/favorites_module.h"
#include "main_window/event_dispatcher.h"
#include "main_window/main_window.h"
#include "main_window/main_window_manager.h"
#include "main_window/main_window_mock.h"
#include "main_window/opened_view/opened_view_command_registry.h"
#include "modules/web/web_component.h"
#include "portfolio/portfolio_module.h"
#include "profile/profile.h"
#include "resources/common_resources.h"
#include "services/speech_service_mock.h"
#include "test/fake_opened_view.h"

#include <gmock/gmock.h>

#if defined(UI_QT)
#include <QApplication>
#include <QInputDialog>
#endif

#include "base/check.h"
#include "base/debug_util.h"
#include "scada/access_rights.h"

using namespace testing;
namespace {

Awaitable<void> CompleteDownloadAsync() {
  co_return;
}

}  // namespace

class MainWindowModuleTest : public Test {
 public:
  virtual void SetUp() override;
  virtual void TearDown() override;

 protected:
  AppEnvironment app_env_;
  ControllerEnvironment controller_env_;

  StrictMock<MockFunction<void(const NodeCommandContext& context)>>
      node_command_handler_;
  DefaultNodeCommandRegistry default_node_commands_;

  // Run a registered global command through the registry the module filled.
  void ExecuteGlobalCommand(unsigned command_id) {
    const auto* command =
        controller_env_.global_commands_.FindCommand(command_id);
    ASSERT_NE(command, nullptr);
    ASSERT_TRUE(command->execute_handler);
    GlobalCommandContext context{command_main_window_, command_dialog_service_};
    command->execute_handler(context);
  }

  StrictMock<MockFunction<void()>> quit_handler_;
  StrictMock<MockFunction<void()>> login_handler_;
  StrictMock<MockFunction<void()>> sign_out_handler_;
  // The two collaborators a GlobalCommandContext needs. Nice rather than
  // strict: these commands touch neither, and a StrictMock would fail on any
  // incidental call rather than on the thing under test.
  NiceMock<MockMainWindow> command_main_window_;
  NiceMock<MockDialogService> command_dialog_service_;
  StrictMock<MockSpeechService> speech_service_;
  ProgressHostImpl progress_host_;
  UiCommandRegistry ui_command_registry_;

  StrictMock<MockFunction<std::unique_ptr<
      OpenedView>(MainWindow& main_window, WindowDefinition& window_def)>>
      opened_view_factory_;

  LocalEvents local_events_;
  EventModule event_module_{
      {.executor_ = controller_env_.executor_,
       .logger_ = std::make_shared<BoostLogger>(LOG_NAME("Test")),
       .profile_ = controller_env_.profile_,
       .services_ = controller_env_.services(),
       .controller_registry_ = controller_env_.controller_registry_,
       .global_commands_ = controller_env_.global_commands_,
       .selection_commands_ = controller_env_.selection_commands_,
       .ui_command_registry_ = ui_command_registry_,
       .local_events_ = local_events_}};

  PortfolioModule portfolio_module_{
      {.node_service_ = controller_env_.node_service_,
       .profile_ = controller_env_.profile_,
       .controller_registry_ = controller_env_.controller_registry_,
       .ui_command_registry_ = ui_command_registry_}};

  FavoritesModule favorites_module{
      {.executor_ = controller_env_.executor_,
       .profile_ = controller_env_.profile_,
       .global_commands_ = controller_env_.global_commands_,
       .controller_registry_ = controller_env_.controller_registry_,
       .ui_command_registry_ = ui_command_registry_}};

  std::optional<MainWindowModule> main_window_module_;
  OpenedViewCommandRegistry opened_view_command_registry_;

  MainWindow* main_window_ = nullptr;

  static constexpr int kWindowId = 111;
};

void MainWindowModuleTest::SetUp() {
  MainWindow::SetHideForTesting();
  EventDispatcher::SetSilentForTesting();

  ControllerFactory controller_factory = [](unsigned command_id,
                                            ControllerDelegate& delegate,
                                            DialogService& dialog_service) {
    return std::make_unique<FakeController>();
  };

  // Add an empty page so the main window won't try to call `CreateInitialPage`.
  // There are no registered controllers.
  controller_env_.profile_.AddPage({});

  main_window_module_.emplace(MainWindowModuleContext{
      .executor_ = controller_env_.executor_,
      .profile_ = controller_env_.profile_,
      .quit_handler_ = quit_handler_.AsStdFunction(),
      .scada_services_ = controller_env_.services(),
      .login_handler_ = login_handler_.AsStdFunction(),
      .sign_out_handler_ = sign_out_handler_.AsStdFunction(),
      .task_manager_ = controller_env_.task_manager_,
      .node_event_provider_ = event_module_.node_event_provider(),
      .timed_data_service_ = controller_env_.timed_data_service_,
      .node_service_ = controller_env_.node_service_,
      .portfolio_manager_ = portfolio_module_.portfolio_manager(),
      .local_events_ = event_module_.local_events(),
      .frame_capture_registry_ = controller_env_.frame_capture_registry_,
      .display_selection_registry_ =
          controller_env_.display_selection_registry_,
      .favourites_ = favorites_module.favourites(),
      .file_cache_ = controller_env_.file_cache_,
      .file_manager_ = controller_env_.file_manager_,
      .speech_service_ = speech_service_,
      .node_command_handler_ = node_command_handler_.AsStdFunction(),
      .default_node_commands_ = default_node_commands_,
      .progress_host_ = progress_host_,
      .create_tree_ = controller_env_.create_tree_,
      .global_commands_ = controller_env_.global_commands_,
      .selection_commands_ = controller_env_.selection_commands_,
      .ui_command_registry_ = ui_command_registry_,
      .opened_view_commands_ = opened_view_command_registry_,
      .controller_factory_ = controller_factory});

  const auto& main_windows =
      main_window_module_->main_window_manager().main_windows();

  ASSERT_THAT(main_windows, SizeIs(1));
  main_window_ = &main_windows.front();
}

void MainWindowModuleTest::TearDown() {
  // Since the module is deleted in non-standard way, we need to clean up the
  // main windows manually.
  for (auto& main_window :
       main_window_module_->main_window_manager().main_windows()) {
    main_window.CleanupForTesting();
  }
}

TEST_F(MainWindowModuleTest, CloseLastWindowInvokesQuitHandler) {
  EXPECT_CALL(quit_handler_, Call());

  main_window_->Close();
}

#if defined(UI_QT)
// Records its title where the test can read it after the view is gone.
class TitledView : public FakeOpenedView {
 public:
  explicit TitledView(std::u16string& title) : title_{title} {}

  void SetWindowTitle(std::u16string_view title) override { title_ = title; }

 private:
  std::u16string& title_;
};

// Backlog 727: the Properties window closes itself when its node is deleted,
// under the rename prompt too.
TEST_F(MainWindowModuleTest, RenamingAViewClosedUnderThePromptDoesNothing) {
  for (const bool closed : {false, true}) {
    std::u16string title;
    auto view = std::make_unique<TitledView>(title);
    EXPECT_CALL(command_main_window_, GetActiveView())
        .WillRepeatedly(Return(view.get()));
    ExecuteGlobalCommand(ID_VIEW_CHANGE_TITLE);
    Drain(controller_env_.executor_);
    auto* prompt =
        qobject_cast<QInputDialog*>(QApplication::activeModalWidget());
    ASSERT_THAT(prompt, NotNull());
    prompt->setTextValue(QStringLiteral("Pump"));

    if (closed)
      view.reset();
    prompt->accept();
    Drain(controller_env_.executor_);

    EXPECT_EQ(title, closed ? u"" : u"Pump");
  }
}

TEST_F(MainWindowModuleTest, RenamingAViewClosedBeforeThePromptDoesNothing) {
  std::u16string title;
  auto view = std::make_unique<TitledView>(title);
  EXPECT_CALL(command_main_window_, GetActiveView())
      .WillRepeatedly(Return(view.get()));
  ExecuteGlobalCommand(ID_VIEW_CHANGE_TITLE);
  view.reset();
  Drain(controller_env_.executor_);

  if (auto* prompt =
          qobject_cast<QInputDialog*>(QApplication::activeModalWidget())) {
    prompt->accept();
    Drain(controller_env_.executor_);
  }
  EXPECT_EQ(title, u"");
}
#endif

TEST_F(MainWindowModuleTest, OpensViewWhenDownloadSucceeds) {
  auto path = std::filesystem::path("some/path");

  EXPECT_CALL(controller_env_.file_manager_, DownloadFileFromServer(path));

  auto window_def =
      WindowDefinition{ControllerEnvironment::kFakeWindowInfo}.set_path(path);

  EXPECT_THAT(WaitAwaitable(controller_env_.executor_,
                            main_window_->OpenView(window_def)),
              NotNull());
}

TEST_F(MainWindowModuleTest, OpensCachedViewWhenDownloadCompletes) {
  auto path = std::filesystem::path("some/path");

  EXPECT_CALL(controller_env_.file_manager_, DownloadFileFromServer(path))
      .WillOnce(
          [](const std::filesystem::path&) { return CompleteDownloadAsync(); });

  auto window_def =
      WindowDefinition{ControllerEnvironment::kFakeWindowInfo}.set_path(path);

  EXPECT_THAT(WaitAwaitable(controller_env_.executor_,
                            main_window_->OpenView(window_def)),
              NotNull());
}

// When the current page is the last not opened, deletes the current page,
// creates another page and switches to it.
// Disabled because this test fixture intentionally does not register the full
// default controller/window set required by `CreateInitialPage()`.
TEST_F(MainWindowModuleTest, DISABLED_DeleteCurrentPage_Last) {
  main_window_->DeleteCurrentPage();

  EXPECT_THAT(controller_env_.profile_.pages, SizeIs(1));
}

// When pages is NOT last, deletes the current page, creates to another page not
// opened page.
TEST_F(MainWindowModuleTest, DeleteCurrentPage_NotLast) {
  int another_page_id = controller_env_.profile_.AddPage(Page{}).id;

  main_window_->DeleteCurrentPage();

  EXPECT_THAT(controller_env_.profile_.pages, SizeIs(1));
  EXPECT_EQ(main_window_->current_page().id, another_page_id);
}

// «Speech» reached no menu until 2026-08-29: `MakeProfileOptionCommand` gave it
// no `menu_group`, so it never entered the Settings model and `SettingsDialog`,
// which renders that model and nothing else, had nothing to draw. It sits
// beside the alarm tone because the two are the annunciators of the same edge.
// The sign-out menu entry has to exist in the build an operator actually
// runs. Both entries were behind `#if !defined(NDEBUG)` until 2026-09-20, so
// in a release build the only way out of a session was to quit -- and with the
// login dialog's `Auto:` box ticked, quitting and reopening signs the same
// operator straight back in.
TEST_F(MainWindowModuleTest, SignOutIsReachableFromTheMenu) {
  const auto contributions =
      ui_command_registry_.GetMenuContributions(MainMenuId::More);

  EXPECT_THAT(contributions,
              Contains(Field(&MenuContribution::command_id, ID_LOGOFF)));
  EXPECT_THAT(contributions,
              Contains(Field(&MenuContribution::command_id, ID_LOGIN)));
}

// Signing out must not be wired to the login handler. The two do opposite
// things to the session, and the pair used to share one callback taking a
// bool -- where the false branch was `// TODO: Logoff.` and did nothing at
// all.
TEST_F(MainWindowModuleTest, SignOutRunsTheSignOutHandler) {
  EXPECT_CALL(sign_out_handler_, Call());
  EXPECT_CALL(login_handler_, Call()).Times(0);

  ExecuteGlobalCommand(ID_LOGOFF);
}

TEST_F(MainWindowModuleTest, ConnectRunsTheLoginHandler) {
  EXPECT_CALL(login_handler_, Call());
  EXPECT_CALL(sign_out_handler_, Call()).Times(0);

  ExecuteGlobalCommand(ID_LOGIN);
}

TEST_F(MainWindowModuleTest, SpeechOptionLivesUnderSettings) {
  const auto contributions =
      ui_command_registry_.GetMenuContributions(MainMenuId::Settings);

  EXPECT_THAT(contributions,
              Contains(Field(&MenuContribution::command_id, ID_OPT_SPEECH)));
}

// Backlog 1118: only an administrator may switch control confirmation off.
// For anyone else the setting stays visible but disabled, reads as on —
// confirmation applies to them whatever the profile holds — and says why.
class ControlConfirmationSettingTest : public MainWindowModuleTest {
 protected:
  const BasicCommand<GlobalCommandContext>& Command() {
    const auto* command =
        controller_env_.global_commands_.FindCommand(ID_WRITE_CONFIRMATION);
    scada::base::Check(command != nullptr);
    return *command;
  }

  GlobalCommandContext Context() {
    return GlobalCommandContext{command_main_window_, command_dialog_service_};
  }

  void SetAdministrator(bool administrator) {
    ON_CALL(controller_env_.session_service_, GetAccessRights())
        .WillByDefault(
            Return(administrator
                       ? scada::AccessRightBit(scada::AccessRight::kConfigure)
                       : 0u));
  }
};

TEST_F(ControlConfirmationSettingTest, AnOperatorCannotSwitchItOff) {
  SetAdministrator(false);
  controller_env_.profile_.control_confirmation = false;
  const auto& command = Command();

  EXPECT_FALSE(command.enabled_handler(Context()));
  EXPECT_TRUE(command.checked_handler(Context()));
  EXPECT_EQ(command.disabled_reason_handler(Context()),
            u"Only an administrator can switch control confirmation off.");

  controller_env_.profile_.control_confirmation = true;
  command.execute_handler(Context());
  EXPECT_TRUE(controller_env_.profile_.control_confirmation);
}

TEST_F(ControlConfirmationSettingTest, AnAdministratorCanSwitchItOff) {
  SetAdministrator(true);
  controller_env_.profile_.control_confirmation = true;
  const auto& command = Command();

  EXPECT_TRUE(command.enabled_handler(Context()));
  command.execute_handler(Context());
  EXPECT_FALSE(controller_env_.profile_.control_confirmation);
  EXPECT_FALSE(command.checked_handler(Context()));
}
