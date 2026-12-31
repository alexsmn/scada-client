#include "main_window/pages/page_commands.h"

#include "aui/dialog_service_mock.h"
#include "aui/models/simple_menu_model.h"
#include "aui/test/app_environment.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "controller/command_registry.h"
#include "controller/command_ui_registry.h"
#include "core/global_command_context.h"
#include "favorites/favourites.h"
#include "filesystem/file_cache.h"
#include "filesystem/file_registry.h"
#include "main_window/main_menu/main_menu_model.h"
#include "main_window/main_window.h"
#include "main_window/main_window_manager.h"
#include "main_window/main_window_mock.h"
#include "main_window/view_manager.h"
#include "main_window/view_manager_delegate.h"
#include "profile/profile.h"

#include <QMainWindow>
#include <gmock/gmock.h>

#include <algorithm>
#include <chrono>

using namespace testing;

namespace {

class DummyViewManagerDelegate : public ViewManagerDelegate {
 public:
  std::unique_ptr<OpenedView> OnCreateView(
      WindowDefinition& definition) override {
    return nullptr;
  }
  void OnViewClosed(OpenedView& view) override {}
  void OnActiveViewChanged(OpenedView* view) override {}
  void OnShowTabPopupMenu(OpenedView& view,
                          const scada::aui::Point& point) override {}
  void OnShowNewViewMenu(const scada::aui::Point& point) override {}
};

Awaitable<std::u16string> ReturnTitleAsync(std::u16string title) {
  co_return title;
}

Awaitable<std::u16string> RejectTitleAsync() {
  throw std::exception{};
  co_return std::u16string{};
}

Awaitable<MessageBoxResult> ReturnMessageBoxResultAsync(
    MessageBoxResult result) {
  co_return result;
}

Awaitable<bool> ReturnResolvedAsync(bool resolved) {
  co_return resolved;
}

}  // namespace

class PageCommandsTest : public Test {
 protected:
  TestExecutor executor_;
  BasicCommandRegistry<GlobalCommandContext> commands_;
  Profile profile_;

  StrictMock<MockFunction<std::unique_ptr<MainWindow>(int window_id)>>
      main_window_factory_;

  StrictMock<MockFunction<void()>> quit_handler_;

  MainWindowManager main_window_manager_{{profile_,
                                          main_window_factory_.AsStdFunction(),
                                          quit_handler_.AsStdFunction()}};

  StrictMock<MockMainWindow> main_window_;
  StrictMock<MockDialogService> dialog_service_;
  UiCommandRegistry ui_command_registry_;
  StrictMock<
      MockFunction<Awaitable<std::u16string>(DialogService& dialog_service,
                                             std::u16string current_title)>>
      rename_prompt_runner_;

  GlobalCommandContext command_context_{.main_window = main_window_,
                                        .dialog_service = dialog_service_};

  PageCommands page_commands_{{executor_, commands_, ui_command_registry_,
                               profile_, main_window_manager_,
                               rename_prompt_runner_.AsStdFunction()}};
};

// Deleting a page asks first; it used to go on one click (backlog 924).
TEST_F(PageCommandsTest, DeletePageConfirmed) {
  Page page;
  page.title = u"Shift";
  auto* command = commands_.FindCommand(ID_PAGE_DELETE);
  ASSERT_THAT(command, NotNull());

  EXPECT_CALL(main_window_, GetCurrentPage()).WillRepeatedly(ReturnRef(page));
  EXPECT_CALL(dialog_service_,
              RunMessageBox(_, _, MessageBoxMode::QuestionYesNoDefaultNo))
      .WillOnce([](std::u16string_view, std::u16string_view, MessageBoxMode) {
        return ReturnMessageBoxResultAsync(MessageBoxResult::Yes);
      });
  InSequence sequence;
  EXPECT_CALL(main_window_, ResolvePendingChanges());
  EXPECT_CALL(main_window_, DeleteCurrentPage());

  command->execute_handler(command_context_);
  Drain(executor_);
}

TEST_F(PageCommandsTest, DeletePageDeclinedKeepsThePage) {
  Page page;
  page.title = u"Shift";
  auto* command = commands_.FindCommand(ID_PAGE_DELETE);
  ASSERT_THAT(command, NotNull());

  EXPECT_CALL(main_window_, GetCurrentPage()).WillRepeatedly(ReturnRef(page));
  EXPECT_CALL(dialog_service_,
              RunMessageBox(_, _, MessageBoxMode::QuestionYesNoDefaultNo))
      .WillOnce([](std::u16string_view, std::u16string_view, MessageBoxMode) {
        return ReturnMessageBoxResultAsync(MessageBoxResult::No);
      });
  // StrictMock: a DeleteCurrentPage() call here fails the test.

  command->execute_handler(command_context_);
  Drain(executor_);
}

// Backlog 1077: deleting the page closes its views, so the Properties
// window's staged edits are put to the operator after the delete is confirmed,
// and a Cancel there keeps the page.
TEST_F(PageCommandsTest, CancellingStagedEditsKeepsThePage) {
  Page page;
  page.title = u"Shift";
  auto* command = commands_.FindCommand(ID_PAGE_DELETE);
  ASSERT_THAT(command, NotNull());

  EXPECT_CALL(main_window_, GetCurrentPage()).WillRepeatedly(ReturnRef(page));
  EXPECT_CALL(dialog_service_,
              RunMessageBox(_, _, MessageBoxMode::QuestionYesNoDefaultNo))
      .WillOnce([](std::u16string_view, std::u16string_view, MessageBoxMode) {
        return ReturnMessageBoxResultAsync(MessageBoxResult::Yes);
      });
  EXPECT_CALL(main_window_, ResolvePendingChanges()).WillOnce([] {
    return ReturnResolvedAsync(false);
  });
  // StrictMock: a DeleteCurrentPage() call here fails the test.

  command->execute_handler(command_context_);
  Drain(executor_);
}

// New and Duplicate open another page in this window, closing the current
// one's views: staged edits first, and a Cancel opens nothing.
TEST_F(PageCommandsTest, NewPageAsksAboutStagedEditsFirst) {
  auto* command = commands_.FindCommand(ID_PAGE_NEW);
  ASSERT_THAT(command, NotNull());
  const std::size_t page_count = profile_.pages.size();

  EXPECT_CALL(main_window_, ResolvePendingChanges()).WillOnce([] {
    return ReturnResolvedAsync(false);
  });
  command->execute_handler(command_context_);
  Drain(executor_);
  EXPECT_EQ(profile_.pages.size(), page_count);

  InSequence sequence;
  EXPECT_CALL(main_window_, ResolvePendingChanges());
  EXPECT_CALL(main_window_, SaveCurrentPage());
  EXPECT_CALL(main_window_, OpenPage(_));
  command->execute_handler(command_context_);
  Drain(executor_);
  EXPECT_EQ(profile_.pages.size(), page_count + 1);
}

TEST_F(PageCommandsTest, DuplicatePageAsksAboutStagedEditsFirst) {
  Page page;
  page.title = u"Shift";
  auto* command = commands_.FindCommand(ID_PAGE_DUPLICATE);
  ASSERT_THAT(command, NotNull());
  const std::size_t page_count = profile_.pages.size();
  EXPECT_CALL(main_window_, GetCurrentPage()).WillRepeatedly(ReturnRef(page));

  EXPECT_CALL(main_window_, ResolvePendingChanges()).WillOnce([] {
    return ReturnResolvedAsync(false);
  });
  command->execute_handler(command_context_);
  Drain(executor_);
  EXPECT_EQ(profile_.pages.size(), page_count);

  InSequence sequence;
  EXPECT_CALL(main_window_, ResolvePendingChanges());
  EXPECT_CALL(main_window_, SaveCurrentPage());
  EXPECT_CALL(main_window_, OpenPage(_));
  command->execute_handler(command_context_);
  Drain(executor_);
  EXPECT_EQ(profile_.pages.size(), page_count + 1);
}

// The destructive command comes last in the Page menu, behind a separator; it
// sat second, directly under New (backlog 935).
TEST_F(PageCommandsTest, DeleteIsLastInThePageMenuBehindASeparator) {
  std::vector<MenuContribution> items =
      ui_command_registry_.GetMenuContributions(MainMenuId::Page);
  std::ranges::sort(items, {}, &MenuContribution::order);

  ASSERT_FALSE(items.empty());
  EXPECT_EQ(items.back().command_id, static_cast<unsigned>(ID_PAGE_DELETE));
  EXPECT_TRUE(items.back().separator_before);
}

TEST_F(PageCommandsTest, RenamePageAcceptedUpdatesCurrentPageTitle) {
  Page page;
  page.title = u"Old title";

  auto* command = commands_.FindCommand(ID_PAGE_RENAME);
  ASSERT_THAT(command, NotNull());

  EXPECT_CALL(main_window_, GetCurrentPage()).WillOnce(ReturnRef(page));
  EXPECT_CALL(rename_prompt_runner_,
              Call(Ref(dialog_service_), std::u16string{u"Old title"}))
      .WillOnce([](DialogService&, std::u16string) {
        return ReturnTitleAsync(u"New title");
      });

  bool renamed = false;
  EXPECT_CALL(main_window_,
              SetCurrentPageTitle(std::u16string_view{u"New title"}))
      .WillOnce([&renamed](std::u16string_view) { renamed = true; });

  command->execute_handler(command_context_);
  Drain(executor_);

  EXPECT_TRUE(renamed);
}

TEST_F(PageCommandsTest, RenamePageRejectedDoesNotUpdateCurrentPageTitle) {
  Page page;
  page.title = u"Old title";

  auto* command = commands_.FindCommand(ID_PAGE_RENAME);
  ASSERT_THAT(command, NotNull());

  EXPECT_CALL(main_window_, GetCurrentPage()).WillOnce(ReturnRef(page));
  EXPECT_CALL(rename_prompt_runner_,
              Call(Ref(dialog_service_), std::u16string{u"Old title"}))
      .WillOnce(
          [](DialogService&, std::u16string) { return RejectTitleAsync(); });
  EXPECT_CALL(main_window_, SetCurrentPageTitle(_)).Times(0);

  command->execute_handler(command_context_);
  Drain(executor_);
}

// The window is deleted soon after it closes, so a prompt answered later must
// reach nothing of it.
TEST_F(PageCommandsTest, RenameAnsweredAfterTheWindowClosedDoesNothing) {
  class ClosableMainWindow : public StrictMock<MockMainWindow> {
   public:
    void Close() { InvalidateRefs(); }
  };
  ClosableMainWindow window;
  Page page;
  EXPECT_CALL(window, GetCurrentPage()).WillOnce(ReturnRef(page));
  EXPECT_CALL(rename_prompt_runner_, Call(_, _))
      .WillOnce([&window](DialogService&, std::u16string) {
        window.Close();
        return ReturnTitleAsync(u"New title");
      });
  // StrictMock: SetCurrentPageTitle() here fails the test.

  commands_.FindCommand(ID_PAGE_RENAME)
      ->execute_handler(GlobalCommandContext{window, dialog_service_});
  Drain(executor_);
}

class PageMenuModelTest : public Test {
 protected:
  AppEnvironment app_env_;
  TestExecutor executor_;
  Profile profile_;

  StrictMock<MockFunction<std::unique_ptr<MainWindow>(int window_id)>>
      main_window_factory_;
  StrictMock<MockFunction<void()>> quit_handler_;
  MainWindowManager main_window_manager_{{profile_,
                                          main_window_factory_.AsStdFunction(),
                                          quit_handler_.AsStdFunction()}};

  StrictMock<MockMainWindow> main_window_;
  StrictMock<MockDialogService> dialog_service_;
  Favourites favourites_;
  FileRegistry file_registry_;
  FileCache file_cache_{file_registry_};
  DummyViewManagerDelegate view_manager_delegate_;
  QMainWindow qt_main_window_;
  ViewManager view_manager_{qt_main_window_, view_manager_delegate_};
  CommandHandler command_handler_;
  scada::aui::SimpleMenuModel context_menu_{nullptr};
  BasicCommandRegistry<GlobalCommandContext> commands_;
  UiCommandRegistry ui_command_registry_;

  MainMenuContext menu_context_{.executor_ = executor_,
                                .main_window_manager_ = main_window_manager_,
                                .main_window_ = main_window_,
                                .favourites_ = favourites_,
                                .file_cache_ = file_cache_,
                                .admin_ = false,
                                .profile_ = profile_,
                                .view_manager_ = view_manager_,
                                .command_handler_ = command_handler_,
                                .dialog_service_ = dialog_service_,
                                .context_menu_model_ = context_menu_,
                                .commands_ = commands_,
                                .ui_command_registry_ = ui_command_registry_};
};

// The page list now goes through PageSwitcher, which names pages with
// Page::GetTitle(). A page with no explicit title used to render as a blank
// menu row because the model read the raw `title` field.
TEST_F(PageMenuModelTest, UntitledPageShowsItsSynthesizedTitle) {
  Page page_def;
  Page& page = profile_.AddPage(page_def);
  page.title.clear();
  page.AddWindow(WindowDefinition{std::string_view{"Graph"}});

  EXPECT_CALL(main_window_, GetCurrentPage()).WillRepeatedly(ReturnRef(page));

  PageMenuModel menu{menu_context_};
  menu.MenuWillShow();

  ASSERT_EQ(menu.GetItemCount(), 1);
  EXPECT_FALSE(menu.GetLabelAt(0).empty());
  EXPECT_EQ(menu.GetLabelAt(0), page.GetTitle());
}

TEST_F(PageMenuModelTest, RevertCurrentPageConfirmedOpensSavedPage) {
  Page page_def;
  page_def.title = u"Saved";
  Page& page = profile_.AddPage(page_def);

  EXPECT_CALL(main_window_, GetCurrentPage()).WillRepeatedly(ReturnRef(page));
  EXPECT_CALL(dialog_service_,
              RunMessageBox(/*message=*/_, /*title=*/_,
                            MessageBoxMode::QuestionYesNoDefaultNo))
      .WillOnce([](std::u16string_view, std::u16string_view, MessageBoxMode) {
        return ReturnMessageBoxResultAsync(MessageBoxResult::Yes);
      });
  EXPECT_CALL(main_window_, ResolvePendingChanges());
  EXPECT_CALL(main_window_, OpenPage(Ref(page)));

  PageMenuModel menu{menu_context_};
  menu.MenuWillShow();
  menu.ActivatedAt(0);
  Drain(executor_);
}

TEST_F(PageMenuModelTest, RevertCurrentPageCanceledDoesNotOpenPage) {
  Page page_def;
  page_def.title = u"Saved";
  Page& page = profile_.AddPage(page_def);

  EXPECT_CALL(main_window_, GetCurrentPage()).WillRepeatedly(ReturnRef(page));
  EXPECT_CALL(dialog_service_,
              RunMessageBox(/*message=*/_, /*title=*/_,
                            MessageBoxMode::QuestionYesNoDefaultNo))
      .WillOnce([](std::u16string_view, std::u16string_view, MessageBoxMode) {
        return ReturnMessageBoxResultAsync(MessageBoxResult::No);
      });

  PageMenuModel menu{menu_context_};
  menu.MenuWillShow();
  menu.ActivatedAt(0);
  Drain(executor_);
}
