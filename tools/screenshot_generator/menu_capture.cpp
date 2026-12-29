// Menu-popup captures (the `auto-menu` manifest tag).

#include "capture_writer.h"
#include "fixture_translation.h"
#include "publish_guard.h"
#include "screenshot_config.h"
#include "screenshot_fixture.h"
#include "screenshot_output.h"
#include "screenshot_wait.h"
#include "view_capture.h"
#include "widget_capture.h"

#include "app/client_application.h"
#include "aui/translation.h"
#include "base/client_paths.h"
#include "base/path_service.h"
#include "controller/window_info.h"
#include "main_window/main_window.h"
#include "main_window/main_window_manager.h"
#include "main_window/opened_view/opened_view.h"
#include "profile/profile.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QMainWindow>
#include <QMenu>
#include <QMenuBar>
#include <QPixmap>
#include <QString>
#include <QStringList>
#include <boost/json.hpp>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <span>
#include <string>
#include <vector>

namespace {

using scada::screenshot_generator::FindTreeWidget;
using scada::screenshot_generator::FixtureConfig;
using scada::screenshot_generator::FixtureText;
using scada::screenshot_generator::ScreenshotGenerator;
using scada::screenshot_generator::ShowMainWindowForMenuCapture;
using scada::screenshot_generator::WaitForAwaitable;
using scada::screenshot_generator::WaitForPendingNodeLoads;
using scada::screenshot_generator::WaitUntil;

}  // namespace

// Menu-popup captures (the `auto-menu` manifest tag).
//
// A `QMenu` renders offscreen without ever being popped up, so these grab the
// menu widget directly rather than driving a click. What they cannot skip is
// populating it: the client's menu bar is model-driven and `BuildMenu` refills
// each menu from its `MenuModel` on every `aboutToShow`, so a menu that has
// never been shown is empty and would still save a plausible-looking image.
// Emitting the signal is exactly what a real click does.
//
// These carry no `screenshot_data.json` spec — they drive the live widget tree
// rather than a fixture view — so `check_screenshots.py` has no dimensions to
// verify for them, and the content assertions below are the whole regression
// net. See "auto-menu — a menu popup" in docs/ops/client-screenshots.md.
namespace {

// Finds the menu-bar menu titled `Translate(english_title)` and populates it.
// Looks the title up through `Translate` rather than by its Russian text: the
// titles have been renamed since the manual's originals were captured (the
// menus the docs call «Далее» and «Схема» now read «Дополнительно» and
// «Мнемосхема»), and the English source string is the stable key.
QMenu* PopulateMenuBarMenu(QMainWindow* qmain, const char* english_title) {
  QMenuBar* menu_bar = qmain->menuBar();
  if (!menu_bar) {
    ADD_FAILURE() << "the main window has no menu bar";
    return nullptr;
  }
  const auto title = QString::fromStdU16String(Translate(english_title));
  QMenu* menu = nullptr;
  for (QAction* action : menu_bar->actions()) {
    if (action->menu() && action->text() == title)
      menu = action->menu();
  }
  if (!menu) {
    ADD_FAILURE() << "no " << english_title << " menu in the menu bar";
    return nullptr;
  }
  emit menu->aboutToShow();
  for (int i = 0; i < 10; ++i)
    QApplication::processEvents();
  return menu;
}

// Counts the menu's real rows — separators are `QAction`s too, and a menu of
// nothing but separators would otherwise read as populated.
int CountMenuRows(const QMenu& menu) {
  int rows = 0;
  for (const QAction* action : menu.actions()) {
    if (!action->isSeparator())
      ++rows;
  }
  return rows;
}

// Lays the populated menu out at its natural size and writes it to
// `OutputPathFor(filename)`.
void SaveMenuCapture(QMenu* menu,
                     const char* filename,
                     const CapturePublishGuard& publish_guard) {
  menu->ensurePolished();
  menu->adjustSize();
  for (int i = 0; i < 10; ++i)
    QApplication::processEvents();

  const auto output_dir = GetOutputDir();
  std::filesystem::create_directories(output_dir);

  if (!publish_guard.ShouldPublish())
    return;

  const QPixmap pixmap = GrabWhenSettled(menu);
  ASSERT_FALSE(pixmap.isNull()) << filename << " grabbed an empty pixmap";
  ASSERT_TRUE(WriteCapture(pixmap.toImage(), OutputPathFor(filename)))
      << "could not write " << filename;
}

}  // namespace

// The More menu, whose subject in the manual is the "Export Configuration..."
// and "Import Configuration..." rows it ends with (dev/excel.md, which keeps
// its old name and permalink; menu-excel.png likewise). The rows above it are
// the checkable view toggles, so the capture guards both: the export row must
// be present — it is `admin_only`, so a non-administrator fixture silently
// drops it — and the toggles above it must still be checkable.
TEST_F(ScreenshotGenerator, CaptureMoreMenu) {
  constexpr const char* kFilename = "menu-excel.png";
  if (!ShouldCaptureScreenshot(kFilename))
    GTEST_SKIP() << kFilename << " not requested";

  MainWindow::SetHideForTesting(false);

  // The manual shows this menu open over the object tree, and the view-scoped
  // rows resolve against whatever view is active, so boot the same page.
  {
    Profile profile;
    Page page;
    page.AddWindow(WindowDefinition{"Struct"});
    profile.AddPage(page);
    scada::screenshot_generator::SaveSeedProfile(profile);
  }

  WaitForAwaitable(executor_, app_.Start());
  ASSERT_TRUE(WaitForPendingNodeLoads(executor_, app_.node_service()));
  CapturePublishGuard publish_guard{kFilename};

  QMainWindow* qmain = ShowMainWindowForMenuCapture(app_);
  ASSERT_NE(qmain, nullptr);

  // The menu's pane rows are checked by whether each pane is open, and the
  // Events pane opens by itself once the fixture's unacknowledged events
  // reach the client (`MainWindowModule::OnEvents`, with `event_auto_show`
  // on by default). That arrival raced the grab: an isolated run grabbed
  // first and showed «События» unchecked, while a full gallery pass, slower
  // to reach this point, sometimes did not — so menu-excel.png changed
  // between two runs of one binary. Wait for the state an operator
  // actually sees after sign-in.
  MainWindow& main_window = app_.main_window_manager().main_windows().front();
  ASSERT_TRUE(WaitUntil([&] {
    return main_window.FindViewByType(GetWindowInfo(ID_EVENT_VIEW).name) !=
           nullptr;
  })) << "the Events pane never opened for the fixture's unacknowledged "
         "events";

  QMenu* menu = PopulateMenuBarMenu(qmain, "More");
  ASSERT_NE(menu, nullptr);
  EXPECT_GT(CountMenuRows(*menu), 1) << "the More menu rendered empty";

  const auto export_title =
      QString::fromStdU16String(Translate("Export Configuration..."));
  int checkable_rows = 0;
  bool has_export_row = false;
  for (const QAction* action : menu->actions()) {
    if (action->isSeparator())
      continue;
    if (action->text() == export_title)
      has_export_row = true;
    if (action->isCheckable())
      ++checkable_rows;
  }
  EXPECT_TRUE(has_export_row)
      << "the More menu has no " << export_title.toStdString()
      << " row - it is admin_only, so this capture is running without the "
         "administrator identity the manual's image depicts";
  EXPECT_GT(checkable_rows, 0) << "no checkable view rows above the export row";

  SaveMenuCapture(menu, kFilename, publish_guard);
}

// The menu bar's «Мнемосхема» menu (Display), which lists the schematic files
// on the server (dev/displays.md: a schematic with no title is listed under its
// file name without the extension). The manual's original was captured when
// the menu was called «Схема».
//
// The rows come from the client's file cache (FileCache), which lists the
// .sde/.xsde files in the public folder — not the server's file store: the
// synchronizer that would mirror one into the other is commented out in
// FileSystemComponent. So this capture writes empty schematic files into the
// fixture's public folder, plus a file-cache.json naming them in menu order
// (a bare directory listing has no defined order, which would make the image
// change between runs). None has been opened, so each is listed by its file
// name without the extension, as the manual says a new schematic is.
//
// `ModusModule` registers the file type and the menu's window type, so the
// generator must install it (`ScreenshotModuleSelection`); without it the menu
// rendered completely empty. The guard is the row set itself — every
// schematic, by name, and no <No displays> placeholder.
namespace {

// Writes an empty .xsde file per stem into the public folder, and a
// file-cache.json listing them in that order.
void WriteSchematicFiles(std::span<const std::u16string> stems) {
  std::filesystem::path public_dir;
  ASSERT_TRUE(scada::base::PathService::Get(::client::DIR_PUBLIC, &public_dir));
  std::filesystem::create_directories(public_dir);
  boost::json::array cache;
  for (const std::u16string& stem : stems) {
    const std::filesystem::path file = std::filesystem::path{stem + u".xsde"};
    std::ofstream{public_dir / file};
    cache.push_back(boost::json::object{
        {"type", "Modus"},
        {"path", reinterpret_cast<const char*>(file.u8string().c_str())}});
  }
  std::ofstream{public_dir / "file-cache.json"}
      << boost::json::serialize(cache);
}

}  // namespace

TEST_F(ScreenshotGenerator, CaptureDisplayMenu) {
  constexpr const char* kFilename = "menu-scheme.png";
  if (!ShouldCaptureScreenshot(kFilename))
    GTEST_SKIP() << kFilename << " not requested";

  static constexpr const char16_t* kSchematics[] = {
      u"Схема ТП-ОС",
      u"Телемеханика ТП-ОС",
      u"Схема РП",
      u"Телемеханика РП",
      u"Схема ТП-2Н",
      u"Телемеханика ТП-2Н",
      u"Схема ТП-МС",
      u"Телемеханика ТП-МС",
      u"Сетевые настройки АСДУЭ",
      u"Схема передачи данных АСДУЭ"};
  std::vector<std::u16string> schematics;
  for (const char16_t* stem : kSchematics)
    schematics.push_back(FixtureText(stem));
  WriteSchematicFiles(schematics);

  MainWindow::SetHideForTesting(false);

  {
    Profile profile;
    Page page;
    page.AddWindow(WindowDefinition{"Struct"});
    profile.AddPage(page);
    scada::screenshot_generator::SaveSeedProfile(profile);
  }

  WaitForAwaitable(executor_, app_.Start());
  ASSERT_TRUE(WaitForPendingNodeLoads(executor_, app_.node_service()));
  CapturePublishGuard publish_guard{kFilename};

  QMainWindow* qmain = ShowMainWindowForMenuCapture(app_);
  ASSERT_NE(qmain, nullptr);

  QMenu* menu = PopulateMenuBarMenu(qmain, "Display");
  ASSERT_NE(menu, nullptr);
  QStringList rows;
  for (const QAction* action : menu->actions()) {
    if (!action->isSeparator())
      rows.push_back(action->text());
  }
  QStringList expected_rows;
  for (const std::u16string& stem : schematics)
    expected_rows.push_back(QString::fromStdU16String(stem));

  for (const QString& row : expected_rows) {
    EXPECT_TRUE(rows.contains(row))
        << "the Display menu has no " << row.toStdString() << " row";
  }
  EXPECT_FALSE(
      rows.contains(QString::fromStdU16String(Translate("<No displays>"))))
      << "the Display menu shows its empty placeholder";

  SaveMenuCapture(menu, kFilename, publish_guard);
}

// The generator installs the shipping client's module set
// (`ScreenshotModuleSelection`), not a list of its own. A module the generator
// leaves out contributes no commands, so every menu that would list them
// renders short and nothing fails; that is what the hand-kept list it replaced
// did to every menu capture in turn (backlog 144). The Help menu is the
// witness: its rows come from `RegisterAboutCommands`, which the hand-kept
// list never called, so under it this menu held none of them. No capture
// photographs the Help menu, which is why this is asserted rather than seen.
TEST_F(ScreenshotGenerator, HelpMenuCarriesTheShippingClientsRows) {
  MainWindow::SetHideForTesting(false);

  {
    Profile profile;
    Page page;
    page.AddWindow(WindowDefinition{"Struct"});
    profile.AddPage(page);
    scada::screenshot_generator::SaveSeedProfile(profile);
  }

  WaitForAwaitable(executor_, app_.Start());
  ASSERT_TRUE(WaitForPendingNodeLoads(executor_, app_.node_service()));

  QMainWindow* qmain = ShowMainWindowForMenuCapture(app_);
  ASSERT_NE(qmain, nullptr);

  QMenu* menu = PopulateMenuBarMenu(qmain, "Help");
  ASSERT_NE(menu, nullptr);

  const auto about_title = QString::fromStdU16String(Translate("About..."));
  bool has_about_row = false;
  for (const QAction* action : menu->actions()) {
    if (!action->isSeparator() && action->text() == about_title)
      has_about_row = true;
  }
  EXPECT_TRUE(has_about_row)
      << "the Help menu has no " << about_title.toStdString()
      << " row - the generator is not installing the shipping client's "
         "modules, so menu captures render fewer rows than an operator sees";

  MainWindow::SetHideForTesting(true);
}

// The Summary view's Function submenu: the eight aggregate functions, one of
// them checked. It is the menu bar's Item menu, which `ContextMenuModel`
// builds from the active view's commands and which folds the categories it
// does not expand behind a submenu carrying the category's title
// (`CanExpandCommandCategory`). Until backlog 697 removed the command toolbar
// in 2026-10 this captured that toolbar's Function button instead; the rows
// are the same commands either way.
//
// Which function is checked comes from the fixture's Summ window, which sets
// no `AggregateType` and so takes the model's default. The manual's original
// shows Minimum; rather than pin a value the fixture does not state, this
// asserts the invariant that matters — the eight rows are all there and
// exactly one of them is checked.
TEST_F(ScreenshotGenerator, CaptureSummaryFunctionMenu) {
  constexpr const char* kFilename = "menu-summary.png";
  if (!ShouldCaptureScreenshot(kFilename))
    GTEST_SKIP() << kFilename << " not requested";

  MainWindow::SetHideForTesting(false);

  // The Function button's rows are the Summary view's own commands, so the
  // menu only resolves its checked state with a Summary view active.
  {
    Profile profile;
    Page page;
    page.AddWindow(WindowDefinition{"Summ"});
    profile.AddPage(page);
    scada::screenshot_generator::SaveSeedProfile(profile);
  }

  WaitForAwaitable(executor_, app_.Start());
  ASSERT_TRUE(WaitForPendingNodeLoads(executor_, app_.node_service()));

  QMainWindow* qmain = ShowMainWindowForMenuCapture(app_);
  ASSERT_NE(qmain, nullptr);

  // Activate the Summary view explicitly. The Item menu resolves every row
  // through the *active* view — and a window shown offscreen never receives
  // the focus that would make one active, so without this the Item menu
  // carries none of the Summary view's commands.
  auto& main_window = app_.main_window_manager().main_windows().front();
  OpenedView* summary_view = nullptr;
  for (OpenedView* view : main_window.opened_views()) {
    if (view->window_info().name == std::string_view{"Summ"})
      summary_view = view;
  }
  ASSERT_NE(summary_view, nullptr) << "the Summary view did not open";
  main_window.ActivateView(*summary_view);
  for (int i = 0; i < 10; ++i)
    QApplication::processEvents();

  QMenu* item_menu = PopulateMenuBarMenu(qmain, "Item");
  ASSERT_NE(item_menu, nullptr);

  const auto function_title = QString::fromStdU16String(Translate("Function"));
  QMenu* menu = nullptr;
  for (QAction* action : item_menu->actions()) {
    if (action->text() == function_title && action->menu())
      menu = action->menu();
  }
  ASSERT_NE(menu, nullptr)
      << "no " << function_title.toStdString()
      << " submenu in the Item menu - the aggregate commands are no longer "
         "grouped behind one";

  emit menu->aboutToShow();
  for (int i = 0; i < 10; ++i)
    QApplication::processEvents();

  CapturePublishGuard publish_guard{kFilename};

  // Nine functions: First, Last, Count, Minimum, Maximum, Average, Time
  // Average, Time Integral (see RegisterSummaryCommandActions; the time pair
  // since backlog 870) and Consumption, which the Summary derives from Last
  // (2026-11-24). A row that stopped being
  // checkable, or a menu that resolved no checked row, would still render.
  int visible_rows = 0;
  int checkable_rows = 0;
  int checked_rows = 0;
  for (const QAction* action : menu->actions()) {
    if (action->isSeparator())
      continue;
    if (action->isVisible())
      ++visible_rows;
    if (action->isCheckable())
      ++checkable_rows;
    if (action->isChecked())
      ++checked_rows;
  }
  EXPECT_EQ(CountMenuRows(*menu), 9) << "expected the nine function rows";
  EXPECT_EQ(visible_rows, 9)
      << "an aggregate row resolved no command handler and was hidden";
  EXPECT_EQ(checkable_rows, 9) << "an aggregate row stopped being checkable";
  EXPECT_EQ(checked_rows, 1)
      << "expected exactly one aggregate function to read as selected";

  SaveMenuCapture(menu, kFilename, publish_guard);
}
