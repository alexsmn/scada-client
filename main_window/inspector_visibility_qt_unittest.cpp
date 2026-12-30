#include "main_window/inspector_visibility_qt.h"

#include "aui/test/app_environment.h"
#include "profile/profile.h"

#include <QAction>
#include <QDockWidget>
#include <QEventLoop>
#include <QMainWindow>
#include <QTimer>

#include <gtest/gtest.h>

#include <optional>

namespace {

// The Inspector's card, whose minimum width follows what it shows. Like the
// real one, whose content is in a scroll area, it does not announce the change.
class Card final : public QWidget {
 public:
  void SetNeededWidth(int width) { needed_width_ = width; }

  QSize sizeHint() const override { return {needed_width_, 100}; }
  QSize minimumSizeHint() const override { return {needed_width_, 100}; }

 private:
  int needed_width_ = 100;
};

class InspectorVisibilityTest : public ::testing::Test {
 protected:
  void SetUp() override {
    window_.emplace();
    window_->setCentralWidget(new QWidget);
    dock_ = new QDockWidget{&*window_};
    dock_->setObjectName(QStringLiteral("InspectorDock"));
    dock_->setWidget(new QWidget);
    window_->addDockWidget(Qt::RightDockWidgetArea, dock_);
    visibility_.emplace(*dock_, profile_,
                        [this]() -> MainWindowDef& { return window_def_; });
    window_->resize(1200, 700);
    window_->show();
  }

  void TearDown() override { visibility_.reset(); }

  // Gives the answer and lets its delay run out.
  void SettleSubject(bool has_subject) {
    visibility_->SetSubject(has_subject);
    const auto* timer = visibility_->findChild<QTimer*>();
    ASSERT_NE(timer, nullptr);
    if (!timer->isActive())
      return;
    QEventLoop loop;
    QObject::connect(timer, &QTimer::timeout, &loop, &QEventLoop::quit);
    loop.exec();
  }

  // What the dock's own close button does.
  void CloseByHand() {
    dock_->close();
    QCoreApplication::sendPostedEvents();
  }

  // Per-test QApplication; see ActivityBarTest for why it is never static.
  AppEnvironment app_env_;
  Profile profile_;
  MainWindowDef window_def_;
  std::optional<QMainWindow> window_;
  QDockWidget* dock_ = nullptr;
  std::optional<InspectorVisibility> visibility_;
};

TEST_F(InspectorVisibilityTest, TheDockIsThereOnlyWhileSomethingIsSelected) {
  EXPECT_FALSE(visibility_->IsVisible());

  SettleSubject(true);
  EXPECT_TRUE(visibility_->IsVisible());

  SettleSubject(false);
  EXPECT_FALSE(visibility_->IsVisible());
}

// The dock takes its width off the workspace, so it may not come up between
// the two clicks of a double-click.
TEST_F(InspectorVisibilityTest, TheDockWaitsOutADoubleClick) {
  visibility_->SetSubject(true);
  EXPECT_FALSE(visibility_->IsVisible());
}

TEST_F(InspectorVisibilityTest, MovingBetweenTwoSelectionsDoesNotBlinkTheDock) {
  SettleSubject(true);
  visibility_->SetSubject(false);
  EXPECT_TRUE(visibility_->IsVisible());
  visibility_->SetSubject(true);
  EXPECT_FALSE(visibility_->findChild<QTimer*>()->isActive());
  EXPECT_TRUE(visibility_->IsVisible());
}

TEST_F(InspectorVisibilityTest, TheSettingKeepsTheDockWithNothingSelected) {
  profile_.inspector_always = true;
  visibility_->Update();
  EXPECT_TRUE(visibility_->IsVisible());

  profile_.inspector_always = false;
  visibility_->Update();
  EXPECT_FALSE(visibility_->IsVisible());
}

TEST_F(InspectorVisibilityTest, ADockClosedByHandStaysClosed) {
  SettleSubject(true);
  CloseByHand();
  EXPECT_FALSE(window_def_.inspector);

  SettleSubject(false);
  SettleSubject(true);
  EXPECT_FALSE(visibility_->IsVisible());

  visibility_->SetVisible(true);
  EXPECT_TRUE(visibility_->IsVisible());
  EXPECT_TRUE(window_def_.inspector);

  // Back under the selection's rule, not pinned by the command.
  SettleSubject(false);
  EXPECT_FALSE(visibility_->IsVisible());
}

TEST_F(InspectorVisibilityTest, ClosingWinsOverTheSetting) {
  profile_.inspector_always = true;
  visibility_->Update();
  CloseByHand();
  visibility_->Update();
  EXPECT_FALSE(visibility_->IsVisible());
}

TEST_F(InspectorVisibilityTest, TheCommandShowsTheDockWithNothingSelected) {
  visibility_->SetVisible(true);
  EXPECT_TRUE(visibility_->IsVisible());

  // Putting it away again is no wish to have none at the next selection.
  CloseByHand();
  EXPECT_FALSE(visibility_->IsVisible());
  EXPECT_TRUE(window_def_.inspector);
  SettleSubject(true);
  EXPECT_TRUE(visibility_->IsVisible());
}

TEST_F(InspectorVisibilityTest, TheWindowMenuShowsAndHidesTheDock) {
  dock_->toggleViewAction()->trigger();
  QCoreApplication::sendPostedEvents();
  EXPECT_TRUE(visibility_->IsVisible());

  SettleSubject(true);
  dock_->toggleViewAction()->trigger();
  QCoreApplication::sendPostedEvents();
  EXPECT_FALSE(visibility_->IsVisible());
  EXPECT_FALSE(window_def_.inspector);
}

// A page is saved with the dock as it was at that moment.
TEST_F(InspectorVisibilityTest, ARestoredPageDoesNotDecideForTheSelection) {
  SettleSubject(true);
  const QByteArray with_dock = window_->saveState();
  SettleSubject(false);
  const QByteArray without_dock = window_->saveState();

  ASSERT_TRUE(window_->restoreState(with_dock));
  visibility_->Update();
  EXPECT_FALSE(visibility_->IsVisible());

  SettleSubject(true);
  ASSERT_TRUE(window_->restoreState(without_dock));
  visibility_->Update();
  EXPECT_TRUE(visibility_->IsVisible());
}

TEST_F(InspectorVisibilityTest, TheDockComesBackAsWideAsItWas) {
  SettleSubject(true);
  window_->resizeDocks({dock_}, {340}, Qt::Horizontal);
  QCoreApplication::processEvents();
  ASSERT_EQ(dock_->width(), 340);

  SettleSubject(false);
  SettleSubject(true);
  QCoreApplication::processEvents();
  EXPECT_EQ(dock_->width(), 340);
}

TEST_F(InspectorVisibilityTest, TheDockMakesRoomForACardFilledWhileItWasAway) {
  auto* card = new Card;
  dock_->setWidget(card);
  SettleSubject(true);
  QCoreApplication::processEvents();
  SettleSubject(false);

  card->SetNeededWidth(450);
  SettleSubject(true);
  QCoreApplication::processEvents();
  EXPECT_GE(card->width(), 450);
  EXPECT_LE(dock_->geometry().right(), window_->width() - 1);
}

// Quitting closes every window, a floating dock among them.
TEST_F(InspectorVisibilityTest, QuittingIsNotClosingByHand) {
  SettleSubject(true);
  dock_->setFloating(true);
  dock_->close();
  window_->close();
  QCoreApplication::sendPostedEvents();
  EXPECT_TRUE(window_def_.inspector);
}

}  // namespace
