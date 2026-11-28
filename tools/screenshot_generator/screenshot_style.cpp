#include "screenshot_style.h"

#include <QGuiApplication>
#include <QPainter>
#include <QPainterStateGuard>
#include <QProxyStyle>
#include <QStyleFactory>
#include <QStyleOption>

namespace scada::screenshot_generator {
namespace {

// The base style the captures render under: the native one on a Mac, Fusion
// everywhere else. See MakeScreenshotStyle in the header for why.
QStyle* CreateBaseStyle() {
#if defined(Q_OS_MACOS)
  // Only on the cocoa platform: the native style draws its buttons and text
  // fields by placing AppKit views in the window's native view
  // (QMacStylePrivate::drawNSViewInRect, qmacstyle_mac.mm), and the offscreen
  // platform has none — its winId() is not an NSView, so the style either
  // draws nothing or crashes in objc_msgSend.
  if (QGuiApplication::platformName() == QStringLiteral("cocoa")) {
    if (QStyle* native = QStyleFactory::create(QStringLiteral("macos")))
      return native;
  }
#endif
  return QStyleFactory::create(QStringLiteral("Fusion"));
}

// The base style, plus the idle line-edit frame drawn from QPalette::Mid when
// that base is Fusion.
class ScreenshotStyle : public QProxyStyle {
 public:
  ScreenshotStyle() : QProxyStyle{CreateBaseStyle()} {
    // Keep the name the rest of the fixture and any style check expects.
    setObjectName(baseStyle()->objectName());
    fusion_ = objectName().compare(QStringLiteral("fusion"),
                                   Qt::CaseInsensitive) == 0;
  }

  void drawPrimitive(PrimitiveElement element,
                     const QStyleOption* option,
                     QPainter* painter,
                     const QWidget* widget) const override {
    QProxyStyle::drawPrimitive(element, option, painter, widget);
    if (!fusion_ || element != PE_FrameLineEdit ||
        (option->state & State_HasFocus)) {
      return;
    }
    // Restroke the outline Fusion just drew, with the same geometry
    // (QFusionStyle::drawPrimitive, PE_FrameLineEdit), so only its colour
    // changes and nothing moves by a pixel.
    QPainterStateGuard guard{painter};
    painter->setRenderHint(QPainter::Antialiasing, true);
    painter->translate(0.5, 0.5);
    painter->setPen(option->palette.color(QPalette::Mid));
    painter->setBrush(Qt::NoBrush);
    painter->drawRoundedRect(option->rect.adjusted(0, 0, -1, -1), 2, 2);
  }

 private:
  bool fusion_ = false;
};

}  // namespace

QStyle* MakeScreenshotStyle() {
  return new ScreenshotStyle;
}

}  // namespace scada::screenshot_generator
