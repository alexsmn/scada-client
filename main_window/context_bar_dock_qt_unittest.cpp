#include "main_window/context_bar_dock_qt.h"

#include "aui/test/app_environment.h"
#include "main_window/context_bar_qt.h"

#include <QApplication>
#include <QByteArray>
#include <QMainWindow>
#include <QMenu>
#include <QToolBar>

#include <gtest/gtest.h>

#include <memory>

namespace {

// A window with the shell's regions: the rail, a sidebar on the left, a pane on
// the right, a workspace, and the bar over the last two.
class ContextBarDockTest : public ::testing::Test {
 protected:
  void SetUp() override {
    window_.setCentralWidget(new QWidget);
    rail_ = new QToolBar{&window_};
    rail_->setObjectName(QStringLiteral("Rail"));
    rail_->addAction(QStringLiteral("Objects"));
    window_.addToolBar(Qt::LeftToolBarArea, rail_);
    sidebar_ = AddDock(QStringLiteral("Sidebar"), Qt::LeftDockWidgetArea);
    inspector_ = AddDock(QStringLiteral("Inspector"), Qt::RightDockWidgetArea);
    bar_ = new ContextBar{[this] { return counts_; }, [](const QString&) {},
                          &window_};
    dock_ = new ContextBarDock{*bar_, window_};
    window_.resize(1600, 800);
    window_.show();
    Settle();
  }

  QDockWidget* AddDock(const QString& name, Qt::DockWidgetArea area) {
    auto* dock = new QDockWidget{name, &window_};
    dock->setObjectName(name);
    dock->setWidget(new QWidget);
    window_.addDockWidget(area, dock);
    return dock;
  }

  // Runs the layout passes and the placement each one asks for.
  void Settle() {
    for (int i = 0; i < 5; ++i) {
      QApplication::sendPostedEvents();
      QApplication::processEvents();
    }
  }

  QRect BarRect() const {
    return {bar_->mapTo(&window_, QPoint{0, 0}), bar_->size()};
  }

  void ExpectBarBesideSidebar() const {
    EXPECT_EQ(rail_->geometry().top(), 0);
    EXPECT_EQ(sidebar_->geometry().top(), 0);
    EXPECT_EQ(BarRect().top(), 0);
    EXPECT_GT(BarRect().left(), sidebar_->geometry().right());
    // The right-hand side is as it was: the bar runs over the Inspector.
    EXPECT_EQ(BarRect().right(), window_.width() - 1);
    EXPECT_GT(inspector_->geometry().top(), BarRect().bottom());
    EXPECT_GT(window_.centralWidget()->geometry().top(), BarRect().bottom());
  }

  // Per-test QApplication; see ActivityBarTest for why it is never static.
  AppEnvironment app_env_;
  events::SeverityTileCounts counts_;
  QMainWindow window_;
  QToolBar* rail_ = nullptr;
  QDockWidget* sidebar_ = nullptr;
  QDockWidget* inspector_ = nullptr;
  ContextBar* bar_ = nullptr;
  ContextBarDock* dock_ = nullptr;
};

TEST_F(ContextBarDockTest, TheRailAndTheSidebarRunToTheTopBesideTheBar) {
  ExpectBarBesideSidebar();
  // As high as the bar needs, and no more.
  EXPECT_EQ(BarRect().height(), bar_->sizeHint().height());
}

TEST_F(ContextBarDockTest, TheBarStartsAtTheRailWhenTheSidebarIsClosed) {
  sidebar_->hide();
  Settle();

  EXPECT_EQ(rail_->geometry().top(), 0);
  EXPECT_EQ(BarRect().left(), rail_->geometry().right() + 1);
}

// Alarm state may never run off the bar's end, so a window without room for it
// beside the sidebar gives the bar the sidebar's width as well.
TEST_F(ContextBarDockTest, TheBarSpansTheSidebarWhileThereIsNoRoomBesideIt) {
  counts_ = {.critical = 3,
             .warning = 12,
             .unacknowledged = 15,
             .unacknowledged_critical = 3};
  bar_->RefreshAlarmState();
  Settle();
  const auto* alarms =
      bar_->findChild<QWidget*>(QStringLiteral("contextBarRightSlot"));
  ASSERT_NE(alarms, nullptr);
  const auto expect_alarm_state_whole = [&] {
    EXPECT_TRUE(alarms->isVisible());
    EXPECT_GE(alarms->width(), alarms->sizeHint().width());
    EXPECT_LE(alarms->geometry().right(), bar_->width());
  };

  // Just enough room.
  const int sidebar_right = window_.centralWidget()->geometry().left();
  window_.resize(sidebar_right + bar_->RequiredWidth(), 800);
  Settle();
  ExpectBarBesideSidebar();
  expect_alarm_state_whole();

  // And 20 pixels too little.
  window_.resize(window_.width() - 20, 800);
  Settle();
  expect_alarm_state_whole();

  EXPECT_LT(BarRect().left(), sidebar_right);
  EXPECT_GT(sidebar_->geometry().top(), BarRect().bottom());
  EXPECT_EQ(rail_->geometry().top(), 0);

  window_.resize(1600, 800);
  Settle();
  ExpectBarBesideSidebar();
}

// A page saved by an older client holds the bar as a toolbar of the window, and
// the left corner as the top area's.
TEST_F(ContextBarDockTest, AStateSavedWithTheBarAsAToolbarKeepsTheBarInPlace) {
  QByteArray saved;
  {
    QMainWindow old;
    old.setCentralWidget(new QWidget);
    auto* old_bar = new QToolBar{&old};
    old_bar->setObjectName(QStringLiteral("ContextBar"));
    old.addToolBar(Qt::TopToolBarArea, old_bar);
    auto* old_rail = new QToolBar{&old};
    old_rail->setObjectName(QStringLiteral("Rail"));
    old.addToolBar(Qt::LeftToolBarArea, old_rail);
    auto* old_sidebar = new QDockWidget{&old};
    old_sidebar->setObjectName(QStringLiteral("Sidebar"));
    old.addDockWidget(Qt::LeftDockWidgetArea, old_sidebar);
    auto* old_inspector = new QDockWidget{&old};
    old_inspector->setObjectName(QStringLiteral("Inspector"));
    old.addDockWidget(Qt::RightDockWidgetArea, old_inspector);
    old.resize(1600, 800);
    old.show();
    Settle();
    saved = old.saveState();
  }

  ASSERT_TRUE(window_.restoreState(saved));
  dock_->UpdatePlacement();
  Settle();

  ExpectBarBesideSidebar();
}

TEST_F(ContextBarDockTest, APaneDroppedBesideTheBarGoesUnderIt) {
  QDockWidget* pane = AddDock(QStringLiteral("Pane"), Qt::TopDockWidgetArea);
  Settle();

  ExpectBarBesideSidebar();
  EXPECT_FALSE(pane->isHidden());
  EXPECT_GT(pane->geometry().top(), BarRect().bottom());
  EXPECT_EQ(pane->geometry().right(), window_.width() - 1);
}

TEST_F(ContextBarDockTest, APaneDroppedOntoTheBarGoesUnderIt) {
  QDockWidget* pane = AddDock(QStringLiteral("Pane"), Qt::BottomDockWidgetArea);
  window_.tabifyDockWidget(dock_, pane);
  Settle();

  ExpectBarBesideSidebar();
  EXPECT_FALSE(pane->isHidden());
  EXPECT_GT(pane->geometry().top(), BarRect().bottom());
}

// The panes under the bar stay as the operator arranged them.
TEST_F(ContextBarDockTest, PanesTabbedUnderTheBarStayTabbed) {
  QDockWidget* first = AddDock(QStringLiteral("First"), Qt::TopDockWidgetArea);
  Settle();
  QDockWidget* second =
      AddDock(QStringLiteral("Second"), Qt::TopDockWidgetArea);
  Settle();
  window_.tabifyDockWidget(first, second);
  Settle();
  window_.resize(1500, 800);
  Settle();

  ExpectBarBesideSidebar();
  EXPECT_EQ(window_.tabifiedDockWidgets(first), QList<QDockWidget*>{second});
}

// The client restores its page before it shows the window.
TEST_F(ContextBarDockTest, PanesRestoredBeforeTheWindowIsShownKeepTheirPlaces) {
  QDockWidget* first = AddDock(QStringLiteral("First"), Qt::TopDockWidgetArea);
  Settle();
  QDockWidget* second =
      AddDock(QStringLiteral("Second"), Qt::TopDockWidgetArea);
  Settle();
  window_.splitDockWidget(first, second, Qt::Horizontal);
  window_.resizeDocks({first}, {250}, Qt::Vertical);
  Settle();
  const QRect first_rect = first->geometry();
  const QRect second_rect = second->geometry();
  ASSERT_EQ(first_rect.top(), second_rect.top());
  const QByteArray saved = window_.saveState();

  window_.hide();
  window_.removeDockWidget(first);
  window_.removeDockWidget(second);
  first->setGeometry(0, 0, 100, 30);
  second->setGeometry(0, 0, 100, 30);
  ASSERT_TRUE(window_.restoreState(saved));
  dock_->UpdatePlacement();
  window_.show();
  Settle();

  ExpectBarBesideSidebar();
  EXPECT_EQ(first->geometry(), first_rect);
  EXPECT_EQ(second->geometry(), second_rect);
}

// A tab behind another keeps the place it had when it was last in front.
TEST_F(ContextBarDockTest, AHiddenTabOfTheSidebarDoesNotCountAsItsWidth) {
  QDockWidget* behind =
      AddDock(QStringLiteral("Behind"), Qt::LeftDockWidgetArea);
  window_.tabifyDockWidget(behind, sidebar_);
  behind->raise();
  window_.resizeDocks({behind}, {1000}, Qt::Horizontal);
  Settle();
  sidebar_->raise();
  Settle();
  window_.resizeDocks({sidebar_}, {300}, Qt::Horizontal);
  Settle();

  ExpectBarBesideSidebar();
}

TEST_F(ContextBarDockTest, AnAlarmThatNeedsTheRoomMakesTheBarSpanTheSidebar) {
  window_.resize(
      window_.centralWidget()->geometry().left() + bar_->RequiredWidth(), 800);
  Settle();
  ExpectBarBesideSidebar();

  counts_ = {.critical = 3,
             .warning = 12,
             .unacknowledged = 15,
             .unacknowledged_critical = 3};
  bar_->RefreshAlarmState();
  Settle();

  EXPECT_LT(BarRect().left(), sidebar_->geometry().right());
}

// The window's own menu shows and hides toolbars and panes; the bar is neither.
TEST_F(ContextBarDockTest, TheWindowMenuDoesNotOfferToHideTheBar) {
  std::unique_ptr<QMenu> menu{window_.createPopupMenu()};
  ASSERT_NE(menu, nullptr);
  int offered = 0;
  for (const QAction* action : menu->actions())
    offered += action->isVisible() && !action->isSeparator();
  EXPECT_EQ(offered, 3);  // the rail, the sidebar and the Inspector
}

}  // namespace
