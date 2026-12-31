#include "main_window/main_window.h"

#include "aui/models/simple_menu_model.h"
#include "aui/models/status_bar_model_impl.h"
#include "aui/models/status_bar_model_mock.h"
#include "aui/test/app_environment.h"
#include "aui/translation.h"
#include "base/async_completion.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "controller/action_manager.h"
#include "controller/command_registry.h"
#include "controller/command_ui_registry.h"
#include "controller/controller_factory_mock.h"
#include "controller/controller_mock.h"
#include "controller/qt/selection_panel_registry.h"
#include "controller/test/controller_environment.h"
#include "core/progress_host_impl.h"
#include "export/csv/csv_export_module.h"
#include "main_window/context_menu_model.h"
#include "main_window/main_window_manager.h"
#include "main_window/opened_view/opened_view.h"
#include "main_window/opened_view/opened_view_command_registry.h"
#include "main_window/opened_view/opened_view_command_router.h"
#include "main_window/selection_command_router.h"
#include "modules/graph/graph_component.h"
#include "modules/portfolio/portfolio_module.h"
#include "modules/summary/summary_component.h"
#include "modules/table/table_component.h"
#include "modules/timed_data/timed_data_component.h"
#include "print/service/print_module.h"
#include "profile/page.h"
#include "profile/profile.h"
#include "resources/common_resources.h"
#include "ui/qt/client_utils_qt.h"

#if defined(UI_QT)
#include "main_window/main_window_qt.h"
#endif

#include <gmock/gmock.h>

#if defined(UI_QT)
#include <QAction>
#include <QDockWidget>
#include <QEventLoop>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QTimer>
#include <QWidget>
#endif

#include "base/debug_util.h"

#include <span>
#include <string>
#include <vector>

using namespace testing;
namespace {

Awaitable<void> CompleteDownloadAsync() {
  co_return;
}

Awaitable<void> WaitDownloadAsync(scada::base::AsyncCompletion gate) {
  co_await gate.Wait();
}

class TestMainMenuModel final : public scada::aui::SimpleMenuModel {
 public:
  explicit TestMainMenuModel(std::u16string label = u"Top")
      : scada::aui::SimpleMenuModel{nullptr}, submenu_{nullptr} {
    submenu_.AddItem(1, u"Action");
    AddSubMenu(0, std::move(label), &submenu_);
  }

 private:
  scada::aui::SimpleMenuModel submenu_;
};

class TestActionController final : public Controller {
 public:
  explicit TestActionController(std::vector<unsigned> command_ids) {
    for (unsigned command_id : command_ids) {
      command_registry_.AddCommand(
          Command{command_id}.set_execute_handler([] {}));
    }
  }

  std::unique_ptr<UiView> Init(const WindowDefinition& definition) override {
#if defined(UI_QT)
    return std::make_unique<QWidget>();
#else
    return nullptr;
#endif
  }

  CommandHandler* GetCommandHandler(unsigned command_id) override {
    return command_registry_.GetCommandHandler(command_id);
  }

 private:
  CommandRegistry command_registry_;
};

// Reports the view as working from Init, the way a view whose data has not
// arrived yet does, and lets the test report it done later.
class WorkingReportingController final : public Controller {
 public:
  explicit WorkingReportingController(ControllerDelegate& delegate)
      : delegate_{delegate} {}

  std::unique_ptr<UiView> Init(const WindowDefinition& definition) override {
    delegate_.SetWorking(true);
#if defined(UI_QT)
    return std::make_unique<QWidget>();
#else
    return nullptr;
#endif
  }

  void FinishWorking() { delegate_.SetWorking(false); }

 private:
  ControllerDelegate& delegate_;
};

class TestOpenedViewCommandRouter final : public CommandHandler {
 public:
  explicit TestOpenedViewCommandRouter(Controller& controller)
      : controller_{controller} {}

  CommandHandler* GetCommandHandler(unsigned command_id) override {
    return controller_.GetCommandHandler(command_id);
  }

  bool IsCommandEnabled(unsigned command_id) const override {
    auto* handler =
        const_cast<Controller&>(controller_).GetCommandHandler(command_id);
    return handler && handler->IsCommandEnabled(command_id);
  }

  bool IsCommandChecked(unsigned command_id) const override {
    auto* handler =
        const_cast<Controller&>(controller_).GetCommandHandler(command_id);
    return handler && handler->IsCommandChecked(command_id);
  }

  void ExecuteCommand(unsigned command_id) override {
    auto* handler = controller_.GetCommandHandler(command_id);
    ASSERT_NE(handler, nullptr);
    handler->ExecuteCommand(command_id);
  }

 private:
  Controller& controller_;
};

class TestMainWindowInterface final : public MainWindowInterface {
 public:
  int GetMainWindowId() const override { return 1; }

  const Page& GetCurrentPage() const override { return page_; }
  void OpenPage(const Page& page) override { page_ = page; }
  void SetCurrentPageTitle(std::u16string_view title) override {}
  void SaveCurrentPage() override {}
  void DeleteCurrentPage() override {}

  OpenedViewInterface* GetActiveView() const override { return active_view_; }

  OpenedViewInterface* GetActiveDataView() const override {
    return active_view_;
  }

  void ActivateView(const OpenedViewInterface& view) override {
    active_view_ = const_cast<OpenedViewInterface*>(&view);
  }

  std::vector<OpenedViewInterface*> GetOpenedViews() const override {
    return active_view_ ? std::vector<OpenedViewInterface*>{active_view_}
                        : std::vector<OpenedViewInterface*>{};
  }

  Awaitable<OpenedViewInterface*> OpenView(
      const WindowDefinition& window_definition,
      bool activate = true) override {
    co_return nullptr;
  }

  OpenedViewInterface* FindViewByType(
      std::string_view window_type) const override {
    return nullptr;
  }

  void SplitView(OpenedViewInterface& view, bool vertically) override {}

 private:
  Page page_;
  OpenedViewInterface* active_view_ = nullptr;
};

struct TestOpenedViewState {
  explicit TestOpenedViewState(const WindowInfo& window_info)
      : definition{window_info} {}

  WindowDefinition definition;
  std::unique_ptr<OpenedView> view;
};

std::unique_ptr<TestOpenedViewState> MakeOpenedViewWithCommands(
    AnyExecutor executor,
    DialogService& dialog_service,
    std::vector<unsigned> command_ids) {
  auto state = std::make_unique<TestOpenedViewState>(
      ControllerEnvironment::kFakeWindowInfo);
  auto command_ids_ptr =
      std::make_shared<std::vector<unsigned>>(std::move(command_ids));

  state->view = std::make_unique<OpenedView>(OpenedViewContext{
      .executor_ = executor,
      .window_info_ = ControllerEnvironment::kFakeWindowInfo,
      .window_def_ = state->definition,
      .dialog_service_ = dialog_service,
      .controller_factory_ = [command_ids_ptr](
                                 unsigned command_id,
                                 ControllerDelegate& controller_delegate,
                                 DialogService& dialog_service) {
        return std::make_unique<TestActionController>(*command_ids_ptr);
      }});
  EXPECT_TRUE(state->view->Init());
  state->view->commands =
      std::make_unique<TestOpenedViewCommandRouter>(state->view->controller());

  return state;
}

bool MenuContainsCommand(scada::aui::MenuModel& menu_model,
                         unsigned command_id) {
  auto* model = &menu_model;
  int index = -1;
  return scada::aui::MenuModel::GetModelAndIndexForCommandId(command_id, &model,
                                                             &index);
}

void ExpectMenuContainsCommands(scada::aui::MenuModel& menu_model,
                                std::span<const unsigned> command_ids) {
  for (unsigned command_id : command_ids) {
    SCOPED_TRACE(command_id);
    EXPECT_TRUE(MenuContainsCommand(menu_model, command_id));
  }
}

#if defined(UI_QT)
bool NativeMenuContainsCommand(const QMenu& menu, unsigned command_id) {
  for (auto* action : menu.actions()) {
    if (action->data().isValid() && action->data().toUInt() == command_id) {
      return true;
    }

    if (auto* submenu = action->menu();
        submenu && NativeMenuContainsCommand(*submenu, command_id)) {
      return true;
    }
  }

  return false;
}

void ExpectNativeMenuContainsCommands(const QMenu& menu,
                                      std::span<const unsigned> command_ids) {
  for (unsigned command_id : command_ids) {
    SCOPED_TRACE(command_id);
    EXPECT_TRUE(NativeMenuContainsCommand(menu, command_id));
  }
}
#endif

}  // namespace

class MainWindowTest : public Test {
 public:
  MainWindowTest();
  ~MainWindowTest();

 protected:
  void ExpectOpenView();

  AppEnvironment app_env_;
  ControllerEnvironment controller_env_;

  MainWindowContext MakeMainWindowContext();

  UiCommandRegistry ui_command_registry_;

  StrictMock<MockFunction<void(const NodeCommandContext& context)>>
      node_command_handler_;

  StrictMock<MockControllerFactory> controller_factory_;

  StrictMock<MockFunction<std::unique_ptr<MainWindow>(int window_id)>>
      main_window_factory_;

  StrictMock<MockFunction<void()>> quit_handler_;

  StrictMock<MockFunction<std::unique_ptr<
      OpenedView>(MainWindow& main_window, WindowDefinition& window_def)>>
      opened_view_factory_;

  MainWindowManager main_window_manager_{
      {.profile_ = controller_env_.profile_,
       .main_window_factory_ = main_window_factory_.AsStdFunction(),
       .quit_handler_ = quit_handler_.AsStdFunction()}};

  // Production always injects a selection command router (see
  // MainWindowModule); mirror that so activating a view can route selection
  // commands instead of dereferencing a null router.
  std::shared_ptr<SelectionCommandRouter> selection_command_router_ =
      std::make_shared<SelectionCommandRouter>(SelectionCommandRouterContext{
          .selection_commands_ = controller_env_.selection_commands_});

  NiceMock<MockFunction<std::string()>> connection_info_provider_;

  ProgressHostImpl progress_host_;

  std::optional<MainWindow> main_window_;

  static constexpr int kWindowId = 111;
};

MainWindowTest::MainWindowTest() {
  MainWindow::SetHideForTesting();

  // Add an empty page so the main window won't try to call `CreateInitialPage`.
  // There are no registered controllers.
  controller_env_.profile_.AddPage({});

  // The activity rail conforms every opened page to the active pane mode, so
  // opening one asks the factory for that mode's panes (Objects, Portfolio)
  // whatever the page itself holds. That is the shell's own doing rather than
  // anything a test here drives, so it is permitted by default; a test that
  // cares about a particular view still says so with its own EXPECT_CALL, which
  // gMock matches ahead of this one.
  EXPECT_CALL(opened_view_factory_, Call(_, _))
      .Times(AnyNumber())
      .WillRepeatedly([](MainWindow&, WindowDefinition&) { return nullptr; });

#if defined(UI_QT)
  main_window_.emplace(MakeMainWindowContext());
#endif
}

MainWindowContext MainWindowTest::MakeMainWindowContext() {
  return {
      .executor_ = controller_env_.executor_,
      .ui_command_registry_ = ui_command_registry_,
      .window_id_ = kWindowId,
      .node_command_handler_ = node_command_handler_.AsStdFunction(),
      .file_manager_ = controller_env_.file_manager_,
      .main_window_manager_ = main_window_manager_,
      .profile_ = controller_env_.profile_,
      .opened_view_factory_ = opened_view_factory_.AsStdFunction(),
      .main_command_router_factory_ =
          [](MainWindowInterface& main_window, DialogService& dialog_service) {
            return std::make_unique<CommandHandler>();
          },
      .selection_command_router_ = selection_command_router_,
      .status_bar_model_ = std::make_shared<scada::aui::StatusBarModelImpl>(),
      .context_menu_factory_ =
          [](MainWindowInterface& main_window,
             CommandHandler& global_commands) {
            return std::make_unique<scada::aui::SimpleMenuModel>(nullptr);
          },
      .main_menu_factory_ =
          [](MainWindowInterface& main_window, DialogService& dialog_service,
             ViewManager& view_manager, CommandHandler& global_commands,
             scada::aui::MenuModel& context_menu_model) {
            return std::make_unique<scada::aui::SimpleMenuModel>(nullptr);
          },
      .connection_info_provider_ = connection_info_provider_.AsStdFunction(),
      .progress_host_ = progress_host_};
}

MainWindowTest::~MainWindowTest() {
  main_window_->CleanupForTesting();
}

void MainWindowTest::ExpectOpenView() {
  auto controller = std::make_unique<StrictMock<MockController>>();

  // Activating the opened view queries the controller for its selection and
  // contents models (see BaseMainWindow::SetActiveView). These tests don't
  // exercise selection/contents, so mirror the base Controller default of
  // returning none.
  EXPECT_CALL(*controller, GetSelectionModel())
      .Times(AnyNumber())
      .WillRepeatedly(Return(nullptr));
  EXPECT_CALL(*controller, GetContentsModel())
      .Times(AnyNumber())
      .WillRepeatedly(Return(nullptr));

// TODO: Generalize this test for all UIs.
#if defined(UI_QT)
  EXPECT_CALL(*controller, Init(/*window_def=*/_))
      .WillOnce(Return(ByMove(std::make_unique<QWidget>())));
#endif

  EXPECT_CALL(controller_factory_,
              Call(/*command_id=*/_,
                   /*controller_delegate=*/_, /*dialog_service=*/_))
      .WillOnce(Return(ByMove(std::move(controller))));

  // The passed window definition is copied into the page.
  EXPECT_CALL(opened_view_factory_, Call(/*main_window=*/_,
                                         /*window_def=*/_))
      .WillOnce([this](MainWindow& main_window, WindowDefinition& window_def) {
        auto opened_view = std::make_unique<OpenedView>(OpenedViewContext{
            .executor_ = controller_env_.executor_,
            .window_info_ = ControllerEnvironment::kFakeWindowInfo,
            .window_def_ = window_def,
            .dialog_service_ = main_window.GetDialogService(),
            .controller_factory_ = controller_factory_.AsStdFunction()});
        EXPECT_TRUE(opened_view->Init());
        return opened_view;
      });
}

TEST_F(MainWindowTest, Close_InvokesQuitHandler) {
  EXPECT_CALL(quit_handler_, Call());

  main_window_->Close();
}

#if defined(UI_QT)
// Owns everything a bare MainWindow needs so menu-bar tests can vary just the
// label the main-menu model contributes.
class MainWindowQtHarness {
 public:
  explicit MainWindowQtHarness(
      std::u16string top_menu_label,
      const SelectionPanelRegistry* selection_panels = nullptr) {
    MainWindow::SetHideForTesting();
    controller_env_.profile_.AddPage({});
    // The activity rail conforms the opened page to the active pane mode, so
    // the shell asks for that mode's panes whatever the page itself holds.
    EXPECT_CALL(opened_view_factory_, Call(_, _))
        .Times(AnyNumber())
        .WillRepeatedly([](MainWindow&, WindowDefinition&) { return nullptr; });
    main_window_.emplace(MainWindowContext{
        .executor_ = controller_env_.executor_,
        .ui_command_registry_ = ui_command_registry_,
        .window_id_ = 111,
        .node_command_handler_ = node_command_handler_.AsStdFunction(),
        .file_manager_ = controller_env_.file_manager_,
        .main_window_manager_ = main_window_manager_,
        .profile_ = controller_env_.profile_,
        .opened_view_factory_ = opened_view_factory_.AsStdFunction(),
        .main_command_router_factory_ =
            [](MainWindowInterface& main_window,
               DialogService& dialog_service) {
              return std::make_unique<CommandHandler>();
            },
        .status_bar_model_ = std::make_shared<scada::aui::StatusBarModelImpl>(),
        .context_menu_factory_ =
            [](MainWindowInterface& main_window,
               CommandHandler& global_commands) {
              return std::make_unique<scada::aui::SimpleMenuModel>(nullptr);
            },
        .main_menu_factory_ =
            [label = std::move(top_menu_label)](
                MainWindowInterface& main_window, DialogService& dialog_service,
                ViewManager& view_manager, CommandHandler& global_commands,
                scada::aui::MenuModel& context_menu_model) {
              return std::make_unique<TestMainMenuModel>(label);
            },
        .connection_info_provider_ = connection_info_provider_.AsStdFunction(),
        .progress_host_ = progress_host_,
        .selection_panel_registry_ = selection_panels});
  }

  ~MainWindowQtHarness() { main_window_->CleanupForTesting(); }

  MainWindow& main_window() { return *main_window_; }

  // Opens `menu` the way Qt does, so the model-driven contents are built.
  // aboutToShow is a signal, so it cannot be emitted from outside QMenu;
  // invoking it through the meta-object is the supported equivalent.
  static void Show(QMenu& menu) {
    QMetaObject::invokeMethod(&menu, "aboutToShow");
  }

  static std::vector<QString> TopLevelTitles(const MainWindow& main_window) {
    std::vector<QString> titles;
    for (const auto* action : main_window.menuBar()->actions())
      titles.push_back(action->text());
    return titles;
  }

 private:
  AppEnvironment app_env_;
  ControllerEnvironment controller_env_;
  UiCommandRegistry ui_command_registry_;
  StrictMock<MockFunction<void(const NodeCommandContext& context)>>
      node_command_handler_;
  StrictMock<MockFunction<std::unique_ptr<MainWindow>(int window_id)>>
      main_window_factory_;
  StrictMock<MockFunction<void()>> quit_handler_;
  MainWindowManager main_window_manager_{
      {.profile_ = controller_env_.profile_,
       .main_window_factory_ = main_window_factory_.AsStdFunction(),
       .quit_handler_ = quit_handler_.AsStdFunction()}};
  StrictMock<MockFunction<std::unique_ptr<
      OpenedView>(MainWindow& main_window, WindowDefinition& window_def)>>
      opened_view_factory_;
  NiceMock<MockFunction<std::string()>> connection_info_provider_;
  ProgressHostImpl progress_host_;
  std::optional<MainWindow> main_window_;
};

// A module's specialist panel, reduced to what the shell can observe: its
// identity, the selections it is handed, and whether it says it applies.
class FakeSelectionPanel final : public SelectionPanel {
 public:
  FakeSelectionPanel(std::string name, int& show_count, bool applies)
      : name_{std::move(name)}, show_count_{show_count}, applies_{applies} {}

  std::string object_name() const override { return name_; }
  std::u16string title() const override {
    return std::u16string(name_.begin(), name_.end());
  }
  QWidget& widget() override { return *widget_; }
  bool ShowSelection(const SelectionModel* selection) override {
    ++show_count_;
    last_selection_was_null = selection == nullptr;
    return applies_;
  }

  bool last_selection_was_null = false;

 private:
  const std::string name_;
  int& show_count_;
  const bool applies_;
  // Owned by the Inspector once hosted, as a real panel's widget is.
  QWidget* widget_ = new QWidget;
};

SelectionPanelFactory MakeFakePanel(std::string name,
                                    int& show_count,
                                    bool applies = false) {
  return [name = std::move(name), &show_count,
          applies](const SelectionPanelContext& context)
             -> std::unique_ptr<SelectionPanel> {
    // The window hands every panel a way to resolve commands against the
    // active view, whatever else its context lacks.
    EXPECT_TRUE(context.resolve_command);
    return std::make_unique<FakeSelectionPanel>(name, show_count, applies);
  };
}

std::vector<QString> RightDockNames(const MainWindow& main_window) {
  std::vector<QString> names;
  for (QDockWidget* dock : main_window.findChildren<QDockWidget*>()) {
    if (main_window.dockWidgetArea(dock) == Qt::RightDockWidgetArea)
      names.push_back(dock->objectName());
  }
  return names;
}

// Backlog 722: the shell builds whatever panels the modules registered,
// without naming any of them, and a factory declining to build is a panel the
// window simply does not have. Since 2026-11-28 they are sections of the
// Inspector, not docks tabbed behind it, so the right column holds the
// Inspector alone (docs/client/ux/view-detail-consolidation.md).
TEST(MainWindowQtTest, RegisteredSelectionPanelsBecomeInspectorSections) {
  int first_shows = 0;
  int second_shows = 0;
  SelectionPanelRegistry registry;
  registry.Register(MakeFakePanel("FirstDock", first_shows));
  registry.Register(
      [](const SelectionPanelContext&) -> std::unique_ptr<SelectionPanel> {
        return nullptr;
      });
  registry.Register(MakeFakePanel("SecondDock", second_shows));

  MainWindowQtHarness harness{u"Top", &registry};

  EXPECT_THAT(RightDockNames(harness.main_window()),
              ElementsAre(QStringLiteral("InspectorDock")));
  auto* inspector =
      harness.main_window().findChild<QDockWidget*>("InspectorDock");
  ASSERT_NE(inspector, nullptr);
  EXPECT_NE(inspector->findChild<QWidget*>("FirstDock"), nullptr);
  EXPECT_NE(inspector->findChild<QWidget*>("SecondDock"), nullptr);
}

// A section shows only while its panel applies, and only under the element
// card: with no selection (the first page opening) nothing applies to show.
TEST(MainWindowQtTest, ASectionIsHiddenWhileItsPanelDoesNotApply) {
  int shows = 0;
  SelectionPanelRegistry registry;
  registry.Register(MakeFakePanel("NeverApplies", shows, /*applies=*/false));

  MainWindowQtHarness harness{u"Top", &registry};

  auto* section = harness.main_window().findChild<QWidget*>("NeverApplies");
  ASSERT_NE(section, nullptr);
  EXPECT_TRUE(section->parentWidget()->isHidden());
}

// Every selection change reaches every panel; which selections a panel shows
// is the panel's own decision. Opening the first page is one such change, with
// no active view and so no selection.
TEST(MainWindowQtTest, EverySelectionChangeReachesEveryPanel) {
  int shows = 0;
  SelectionPanelRegistry registry;
  registry.Register(MakeFakePanel("FakeDock", shows));

  MainWindowQtHarness harness{u"Top", &registry};

  EXPECT_GE(shows, 1);
}

TEST(MainWindowQtTest, NoRegistryMeansTheInspectorAlone) {
  MainWindowQtHarness harness{u"Top"};

  EXPECT_THAT(RightDockNames(harness.main_window()),
              ElementsAre(QStringLiteral("InspectorDock")));
}

// Window > Inspector (ID_VIEW_INSPECTOR, Ctrl+I) runs these. Nothing is
// selected here, so the dock is away until the command brings it. When it is
// there at all is InspectorVisibility's, tested on its own.
TEST(MainWindowQtTest, TheInspectorTogglesAndReportsItsVisibility) {
  MainWindowQtHarness harness{u"Top"};
  MainWindow& window = harness.main_window();
  auto* dock = window.findChild<QDockWidget*>("InspectorDock");
  ASSERT_NE(dock, nullptr);

  EXPECT_TRUE(window.HasInspector());
  EXPECT_FALSE(window.IsInspectorVisible());

  window.SetInspectorVisible(true);
  EXPECT_TRUE(window.IsInspectorVisible());
  EXPECT_FALSE(dock->isHidden());

  dock->close();  // what the dock's own close button does
  EXPECT_FALSE(window.IsInspectorVisible());

  window.RevealInspector();
  EXPECT_TRUE(window.IsInspectorVisible());

  window.SetInspectorVisible(false);
  EXPECT_FALSE(window.IsInspectorVisible());
  EXPECT_TRUE(dock->isHidden());
}

TEST(MainWindowQtTest, MenuBarPopulatesTopLevelMenusImmediately) {
  MainWindowQtHarness harness{u"Top"};

  // Exactly the menus the model contributes. The appearance opt-in used to add
  // a fallback Settings menu here; it now lives in the menu model itself
  // (AppearanceMenuModel), so MainWindow no longer appends anything.
  ASSERT_THAT(harness.main_window().menuBar()->actions(), SizeIs(1));
  auto* top_menu = harness.main_window().menuBar()->actions().front()->menu();
  ASSERT_NE(top_menu, nullptr);
  EXPECT_THAT(top_menu->actions(), SizeIs(1));
}

TEST(MainWindowQtTest, MenuBarDoesNotDuplicateTheModelDrivenSettingsMenu) {
  const QString settings_title =
      QString::fromStdU16String(Translate("Settings"));
  MainWindowQtHarness harness{Translate("Settings")};

  // Regression: the experimental-UX toggle used to be appended as a second
  // top-level Translate("Settings") menu, so the menu bar showed two identical
  // adjacent titles. Removing the fallback removed the whole class of bug, but
  // the menu bar must still show exactly what the model asked for.
  EXPECT_THAT(MainWindowQtHarness::TopLevelTitles(harness.main_window()),
              ElementsAre(settings_title));
}

// The screenshot generator's `auto-menu` context captures render the menu
// `ShowPopupMenu` builds, and they can only do that because the interceptor
// gets it *instead of* `exec()`. Two things have to hold, and neither is
// visible at a call site:
//
//   - `ShowPopupMenu` must RETURN when an interceptor is installed. Without
//     the early return, `QMenu::exec` runs a nested event loop that offscreen
//     nothing dismisses, so the generator hangs rather than failing.
//   - The menu handed over must be the built one, not an empty shell, so a
//     published capture cannot document a menu nobody sees.
//
// Clearing the interceptor is deliberately not exercised here: the only
// observable difference is that `exec()` runs, which is exactly the blocking
// call this seam exists to avoid.
TEST(MainWindowQtTest, PopupMenuInterceptorReceivesTheBuiltMenuInsteadOfExec) {
  MainWindowQtHarness harness{u"Top"};

  scada::aui::SimpleMenuModel merge_menu{nullptr};
  merge_menu.AddItem(ID_PRINT, Translate("Print"));

  int calls = 0;
  QStringList rows;
  harness.main_window().SetPopupMenuInterceptor([&](QMenu& menu) {
    ++calls;
    for (const QAction* action : menu.actions()) {
      if (!action->isSeparator())
        rows << action->text();
    }
  });

  // Returns at all — the assertion the generator depends on. A missing early
  // return hangs here rather than failing.
  harness.main_window().ShowPopupMenu(&merge_menu, scada::aui::Point{},
                                      /*right_click=*/true);

  EXPECT_EQ(calls, 1);
  EXPECT_THAT(rows, Contains(QString::fromStdU16String(Translate("Print"))))
      << "the interceptor was handed a menu without the caller's merge_menu "
         "rows, so it is not the menu ShowPopupMenu would have popped up";
}

// Regression: SetWindowFlashing was an empty body, so «Flash Main Window on
// Event» was a live Settings checkbox an operator could tick for nothing
// (backlog 636). What this pins is that the request is acted on and latched.
// It cannot reach the taskbar entry itself: QApplication::alert hands the state
// to QPlatformWindow, Qt exposes no way to read it back, and the harness hides
// the window, so there is no platform window to alert in the first place. The
// call is still made — it is inert here rather than skipped.
TEST(MainWindowQtTest, WindowFlashingFollowsTheRequestedState) {
  MainWindowQtHarness harness{u"Top"};

  EXPECT_FALSE(harness.main_window().IsWindowFlashing());

  harness.main_window().SetWindowFlashing(true);
  EXPECT_TRUE(harness.main_window().IsWindowFlashing());

  // OnEvents calls in with `true` only when events arrive, so each call is a
  // new arrival and re-raises the alert — a latch on the first one meant a new
  // critical did not flash while older events stood (backlog 890).
  harness.main_window().SetWindowFlashing(true);
  EXPECT_TRUE(harness.main_window().IsWindowFlashing());
  EXPECT_EQ(harness.main_window().window_alert_count(), 2);

  harness.main_window().SetWindowFlashing(false);
  EXPECT_FALSE(harness.main_window().IsWindowFlashing());
}
#endif

// TODO: Generalize this test for all UIs.
#if defined(UI_QT)
TEST_F(MainWindowTest, OpenView_DownloadSucceeds_OpensViewNormally) {
  auto window_def =
      WindowDefinition{ControllerEnvironment::kFakeWindowInfo}.set_path(
          "some/path");

  EXPECT_CALL(controller_env_.file_manager_,
              DownloadFileFromServer(window_def.path));

  ExpectOpenView();

  WaitAwaitable(controller_env_.executor_,
                main_window_->OpenView(window_def, /*make_active=*/true));
}
#endif

// TODO: Generalize this test for all UIs.
#if defined(UI_QT)
TEST_F(MainWindowTest, OpenView_NoPathSkipsDownloadAndOpensView) {
  auto window_def = WindowDefinition{ControllerEnvironment::kFakeWindowInfo};

  ExpectOpenView();

  WaitAwaitable(controller_env_.executor_,
                main_window_->OpenView(window_def, /*make_active=*/true));
}
#endif

// TODO: Generalize this test for all UIs.
#if defined(UI_QT)
TEST_F(MainWindowTest,
       OpenView_DownloadCompletes_ProceedsToOpenedViewNormally) {
  auto window_def =
      WindowDefinition{ControllerEnvironment::kFakeWindowInfo}.set_path(
          "some/path");

  EXPECT_CALL(controller_env_.file_manager_,
              DownloadFileFromServer(window_def.path))
      .WillOnce(
          [](const std::filesystem::path&) { return CompleteDownloadAsync(); });

  ExpectOpenView();

  WaitAwaitable(controller_env_.executor_,
                main_window_->OpenView(window_def, /*make_active=*/true));
}
#endif

#if defined(UI_QT)
// A controller may ask for a view as its own closes; the request belongs to the
// window by then.
TEST_F(MainWindowTest, OpenView_AskedByAViewThatClosesAtOnce_StillOpens) {
  WindowDefinition closing_def{ControllerEnvironment::kFakeWindowInfo};
  ControllerDelegate* delegate = nullptr;
  auto closing_view = std::make_unique<OpenedView>(OpenedViewContext{
      .executor_ = controller_env_.executor_,
      .main_window_ = &*main_window_,
      .window_info_ = ControllerEnvironment::kFakeWindowInfo,
      .window_def_ = closing_def,
      .dialog_service_ = controller_env_.dialog_service_,
      .controller_factory_ =
          [&delegate](unsigned, ControllerDelegate& controller_delegate,
                      DialogService&) -> std::unique_ptr<Controller> {
        delegate = &controller_delegate;
        return std::make_unique<TestActionController>(std::vector<unsigned>{});
      }});
  EXPECT_TRUE(closing_view->Init());
  ASSERT_THAT(delegate, NotNull());

  delegate->OpenView(WindowDefinition{ControllerEnvironment::kFakeWindowInfo});
  closing_view.reset();

  ExpectOpenView();
  Drain(controller_env_.executor_);
}

// Backlog 727: a closed window outlives its close event, so a view opened in it
// by a download that finishes late would stay subscribed where nobody can see
// it.
TEST_F(MainWindowTest, OpenView_WindowClosedDuringDownload_OpensNothing) {
  static constexpr int kSecondWindowId = 222;
  EXPECT_CALL(main_window_factory_, Call(kSecondWindowId))
      .WillOnce([this](int window_id) {
        MainWindowContext context = MakeMainWindowContext();
        context.window_id_ = window_id;
        return std::make_unique<MainWindow>(std::move(context));
      });
  MainWindow* window = main_window_manager_.OpenMainWindow(kSecondWindowId);
  ASSERT_THAT(window, NotNull());

  const auto window_def =
      WindowDefinition{ControllerEnvironment::kFakeWindowInfo}.set_path(
          "some/path");
  scada::base::AsyncCompletion download{controller_env_.executor_};
  EXPECT_CALL(controller_env_.file_manager_,
              DownloadFileFromServer(window_def.path))
      .WillOnce([download](const std::filesystem::path&) {
        return WaitDownloadAsync(download);
      });
  auto opening =
      StartAwaitable(controller_env_.executor_,
                     window->OpenView(window_def, /*make_active=*/true));
  Drain(controller_env_.executor_);
  ASSERT_FALSE(opening->done);
  const MainWindowRef ref = window->GetRef();
  EXPECT_EQ(ref.get(), window);

  // The only window the manager knows, so closing it asks to quit.
  EXPECT_CALL(quit_handler_, Call());
  // Closed, and not deleted until the event loop runs.
  window->close();
  EXPECT_EQ(ref.get(), nullptr);

  EXPECT_CALL(opened_view_factory_, Call(_, _)).Times(0);
  download.Complete();
  Drain(controller_env_.executor_);

  EXPECT_TRUE(opening->done);
  // Unwound, not completed with null: callers report null in a dialog of the
  // window that is gone.
  EXPECT_TRUE(opening->error);
}

// The Inspector follows the selection after a delay, which can run out when the
// window is closed already.
TEST_F(MainWindowTest, AClosedWindowDoesNotReturnToTheProfile) {
  static constexpr int kClosedWindowId = 222;
  static constexpr int kOtherWindowId = 223;
  int show_count = 0;
  SelectionPanelRegistry selection_panels;
  selection_panels.Register([&show_count](const SelectionPanelContext&) {
    return std::make_unique<FakeSelectionPanel>("Panel", show_count,
                                                /*applies=*/true);
  });
  EXPECT_CALL(main_window_factory_, Call(_))
      .Times(2)
      .WillRepeatedly([&](int window_id) {
        MainWindowContext context = MakeMainWindowContext();
        context.window_id_ = window_id;
        context.selection_panel_registry_ = &selection_panels;
        return std::make_unique<MainWindow>(std::move(context));
      });
  MainWindow* window = main_window_manager_.OpenMainWindow(kClosedWindowId);
  MainWindow* other = main_window_manager_.OpenMainWindow(kOtherWindowId);
  Profile& profile = controller_env_.profile_;
  ASSERT_THAT(profile.FindMainWindow(kClosedWindowId), NotNull());

  window->close();
  ASSERT_THAT(profile.FindMainWindow(kClosedWindowId), IsNull());

  // The other window's Inspector comes up, so the delay has run out for both.
  QEventLoop loop;
  QTimer poll;
  QObject::connect(&poll, &QTimer::timeout, &loop, [&] {
    if (other->IsInspectorVisible())
      loop.quit();
  });
  poll.start(10);
  QTimer::singleShot(10000, &loop, &QEventLoop::quit);
  loop.exec();
  EXPECT_TRUE(other->IsInspectorVisible());
  EXPECT_THAT(profile.FindMainWindow(kClosedWindowId), IsNull());

  profile.NotifyChange();
  EXPECT_THAT(profile.FindMainWindow(kClosedWindowId), IsNull());

  EXPECT_CALL(quit_handler_, Call());
  other->close();
}

// It used to stay in memory, with its subscriptions and timers.
TEST_F(MainWindowTest, AClosedWindowIsDestroyed) {
  EXPECT_CALL(main_window_factory_, Call(_)).WillOnce([&](int window_id) {
    MainWindowContext context = MakeMainWindowContext();
    context.window_id_ = window_id;
    return std::make_unique<MainWindow>(std::move(context));
  });
  const QPointer<MainWindow> window =
      main_window_manager_.OpenMainWindow(/*window_id=*/224);
  DialogService& dialog_service = window->GetDialogService();
  EXPECT_EQ(dialog_service.GetParentWidget(), window.data());

  // Closed under a menu, whose loop is nested in the main one. The window's
  // code is below it on the stack, so the window has to stay.
  EXPECT_CALL(quit_handler_, Call());
  QEventLoop main_loop;
  QTimer::singleShot(0, &main_loop, [&] {
    QEventLoop menu_loop;
    QTimer::singleShot(0, &menu_loop, [&] {
      window->close();
      EXPECT_FALSE(window.isNull());
      // Queued behind the manager's own timer.
      QTimer::singleShot(1, &menu_loop, &QEventLoop::quit);
    });
    menu_loop.exec();
    EXPECT_FALSE(window.isNull());
  });
  QObject::connect(window, &QObject::destroyed, &main_loop, &QEventLoop::quit);
  QTimer::singleShot(10000, &main_loop, &QEventLoop::quit);
  main_loop.exec();
  EXPECT_TRUE(window.isNull());

  // A command still waiting for the server can report its result.
  EXPECT_EQ(dialog_service.GetParentWidget(), nullptr);
}
#endif

#if defined(UI_QT)
TEST_F(MainWindowTest, ContextMenuShowsExpectedActionsForActiveOpenedView) {
  OpenedViewCommandRegistry opened_view_command_registry;

  GraphModule graph_module{GraphModuleContext{
      .executor_ = controller_env_.executor_,
      .file_cache_ = controller_env_.file_cache_,
      .global_commands_ = controller_env_.global_commands_,
      .selection_commands_ = controller_env_.selection_commands_,
      .ui_command_registry_ = ui_command_registry_}};
  TableModule table_module{TableModuleContext{
      .executor_ = controller_env_.executor_,
      .session_service_ = controller_env_.session_service_,
      .global_commands_ = controller_env_.global_commands_,
      .selection_commands_ = controller_env_.selection_commands_,
      .ui_command_registry_ = ui_command_registry_}};
  SummaryModule summary_module{SummaryModuleContext{
      .executor_ = controller_env_.executor_,
      .selection_commands_ = controller_env_.selection_commands_,
      .ui_command_registry_ = ui_command_registry_}};
  TimedDataModule timed_data_module{TimedDataModuleContext{
      .executor_ = controller_env_.executor_,
      .selection_commands_ = controller_env_.selection_commands_,
      .ui_command_registry_ = ui_command_registry_}};
  PrintModule print_module{PrintModuleContext{
      .ui_command_registry_ = ui_command_registry_,
      .opened_view_commands_ = opened_view_command_registry}};
  CsvExportModule csv_export_module{CsvExportModuleContext{
      .ui_command_registry_ = ui_command_registry_,
      .opened_view_commands_ = opened_view_command_registry}};
  RegisterPortfolioCommandActions(ui_command_registry_);

  constexpr unsigned kGraphActions[] = {
      ID_VIEW_LEGEND,       ID_GRAPH_DOTS,  ID_GRAPH_STEPS,
      ID_GRAPH_SCROLL_BAR,  ID_GRAPH_COLOR, ID_GRAPH_SETUP,
      ID_GRAPH_BK_COLOR,    ID_NOW,         ID_GRAPH_ADD_PANE,
      ID_GRAPH_DELETE_PANE,
  };

  constexpr unsigned kTableActions[] = {
      ID_TABLE_CONFIG,
      ID_ADD_ITEMS,
      ID_EXPORT_CSV,
      ID_PRINT,
  };

  auto graph_view = MakeOpenedViewWithCommands(
      controller_env_.executor_, controller_env_.dialog_service_,
      {std::begin(kGraphActions), std::end(kGraphActions)});
  auto table_view = MakeOpenedViewWithCommands(
      controller_env_.executor_, controller_env_.dialog_service_,
      {std::begin(kTableActions), std::end(kTableActions)});

  TestMainWindowInterface main_window;
  CommandHandler global_commands;
  ContextMenuModel context_menu{
      main_window, ui_command_registry_.command_manager(), global_commands};

  main_window.ActivateView(*graph_view->view);

  context_menu.MenuWillShow();
  ExpectMenuContainsCommands(context_menu, kGraphActions);
  EXPECT_FALSE(MenuContainsCommand(context_menu, ID_TABLE_CONFIG));
  QMenu graph_menu;
  BuildMenu(graph_menu, context_menu);
  ExpectNativeMenuContainsCommands(graph_menu, kGraphActions);
  EXPECT_FALSE(NativeMenuContainsCommand(graph_menu, ID_TABLE_CONFIG));

  main_window.ActivateView(*table_view->view);

  context_menu.MenuWillShow();
  ExpectMenuContainsCommands(context_menu, kTableActions);
  EXPECT_FALSE(MenuContainsCommand(context_menu, ID_GRAPH_SETUP));
  QMenu table_menu;
  BuildMenu(table_menu, context_menu);
  ExpectNativeMenuContainsCommands(table_menu, kTableActions);
  EXPECT_FALSE(NativeMenuContainsCommand(table_menu, ID_GRAPH_SETUP));

  main_window.ActivateView(*graph_view->view);

  context_menu.MenuWillShow();
  ExpectMenuContainsCommands(context_menu, kGraphActions);
  EXPECT_FALSE(MenuContainsCommand(context_menu, ID_TABLE_CONFIG));
  QMenu reactivated_graph_menu;
  BuildMenu(reactivated_graph_menu, context_menu);
  ExpectNativeMenuContainsCommands(reactivated_graph_menu, kGraphActions);
  EXPECT_FALSE(
      NativeMenuContainsCommand(reactivated_graph_menu, ID_TABLE_CONFIG));
}
#endif

// When the current page is the last not opened, deletes the current page,
// creates another page and switches to it.
// Disabled because this test fixture intentionally does not register the full
// default controller/window set required by `CreateInitialPage()`.
TEST_F(MainWindowTest, DISABLED_DeleteCurrentPage_Last) {
  main_window_->DeleteCurrentPage();

  EXPECT_THAT(controller_env_.profile_.pages, SizeIs(1));
}

// When pages is NOT last, deletes the current page, creates to another page not
// opened page.
TEST_F(MainWindowTest, DeleteCurrentPage_NotLast) {
  int another_page_id = controller_env_.profile_.AddPage(Page{}).id;

  main_window_->DeleteCurrentPage();

  EXPECT_THAT(controller_env_.profile_.pages, SizeIs(1));
  EXPECT_EQ(main_window_->current_page().id, another_page_id);
}

// Deleting a page closes its windows without the per-window trash path, so a
// deleted page's windows used to vanish (backlog 924). They go to the trash,
// which keeps its usual size.
TEST(BaseMainWindowTrashTest, DeletedPageWindowsGoToTheTrashCapped) {
  Page page;
  for (int i = 0; i < BaseMainWindow::kMaxTrashWindows + 2; ++i) {
    WindowDefinition window{"NotAPane"};
    window.title = u"Window " + std::u16string(1, char16_t(u'A' + i));
    page.AddWindow(window);
  }
  Page trash;

  BaseMainWindow::MoveWindowsToTrash(page, trash);

  ASSERT_EQ(trash.GetWindowCount(), BaseMainWindow::kMaxTrashWindows);
  // The oldest are dropped; the last window of the page is kept.
  EXPECT_EQ(trash.GetWindow(trash.GetWindowCount() - 1).title,
            page.GetWindow(page.GetWindowCount() - 1).title);
}

// Task 155: the "[Loading]" title marker used to come from a 100 ms timer
// polling Controller::IsWorking(). It is now whatever the controller last
// reported -- including from inside Init, before any main window has the
// view, which must neither crash a headless host nor be lost.
TEST_F(MainWindowTest, OpenedViewShowsTheWorkingStateTheControllerReports) {
  WorkingReportingController* controller = nullptr;
  WindowDefinition definition{ControllerEnvironment::kFakeWindowInfo};
  OpenedView view{OpenedViewContext{
      .executor_ = controller_env_.executor_,
      .window_info_ = ControllerEnvironment::kFakeWindowInfo,
      .window_def_ = definition,
      .dialog_service_ = controller_env_.dialog_service_,
      .controller_factory_ =
          [&](unsigned command_id, ControllerDelegate& controller_delegate,
              DialogService& dialog_service) -> std::unique_ptr<Controller> {
        auto result =
            std::make_unique<WorkingReportingController>(controller_delegate);
        controller = result.get();
        return result;
      }}};
  EXPECT_TRUE(view.Init());
  ASSERT_THAT(controller, NotNull());

  const std::u16string loading = u"[" + Translate("Loading") + u"]";
  EXPECT_NE(view.GetDisplayTitle().find(loading), std::u16string::npos);
  EXPECT_EQ(view.GetWindowTitle().find(loading), std::u16string::npos);

  controller->FinishWorking();
  EXPECT_EQ(view.GetDisplayTitle(), view.GetWindowTitle());
}

// Backlog 1073: a view holding changes the operator has not written. The test
// says whether changes are pending and how the controller answers the close
// question; the answer is computed eagerly and handed back through a coroutine
// that takes it by value, so the hook may destroy the view (and with it this
// controller) without a frame reading a dead `this` afterwards.
class PendingChangesController final : public Controller {
 public:
  std::unique_ptr<UiView> Init(const WindowDefinition& definition) override {
#if defined(UI_QT)
    return std::make_unique<QWidget>();
#else
    return nullptr;
#endif
  }

  bool HasPendingChanges() const override { return pending_; }

  Awaitable<bool> ResolvePendingChanges() override {
    ++*resolve_calls_;
    // A copy, so a hook that destroys this controller is not destroying the
    // callable it is running in.
    std::function<bool()> hook = resolve_hook_;
    return Answer(hook ? hook() : true);
  }

  bool pending_ = false;
  std::function<bool()> resolve_hook_;
  // Outlives the controller, for the case where the hook destroys it.
  std::shared_ptr<int> resolve_calls_ = std::make_shared<int>(0);

 private:
  static Awaitable<bool> Answer(bool may_close) { co_return may_close; }
};

class OpenedViewRequestCloseTest : public Test {
 protected:
  std::unique_ptr<OpenedView> MakeView() {
    auto view = std::make_unique<OpenedView>(OpenedViewContext{
        .executor_ = controller_env_.executor_,
        .window_info_ = ControllerEnvironment::kFakeWindowInfo,
        .window_def_ = definition_,
        .dialog_service_ = controller_env_.dialog_service_,
        .controller_factory_ =
            [this](unsigned, ControllerDelegate&,
                   DialogService&) -> std::unique_ptr<Controller> {
          auto result = std::make_unique<PendingChangesController>();
          controller_ = result.get();
          return result;
        }});
    EXPECT_TRUE(view->Init());
    return view;
  }

  AppEnvironment app_env_;
  ControllerEnvironment controller_env_;
  WindowDefinition definition_{ControllerEnvironment::kFakeWindowInfo};
  PendingChangesController* controller_ = nullptr;
  StrictMock<MockFunction<void()>> close_;
};

// A window type without a controller, or one the session may not open.
TEST(OpenedViewInitTest, FailsWithoutAController) {
  AppEnvironment app_env;
  ControllerEnvironment controller_env;
  WindowDefinition definition{ControllerEnvironment::kFakeWindowInfo};
  OpenedView view{OpenedViewContext{
      .executor_ = controller_env.executor_,
      .window_info_ = ControllerEnvironment::kFakeWindowInfo,
      .window_def_ = definition,
      .dialog_service_ = controller_env.dialog_service_,
      .controller_factory_ = [](unsigned, ControllerDelegate&, DialogService&)
          -> std::unique_ptr<Controller> { return nullptr; }}};

  const std::expected<void, std::string> result = view.Init();
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), "View type not found");
}

TEST(OpenedViewInitTest, FailsWithoutAWidget) {
  AppEnvironment app_env;
  ControllerEnvironment controller_env;
  WindowDefinition definition{ControllerEnvironment::kFakeWindowInfo};
  OpenedView view{OpenedViewContext{
      .executor_ = controller_env.executor_,
      .window_info_ = ControllerEnvironment::kFakeWindowInfo,
      .window_def_ = definition,
      .dialog_service_ = controller_env.dialog_service_,
      .controller_factory_ = [](unsigned, ControllerDelegate&,
                                DialogService&) -> std::unique_ptr<Controller> {
        auto controller = std::make_unique<NiceMock<MockController>>();
        EXPECT_CALL(*controller, Init(_)).WillOnce(Return(ByMove(nullptr)));
        return controller;
      }}};

  const std::expected<void, std::string> result = view.Init();
  ASSERT_FALSE(result);
  EXPECT_EQ(result.error(), "Can't create widget");
}

// Nothing staged: the close is as immediate as it always was, and the
// controller is never asked.
TEST_F(OpenedViewRequestCloseTest, NothingPendingClosesAtOnce) {
  std::unique_ptr<OpenedView> view = MakeView();

  EXPECT_CALL(close_, Call());
  view->RequestClose(close_.AsStdFunction());

  EXPECT_EQ(*controller_->resolve_calls_, 0);
}

// Pending changes: the controller is asked first, and the view closes only
// once it agrees.
TEST_F(OpenedViewRequestCloseTest,
       PendingChangesCloseOnlyAfterTheControllerAgrees) {
  std::unique_ptr<OpenedView> view = MakeView();
  controller_->pending_ = true;
  controller_->resolve_hook_ = [] { return true; };

  view->RequestClose(close_.AsStdFunction());
  Mock::VerifyAndClearExpectations(&close_);  // not closed synchronously

  EXPECT_CALL(close_, Call());
  Drain(controller_env_.executor_);
  EXPECT_EQ(*controller_->resolve_calls_, 1);
}

// Cancel keeps the view, and the next request asks again rather than being
// swallowed as "already asking".
TEST_F(OpenedViewRequestCloseTest,
       CancelKeepsTheViewAndTheNextRequestAsksAgain) {
  std::unique_ptr<OpenedView> view = MakeView();
  controller_->pending_ = true;
  controller_->resolve_hook_ = [] { return false; };

  view->RequestClose(close_.AsStdFunction());
  Drain(controller_env_.executor_);
  view->RequestClose(close_.AsStdFunction());
  Drain(controller_env_.executor_);

  EXPECT_EQ(*controller_->resolve_calls_, 2);
}

// A second close click while the question is up must not stack a second one.
TEST_F(OpenedViewRequestCloseTest, ASecondRequestWhileAskingIsIgnored) {
  std::unique_ptr<OpenedView> view = MakeView();
  controller_->pending_ = true;
  StrictMock<MockFunction<void()>> second_close;
  controller_->resolve_hook_ = [&] {
    view->RequestClose(second_close.AsStdFunction());
    return true;
  };

  EXPECT_CALL(close_, Call());
  view->RequestClose(close_.AsStdFunction());
  Drain(controller_env_.executor_);

  EXPECT_EQ(*controller_->resolve_calls_, 1);
}

// The view went away while the question was up (the node was deleted, the
// page closed): the resumed request must not close — or touch — it.
TEST_F(OpenedViewRequestCloseTest, AViewDestroyedWhileAskingIsNotClosed) {
  std::unique_ptr<OpenedView> view = MakeView();
  controller_->pending_ = true;
  std::shared_ptr<int> resolve_calls = controller_->resolve_calls_;
  controller_->resolve_hook_ = [&] {
    view.reset();
    return true;
  };

  view->RequestClose(close_.AsStdFunction());
  Drain(controller_env_.executor_);

  EXPECT_FALSE(view);
  EXPECT_EQ(*resolve_calls, 1);
}

// Backlog 1077: closing a window asked about staged edits (1073), but anything
// else that closes views wholesale -- a page switch, a page delete, a sign-out
// -- went straight through. They now all ask the main window first.
#if defined(UI_QT)
class MainWindowResolvePendingChangesTest : public MainWindowTest {
 protected:
  // Opens one view in the main window whose controller reports staged edits
  // according to `pending_`, and answers the prompt with `answer_`.
  void OpenPendingView() {
    EXPECT_CALL(opened_view_factory_, Call(_, _))
        .WillOnce([this](MainWindow& main_window,
                         WindowDefinition& window_def) {
          auto opened_view = std::make_unique<OpenedView>(OpenedViewContext{
              .executor_ = controller_env_.executor_,
              .window_info_ = ControllerEnvironment::kFakeWindowInfo,
              .window_def_ = window_def,
              .dialog_service_ = main_window.GetDialogService(),
              .controller_factory_ =
                  [this](unsigned, ControllerDelegate&,
                         DialogService&) -> std::unique_ptr<Controller> {
                auto controller = std::make_unique<PendingChangesController>();
                controller->pending_ = pending_;
                controller->resolve_calls_ = resolve_calls_;
                controller->resolve_hook_ = [this] { return answer_(); };
                return controller;
              }});
          EXPECT_TRUE(opened_view->Init());
          return opened_view;
        });
    WaitAwaitable(controller_env_.executor_,
                  main_window_->OpenView(
                      WindowDefinition{ControllerEnvironment::kFakeWindowInfo},
                      /*make_active=*/true));
  }

  bool pending_ = true;
  std::function<bool()> answer_ = [] { return true; };
  std::shared_ptr<int> resolve_calls_ = std::make_shared<int>(0);
};

TEST_F(MainWindowResolvePendingChangesTest, NothingStagedGoesAheadUnasked) {
  pending_ = false;
  OpenPendingView();

  EXPECT_TRUE(WaitAwaitable(controller_env_.executor_,
                            main_window_->ResolvePendingChanges()));
  EXPECT_EQ(*resolve_calls_, 0);
}

TEST_F(MainWindowResolvePendingChangesTest, AnAppliedOrDiscardedEditGoesAhead) {
  OpenPendingView();

  EXPECT_TRUE(WaitAwaitable(controller_env_.executor_,
                            main_window_->ResolvePendingChanges()));
  EXPECT_EQ(*resolve_calls_, 1);
}

TEST_F(MainWindowResolvePendingChangesTest, CancelStopsTheCaller) {
  answer_ = [] { return false; };
  OpenPendingView();

  EXPECT_FALSE(WaitAwaitable(controller_env_.executor_,
                             main_window_->ResolvePendingChanges()));
  EXPECT_EQ(*resolve_calls_, 1);

  // Cancel is not sticky: the next request asks again.
  answer_ = [] { return true; };
  EXPECT_TRUE(WaitAwaitable(controller_env_.executor_,
                            main_window_->ResolvePendingChanges()));
  EXPECT_EQ(*resolve_calls_, 2);
}

// A second request (say, a page switch clicked while the sign-out's prompt is
// up) must not stack a second prompt; it is refused instead.
TEST_F(MainWindowResolvePendingChangesTest,
       ASecondRequestWhileAskingIsRefused) {
  // Asked while the first prompt is still up: the hook runs inside it.
  bool spawned = false;
  std::optional<bool> second;
  answer_ = [this, &spawned, &second] {
    if (!spawned) {
      spawned = true;
      CoSpawn(controller_env_.executor_, [this, &second]() -> Awaitable<void> {
        second = co_await main_window_->ResolvePendingChanges();
      });
      Drain(controller_env_.executor_);
    }
    return true;
  };
  OpenPendingView();

  EXPECT_TRUE(WaitAwaitable(controller_env_.executor_,
                            main_window_->ResolvePendingChanges()));
  ASSERT_TRUE(second.has_value());
  EXPECT_FALSE(*second);
  EXPECT_EQ(*resolve_calls_, 1);
}
#endif

#if defined(UI_QT)
namespace {

// A journal of the current alarms, or any other view.
class AlarmJournalController final : public Controller {
 public:
  AlarmJournalController(ControllerDelegate& delegate,
                         bool shows_current_alarms)
      : delegate_{delegate}, shows_current_alarms_{shows_current_alarms} {}

  // What a filter does: the journal stops, or starts, listing every alarm.
  void SetShowsCurrentAlarms(bool shows) {
    shows_current_alarms_ = shows;
    delegate_.OnShowsCurrentAlarmsChanged();
  }

  std::unique_ptr<UiView> Init(const WindowDefinition& definition) override {
    return std::make_unique<QWidget>();
  }

  bool ShowsCurrentAlarms() const override { return shows_current_alarms_; }

 private:
  ControllerDelegate& delegate_;
  bool shows_current_alarms_;
};

// The bottom Events pane and a journal that lists the same alarms (backlog
// 1134).
class MainWindowEventsPaneTest : public MainWindowTest {
 protected:
  MainWindowEventsPaneTest() {
    // The events module is not part of this binary; these are its two windows.
    for (const WindowInfo* info : {&kPaneInfo, &kJournalInfo}) {
      controller_env_.controller_registry_.AddControllerFactory(
          *info, [](const ControllerContext&) {
            return std::unique_ptr<Controller>{};
          });
    }

    main_window_->CleanupForTesting();
    main_window_.reset();

    controller_env_.profile_.event_auto_show = true;
    controller_env_.profile_.event_auto_hide = false;

    EXPECT_CALL(opened_view_factory_, Call(_, _))
        .Times(AnyNumber())
        .WillRepeatedly([this](MainWindow& window, WindowDefinition& def) {
          return MakeView(window, def);
        });

    MainWindowContext context = MakeMainWindowContext();
    context.has_pending_events_ = [this] { return pending_events_; };
    main_window_.emplace(std::move(context));
    Settle();
  }

  std::unique_ptr<OpenedView> MakeView(MainWindow& window,
                                       WindowDefinition& def) {
    const WindowInfo* info = FindWindowInfoByName(def.type);
    if (!info)
      return nullptr;
    auto view = std::make_unique<OpenedView>(OpenedViewContext{
        .executor_ = controller_env_.executor_,
        .main_window_ = &window,
        .window_info_ = *info,
        .window_def_ = def,
        .dialog_service_ = window.GetDialogService(),
        .controller_factory_ = [is_journal = def.type == kJournal](
                                   unsigned, ControllerDelegate& delegate,
                                   DialogService&) {
          return std::make_unique<AlarmJournalController>(delegate, is_journal);
        }});
    EXPECT_TRUE(view->Init());
    return view;
  }

  void Settle() { Drain(controller_env_.executor_); }

  // What the event dispatcher does when an event arrives.
  void EventArrives() {
    pending_events_ = true;
    main_window_->UpdateEventsPane();
    Settle();
  }

  // A page with a trend in front and, as on the Overview, a journal behind it.
  static Page MakePage(int id, bool with_journal) {
    Page page;
    page.id = id;
    const int trend = page.AddWindow(WindowDefinition{kTrend}).id;
    page.layout.main.add(trend);
    if (with_journal) {
      const int journal = page.AddWindow(WindowDefinition{kJournal}).id;
      page.layout.main.add(journal);
    }
    return page;
  }

  void OpenPage(const Page& page) {
    static_cast<MainWindowInterface&>(*main_window_).OpenPage(page);
    Settle();
  }

  void Front(std::string_view type) {
    OpenedViewInterface* view = main_window_->FindViewByType(type);
    ASSERT_THAT(view, NotNull());
    main_window_->ActivateView(*view);
    Settle();
  }

  bool IsPaneOpen() const {
    return main_window_->FindViewByType(kPane) != nullptr;
  }

  static constexpr std::string_view kTrend = "Graph";
  static constexpr std::string_view kJournal = "EventJournal";
  static constexpr std::string_view kPane = "Event";

  static constexpr WindowInfo kPaneInfo{.command_id = ID_EVENT_VIEW,
                                        .name = kPane,
                                        .title = u"Events",
                                        .flags = WIN_SING | WIN_DOCKB};
  static constexpr WindowInfo kJournalInfo{.command_id = ID_EVENT_JOURNAL_VIEW,
                                           .name = kJournal,
                                           .title = u"Event Journal"};

  bool pending_events_ = false;
};

TEST_F(MainWindowEventsPaneTest, YieldsOnlyWhileTheJournalIsInFront) {
  OpenPage(MakePage(1, /*with_journal=*/true));
  EventArrives();
  // The journal is a tab behind the trend, so nothing lists the alarm yet.
  EXPECT_TRUE(IsPaneOpen());

  Front(kJournal);
  EXPECT_FALSE(IsPaneOpen());
  EventArrives();
  EXPECT_FALSE(IsPaneOpen());

  Front(kTrend);
  EXPECT_TRUE(IsPaneOpen());
  // It came back without taking the focus from what the operator opened.
  EXPECT_EQ(main_window_->GetActiveView(),
            main_window_->FindViewByType(kTrend));
}

TEST_F(MainWindowEventsPaneTest, ComesBackWhenAFilterHidesAlarms) {
  OpenPage(MakePage(1, /*with_journal=*/true));
  EventArrives();
  Front(kJournal);
  ASSERT_FALSE(IsPaneOpen());

  auto& journal = static_cast<AlarmJournalController&>(
      main_window_->GetActiveView()->controller());
  journal.SetShowsCurrentAlarms(false);
  Settle();
  EXPECT_TRUE(IsPaneOpen());

  journal.SetShowsCurrentAlarms(true);
  Settle();
  EXPECT_FALSE(IsPaneOpen());
}

// Auto-hide acts when the last event is acknowledged, not when a tab or a page
// is switched.
TEST_F(MainWindowEventsPaneTest, AutoHideClosesOnlyWhenEventsAreAcknowledged) {
  controller_env_.profile_.event_auto_hide = true;
  OpenPage(MakePage(1, /*with_journal=*/true));
  main_window_->OpenPaneSync(GetWindowInfo(ID_EVENT_VIEW), /*activate=*/false);

  Front(kJournal);
  EXPECT_TRUE(IsPaneOpen());
  main_window_->SaveCurrentPage();
  const Page saved = main_window_->current_page();
  OpenPage(saved);
  EXPECT_TRUE(IsPaneOpen());

  main_window_->UpdateEventsPane();
  EXPECT_FALSE(IsPaneOpen());
}

TEST_F(MainWindowEventsPaneTest, ComesBackWhenTheJournalIsClosed) {
  OpenPage(MakePage(1, /*with_journal=*/true));
  EventArrives();
  Front(kJournal);
  ASSERT_FALSE(IsPaneOpen());

  main_window_->CloseView(*main_window_->GetActiveView());
  Settle();
  EXPECT_TRUE(IsPaneOpen());
}

TEST_F(MainWindowEventsPaneTest, ComesBackOnEveryPageWithoutAJournal) {
  OpenPage(MakePage(1, /*with_journal=*/true));
  EventArrives();
  Front(kJournal);
  ASSERT_FALSE(IsPaneOpen());

  OpenPage(MakePage(2, /*with_journal=*/false));
  EXPECT_TRUE(IsPaneOpen());
  OpenPage(MakePage(3, /*with_journal=*/false));
  EXPECT_TRUE(IsPaneOpen());
}

TEST_F(MainWindowEventsPaneTest, StaysClosedWithNothingPendingOrAutoShowOff) {
  OpenPage(MakePage(1, /*with_journal=*/true));
  EventArrives();
  Front(kJournal);
  ASSERT_FALSE(IsPaneOpen());

  pending_events_ = false;
  Front(kTrend);
  EXPECT_FALSE(IsPaneOpen());

  pending_events_ = true;
  Front(kJournal);
  controller_env_.profile_.event_auto_show = false;
  Front(kTrend);
  EXPECT_FALSE(IsPaneOpen());
}

TEST_F(MainWindowEventsPaneTest, APaneTheOperatorOpenedIsNotClosed) {
  OpenPage(MakePage(1, /*with_journal=*/true));
  pending_events_ = true;
  Front(kJournal);
  ASSERT_FALSE(IsPaneOpen());

  main_window_->OpenPaneSync(GetWindowInfo(ID_EVENT_VIEW), /*activate=*/true);
  Settle();
  Front(kTrend);
  Front(kJournal);
  EXPECT_TRUE(IsPaneOpen());
}

// Closing the pane by hand is not undone by moving between other tabs; the
// next event brings it back, as before.
TEST_F(MainWindowEventsPaneTest, APaneTheOperatorClosedStaysClosed) {
  OpenPage(MakePage(1, /*with_journal=*/false));
  EventArrives();
  ASSERT_TRUE(IsPaneOpen());

  main_window_->ClosePane(GetWindowInfo(ID_EVENT_VIEW));
  Settle();
  Front(kTrend);
  EXPECT_FALSE(IsPaneOpen());

  // Leaving a journal of the alarms does bring it back.
  OpenPage(MakePage(2, /*with_journal=*/true));
  Front(kJournal);
  ASSERT_FALSE(IsPaneOpen());
  Front(kTrend);
  EXPECT_TRUE(IsPaneOpen());
}

// Who opened the pane is saved with the page.
TEST_F(MainWindowEventsPaneTest, AReopenedPageKnowsWhoOpenedThePane) {
  for (const bool by_operator : {false, true}) {
    SCOPED_TRACE(by_operator);
    pending_events_ = false;
    OpenPage(MakePage(1, /*with_journal=*/true));
    if (by_operator) {
      main_window_->OpenPaneSync(GetWindowInfo(ID_EVENT_VIEW),
                                 /*activate=*/false);
      pending_events_ = true;
    } else {
      EventArrives();
    }
    ASSERT_TRUE(IsPaneOpen());
    main_window_->SaveCurrentPage();
    const Page saved = main_window_->current_page();

    OpenPage(MakePage(2, /*with_journal=*/false));
    OpenPage(saved);
    ASSERT_TRUE(IsPaneOpen());
    Front(kJournal);
    EXPECT_EQ(IsPaneOpen(), by_operator);
  }
}

}  // namespace
#endif
