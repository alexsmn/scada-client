#include "display_frame/qt/display_frame.h"

#include "aui/test/app_environment.h"
#include "scada/session_service_mock.h"

#include <boost/signals2/signal.hpp>
#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <QLabel>
#include <QScrollArea>
#include <QString>
#include <QStringList>
#include <QTableWidget>
#include <QWidget>

#include <string>
#include <utility>

namespace {

class DisplayFrameStripsTest : public ::testing::Test {
 protected:
  // Qt requires a QApplication before any QWidget; destroyed with the fixture.
  AppEnvironment app_env_;
};

// The frame draws the drawing and its toolbar only: the bay strips under it
// (Measurements, Recent events) moved to the Inspector and the Events pane on
// 2026-11-28 (docs/client/ux/view-detail-consolidation.md, slice 3).
TEST_F(DisplayFrameStripsTest, TheFrameCarriesNoBayStrips) {
  DisplayFrame frame(/*diagram=*/nullptr, QStringLiteral("Bay 1"),
                     DisplayFrameContext{});
  EXPECT_EQ(frame.findChild<QTableWidget*>(), nullptr);
}

// The equipment-state legend the mockup asks for: four entries, present
// whether or not the frame has live-data sources, because it explains the
// diagram rather than the bay strips — for a renderer that colours by them.
TEST_F(DisplayFrameStripsTest, LegendCarriesTheFourEquipmentStates) {
  DisplayFrame frame(/*diagram=*/nullptr, QStringLiteral("Bay 1"),
                     DisplayFrameContext{.single_line_palette = true});

  auto* legend = frame.findChild<QWidget*>(QStringLiteral("displayLegend"));
  ASSERT_NE(legend, nullptr);
  EXPECT_FALSE(legend->isHidden());
  // Under the drawing, never over it (UX audit 2026-11-25, item 5.5).
  auto* scroll = frame.findChild<QScrollArea*>();
  ASSERT_NE(scroll, nullptr);
  EXPECT_FALSE(scroll->isAncestorOf(legend));

  // Each entry is a swatch label plus a text label; only the text labels carry
  // any, so collecting the non-empty ones counts the entries.
  QStringList captions;
  for (QLabel* label : legend->findChildren<QLabel*>()) {
    if (!label->text().isEmpty())
      captions << label->text();
  }
  EXPECT_EQ(captions.size(), 4);
}

// A drawing that keeps its authored colours — a Modus mimic's coloured phases
// — is not described by the single-line key, so the key is not shown.
TEST_F(DisplayFrameStripsTest, NoLegendForADrawingInItsOwnColours) {
  DisplayFrame frame(/*diagram=*/nullptr, QStringLiteral("Bay 1"),
                     DisplayFrameContext{});
  auto* legend = frame.findChild<QWidget*>(QStringLiteral("displayLegend"));
  ASSERT_NE(legend, nullptr);
  EXPECT_TRUE(legend->isHidden());
}

}  // namespace

// The Live pill follows the session. It was a fixed label that stayed green
// while the client was disconnected (backlog 911).
TEST_F(DisplayFrameStripsTest, LivePillReadsOfflineWhileDisconnected) {
  testing::NiceMock<scada::MockSessionService> session;
  ON_CALL(session, IsConnected(testing::_))
      .WillByDefault(testing::Return(false));

  DisplayFrame frame(/*diagram=*/nullptr, QStringLiteral("Bay 1"),
                     DisplayFrameContext{.session_service = &session});

  auto* live = frame.findChild<QLabel*>(QStringLiteral("liveIndicator"));
  ASSERT_NE(live, nullptr);
  EXPECT_EQ(live->text(), QStringLiteral("Offline"));
}

TEST_F(DisplayFrameStripsTest, LivePillReadsLiveWhileConnected) {
  testing::NiceMock<scada::MockSessionService> session;
  ON_CALL(session, IsConnected(testing::_))
      .WillByDefault(testing::Return(true));

  DisplayFrame frame(/*diagram=*/nullptr, QStringLiteral("Bay 1"),
                     DisplayFrameContext{.session_service = &session});

  auto* live = frame.findChild<QLabel*>(QStringLiteral("liveIndicator"));
  ASSERT_NE(live, nullptr);
  EXPECT_EQ(live->text(), QStringLiteral("Live"));
}

// ...and keeps following it afterwards: a session dropping and coming back
// turns the pill to «Нет связи» and back to «Онлайн» without reopening the
// display (backlog 911).
TEST_F(DisplayFrameStripsTest, LivePillFollowsSessionStateChanges) {
  testing::NiceMock<scada::MockSessionService> session;
  ON_CALL(session, IsConnected(testing::_))
      .WillByDefault(testing::Return(true));
  boost::signals2::signal<void(bool, const scada::Status&)> state_changed;
  ON_CALL(session, SubscribeSessionStateChanged(testing::_))
      .WillByDefault(
          [&state_changed](
              const scada::SessionService::SessionStateChangedCallback& cb) {
            return boost::signals2::scoped_connection{
                state_changed.connect(cb)};
          });

  DisplayFrame frame(/*diagram=*/nullptr, QStringLiteral("Bay 1"),
                     DisplayFrameContext{.session_service = &session});
  auto* live = frame.findChild<QLabel*>(QStringLiteral("liveIndicator"));
  ASSERT_NE(live, nullptr);
  ASSERT_EQ(live->text(), QStringLiteral("Live"));

  state_changed(false, scada::StatusCode::Bad_Disconnected);
  EXPECT_EQ(live->text(), QStringLiteral("Offline"));

  state_changed(true, scada::StatusCode::Good);
  EXPECT_EQ(live->text(), QStringLiteral("Live"));
}
