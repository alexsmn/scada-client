// The capture style must not hide a control the operator can see: this pins
// the idle line-edit frame without rendering a published image.

#include "screenshot_appearance.h"
#include "screenshot_fixture.h"

#include <gtest/gtest.h>

#include <QAbstractItemView>
#include <QApplication>
#include <QComboBox>
#include <QGuiApplication>
#include <QImage>
#include <QLineEdit>
#include <QPalette>
#include <QPixmap>
#include <QStyle>

#include <cstdlib>

namespace {

using scada::screenshot_generator::IsHiddenFromScreen;
using scada::screenshot_generator::IsKeyWindowForCapture;
using scada::screenshot_generator::MakeKeyWindowForCapture;
using scada::screenshot_generator::ScreenshotGenerator;

bool Near(const QColor& a, const QColor& b) {
  constexpr int kTolerance = 3;
  return std::abs(a.red() - b.red()) <= kTolerance &&
         std::abs(a.green() - b.green()) <= kTolerance &&
         std::abs(a.blue() - b.blue()) <= kTolerance;
}

}  // namespace

// Backlog 793: under plain Fusion an idle text field's frame is the window
// colour darkened by 140 %, which on the dark window is (21,21,21) against
// (30,30,30) — no boundary at all, in every dark capture with a bare
// QLineEdit (workbench-login.png's password field was the one measured). The
// capture style strokes it from QPalette::Mid, which the theme lifts to 3:1.
TEST_F(ScreenshotGenerator, IdleLineEditFrameIsDrawnFromMid) {
  // The correction is Fusion's; on cocoa the captures use the native macOS
  // style, which draws its own frame (screenshot_style.h). Keyed on the
  // platform, not the style's name: while the theme's stylesheet is set,
  // QApplication::style() is an unnamed QStyleSheetStyle wrapper.
  if (QGuiApplication::platformName() == QStringLiteral("cocoa"))
    GTEST_SKIP() << "cocoa captures use the native macOS style";
  QLineEdit edit;
  edit.resize(160, 24);
  ASSERT_FALSE(edit.hasFocus());

  const QImage image = edit.grab().toImage();
  ASSERT_FALSE(image.isNull());
  const qreal dpr = image.devicePixelRatio();
  // The middle of the left edge: on the frame's straight run, clear of the
  // rounded corners and of the inner top shadow.
  const QColor frame = image.pixelColor(0, static_cast<int>(12 * dpr));

  const QColor mid = QApplication::palette().color(QPalette::Mid);
  EXPECT_TRUE(Near(frame, mid)) << "frame " << frame.name().toStdString()
                                << ", Mid " << mid.name().toStdString();
  EXPECT_FALSE(
      Near(frame, QApplication::palette().color(QPalette::Window).darker(140)))
      << "the frame is still Fusion's own outline";
}

// On cocoa the captures use the native macOS style, whose check boxes stay
// legible in both appearances; the theme's flat indicator rule must not
// replace them (ApplyTheme, StyleDrawsLegibleIndicators).
TEST_F(ScreenshotGenerator, NativeCaptureStyleKeepsPlatformCheckBoxes) {
  if (QGuiApplication::platformName() != QStringLiteral("cocoa"))
    GTEST_SKIP() << "only cocoa captures use the native macOS style";
  auto* app = qobject_cast<QApplication*>(QCoreApplication::instance());
  ASSERT_NE(app, nullptr);
  EXPECT_FALSE(app->styleSheet().contains(QLatin1String("indicator")))
      << app->styleSheet().toStdString();
}

// A capture run shows nothing to whoever works on the Mac meanwhile, yet its
// window counts as the key one, which the native style draws accents for.
TEST_F(ScreenshotGenerator, CocoaCaptureWindowIsKeyButInvisible) {
  if (QGuiApplication::platformName() != QStringLiteral("cocoa"))
    GTEST_SKIP() << "only cocoa captures open real windows";
  QLineEdit edit;
  edit.show();
  void* const native_view = reinterpret_cast<void*>(edit.winId());
  EXPECT_FALSE(IsKeyWindowForCapture(native_view));
  MakeKeyWindowForCapture(native_view);
  EXPECT_TRUE(IsKeyWindowForCapture(native_view));
  EXPECT_EQ(QApplication::activeWindow(), &edit);
  EXPECT_TRUE(IsHiddenFromScreen(native_view));
}

// A window can be grabbed again after another one took its place, and making
// one key leaves the combo popup a capture has open alone.
TEST_F(ScreenshotGenerator, CocoaCaptureWindowBecomesKeyAgain) {
  if (QGuiApplication::platformName() != QStringLiteral("cocoa"))
    GTEST_SKIP() << "only cocoa captures open real windows";
  QLineEdit edit;
  edit.show();
  QComboBox combo;
  combo.addItems({QStringLiteral("1"), QStringLiteral("2")});
  combo.show();
  void* const edit_view = reinterpret_cast<void*>(edit.winId());

  MakeKeyWindowForCapture(edit_view);
  combo.showPopup();
  MakeKeyWindowForCapture(reinterpret_cast<void*>(combo.winId()));
  EXPECT_EQ(QApplication::activeWindow(), &combo);
  EXPECT_TRUE(combo.view()->isVisible());

  combo.hidePopup();
  combo.hide();
  MakeKeyWindowForCapture(edit_view);
  EXPECT_EQ(QApplication::activeWindow(), &edit);

  edit.hide();
  EXPECT_NE(QApplication::activeWindow(), &edit);
  edit.show();
  MakeKeyWindowForCapture(edit_view);
  EXPECT_EQ(QApplication::activeWindow(), &edit);
}
