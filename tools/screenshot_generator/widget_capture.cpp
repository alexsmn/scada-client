#include "widget_capture.h"

#include "capture_writer.h"
#include "screenshot_appearance.h"
#include "screenshot_config.h"
#include "screenshot_output.h"
#include "screenshot_wait.h"
#include "settle_loop.h"

#include <gtest/gtest.h>

#include <QAbstractAnimation>
#include <QApplication>
#include <QDockWidget>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QImage>
#include <QLayout>
#include <QMainWindow>
#include <QPixmap>
#include <QPointer>
#include <QSize>
#include <QString>
#include <QWidget>

#include <chrono>
#include <optional>

namespace {

// Jumps every running Qt animation under `widget` to its end state.
//
// Qt animates some of its own widgets with no setting to turn it off: a
// QLineEdit's clear button fades in over a 160 ms QPropertyAnimation
// (`QLineEditIconButton::startOpacityAnimation` in qtbase's
// qlineedit_p.cpp), and the generator cannot sample a frozen clock inside it
// the way BlinkPhaseAt does for our own blinking. That fade made limits.png
// render with its four clear buttons in one full pass and without them in the
// next, from one binary: the grab landed at whatever opacity the fade had
// reached, and a fade stuck at 0 reads as three identical frames, i.e. as
// settled. The end state is the one an operator sees, so take it.
void FinishRunningAnimations(QWidget* widget) {
  const QList<QPointer<QAbstractAnimation>> animations = [widget] {
    QList<QPointer<QAbstractAnimation>> found;
    for (QAbstractAnimation* animation :
         widget->window()->findChildren<QAbstractAnimation*>()) {
      if (animation->state() == QAbstractAnimation::Running)
        found.append(animation);
    }
    return found;
  }();
  for (const QPointer<QAbstractAnimation>& animation : animations) {
    // Finishing one can delete another (DeleteWhenStopped, or a group
    // stopping its children), hence the guard.
    if (animation && animation->state() == QAbstractAnimation::Running &&
        animation->totalDuration() >= 0) {
      animation->setCurrentTime(animation->totalDuration());
    }
  }
}

}  // namespace

namespace {

// How many times a capture re-activates its window and grabs again before
// failing (GrabWhenSettled).
constexpr int kActivationAttempts = 3;

// Whether `window` is the active window of the active application — the
// state in which cocoa draws accents and focus rings — as AppKit sees it, not
// only as Qt does.
bool IsActiveForGrab(const QWidget& window) {
  return QApplication::activeWindow() == &window &&
         scada::screenshot_generator::IsKeyWindowForCapture(
             reinterpret_cast<void*>(window.winId()));
}

// Makes `window` the active window, waiting up to a second for cocoa to say so.
void ActivateForGrab(QWidget& window) {
  namespace sg = scada::screenshot_generator;
  sg::ActivateApplicationForCapture();
  window.raise();
  window.activateWindow();
  QElapsedTimer activation;
  activation.start();
  while (!IsActiveForGrab(window) && activation.elapsed() < 1000)
    sg::PumpEventLoopFor(std::chrono::milliseconds{20});
}

}  // namespace

// Works only because nothing in a capture animates on its own: blink phase is
// derived from the clock (see BlinkPhaseAt) and the generator freezes the
// clock, and Qt's own animations are jumped to their end before every frame
// (FinishRunningAnimations), so a widget that stops changing has genuinely
// finished.
//
// The loop itself is RunSettleLoop, which bounds the wait by frames compared
// rather than by elapsed time — see the comment on kMaxFrames for why that
// distinction is the difference between a capture that fails under load and
// one that merely takes longer.
QPixmap GrabWhenSettled(QWidget* widget) {
  namespace sg = scada::screenshot_generator;

  QElapsedTimer elapsed;
  elapsed.start();

  // On cocoa an inactive window draws its default button, its checkboxes and
  // its focus ring without the accent — and the checkboxes are AppKit cells
  // tinted from whether the real window is key, so no style option can fake
  // it. A capture must therefore be taken while its window really is active,
  // and must never be published inactive without anyone noticing: a full run
  // while something else on the Mac took focus published grey default buttons
  // twice (2026-11-28). So: activate, grab, check the window was still active,
  // retry, and fail the capture by name if it never was. Popups (menus) are
  // left alone: they show over the active window and never hold it.
  QWidget* const window = widget->window();
  const bool needs_active =
      QGuiApplication::platformName() == QStringLiteral("cocoa") &&
      window->isVisible() && window->windowType() != Qt::Popup;

  QPixmap pixmap;
  std::optional<sg::SettleResult> result;
  for (int attempt = 0; attempt < kActivationAttempts; ++attempt) {
    if (needs_active)
      ActivateForGrab(*window);
    result = sg::RunSettleLoop(
        [&] {
          FinishRunningAnimations(widget);
          widget->repaint();
          pixmap = widget->grab();
          return pixmap.toImage();
        },
        [] { sg::PumpEventLoopFor(sg::kFrameInterval); });
    if (!needs_active || IsActiveForGrab(*window))
      break;
  }
  if (needs_active && !IsActiveForGrab(*window)) {
    ADD_FAILURE() << "the captured window was not the active window when it "
                     "was grabbed, in "
                  << kActivationAttempts
                  << " attempts: something else on this Mac keeps taking "
                     "focus, so the capture shows inactive chrome (grey "
                     "default buttons and checkboxes, no focus ring). "
                     "Re-render with nothing else running on screen.";
    // Hand back nothing rather than the inactive frame: WriteCapture refuses
    // an empty image, so the tracked capture is left as it was instead of
    // being overwritten with one known to be wrong.
    return QPixmap{};
  }

  if (!result->settled) {
    ADD_FAILURE()
        << "Widget never stopped changing over " << result->frames
        << " frames (" << elapsed.elapsed()
        << " ms). The capture is not reproducible: something is changing "
           "independently of the frozen fixture clock, or data is still "
           "arriving. Machine load is NOT the cause — the budget is counted "
           "in frames, not seconds — but it does inflate that wall time, so a "
           "figure far above "
        << sg::kMaxFrames * sg::kFrameInterval.count()
        << " ms means the run was heavily loaded as well.";
  }
  return pixmap;
}

void SaveWindowScreenshot(QWidget* window,
                          QWidget* view,
                          const ScreenshotSpec& spec) {
  if (!window)
    return;

  // The sweep builds its main window hidden (`MainWindow::SetHideForTesting`
  // in screenshot_fixture.cpp), and a hidden window does not lay its children
  // out — the Graph branch in view_capture.cpp exists for that same reason. So
  // show it, let the layouts run, grab, and hide it again so the specs after
  // this one see the window they expected.
  //
  // What this CANNOT produce is the OS title bar: `grab()` renders the Qt
  // widget tree and the title bar belongs to the window manager.
  // `screenshot_fixture.cpp` records that PrintWindow(PW_RENDERFULLCONTENT)
  // was tried for precisely this and did not reliably capture child content.
  // Restore the window's geometry afterwards, not just its visibility. The
  // sweep renders every spec into ONE main window, so resizing it here and
  // leaving it resized makes the NEXT capture lay out against this spec's
  // dimensions — measured: `files.png` rendered after this capture differed
  // from the same spec rendered alone, which is the order-dependence the
  // fixture's own comments record being bitten by before.
  const bool was_visible = window->isVisible();
  const QSize previous_size = window->size();

  // Raise the pane being captured, so the window is shown around THIS view
  // rather than whichever dock happened to be on top.
  if (view) {
    if (auto* dock = qobject_cast<QDockWidget*>(view->parentWidget())) {
      dock->show();
      dock->raise();
    }
  }

  window->resize(spec.width, spec.height);
  window->show();
  window->ensurePolished();
  if (QLayout* layout = window->layout())
    layout->activate();
  for (int i = 0; i < 20; ++i)
    QApplication::processEvents();
  // On cocoa the resize before show() did not hold: favorites.png came out at
  // 2432 px, the host display's default window width, against a 1440 spec and
  // an 802 px minimum (2026-11-28). Drop any window state the platform applied
  // and size the shown window again.
  if (window->size() != QSize{spec.width, spec.height}) {
    window->setWindowState(Qt::WindowNoState);
    window->resize(spec.width, spec.height);
    for (int i = 0; i < 20; ++i)
      QApplication::processEvents();
  }

  // A full-window capture is about its view, so the view's dock gets room for
  // its content. Left at its size hint, the Favorites dock came out 130 px wide
  // with every name elided, once the right column stopped pushing the window
  // wider than the spec (UX audit 2026-11-25, item 5.4). Done after the layout
  // runs: before it, a hidden window has no widths to redistribute.
  QDockWidget* view_dock = nullptr;
  for (QWidget* ancestor = view ? view->parentWidget() : nullptr;
       ancestor && !view_dock; ancestor = ancestor->parentWidget()) {
    view_dock = qobject_cast<QDockWidget*>(ancestor);
  }
  if (auto* main_window = qobject_cast<QMainWindow*>(window);
      main_window && view_dock && !view_dock->isFloating()) {
    constexpr int kCapturedDockWidth = 260;
    if (view_dock->width() < kCapturedDockWidth) {
      main_window->resizeDocks({view_dock}, {kCapturedDockWidth},
                               Qt::Horizontal);
      for (int i = 0; i < 20; ++i)
        QApplication::processEvents();
    }
  }

  QPixmap pixmap = GrabWhenSettled(window);
  if (!was_visible)
    window->hide();
  window->resize(previous_size);
  QApplication::processEvents();

  auto path = OutputPathFor(spec.filename);
  WriteCapture(pixmap.toImage(), path);
}

void SaveFramedScreenshot(QWidget* framed, const ScreenshotSpec& spec) {
  if (!framed)
    return;

  // Deliberately NOT the detach-and-resize path `SaveScreenshot` takes below.
  // A QDockWidget draws its title bar and its float/close buttons as children
  // only while it is docked; `setParent(nullptr)` promotes it to a top-level
  // window, where that chrome becomes the window manager's job — and under
  // `QT_QPA_PLATFORM=offscreen` there is no window manager, so the grab comes
  // back as the bare content with the frame silently gone. That failure is
  // invisible: a valid PNG of the right size, just not of the thing asked for.
  //
  // So resize in place and grab in place. The size is a request rather than a
  // guarantee — the dock's layout in the main window has the final say — which
  // is the cost of keeping the frame. Fixed, not just a minimum: the sidebar
  // runs the window's whole height and would come out taller than the spec.
  framed->setFixedSize(spec.width, spec.height);
  framed->resize(spec.width, spec.height);
  QApplication::processEvents();

  QPixmap pixmap = GrabWhenSettled(framed);
  framed->setMinimumSize(0, 0);
  framed->setMaximumSize(QWIDGETSIZE_MAX, QWIDGETSIZE_MAX);

  auto path = OutputPathFor(spec.filename);
  WriteCapture(pixmap.toImage(), path);
}

namespace {

// The dock a widget is the content of, so a capture that detaches it can put it
// back. `setParent(dock)` alone does not: a dock's content is placed by
// QDockWidget::setWidget, and a plain child of a dock is never laid out.
// Restoring with setParent left the Events journal an orphan inside its dock
// after `events.png`, and every later full-window capture drew that dock empty
// (UX audit 2026-11-25, item 5.4). Only docks: a workspace tab's page belongs
// to the view manager's own stack, which tracks its pages by the child events
// setParent already produces, and re-inserting a page there behind its back
// desynchronised the tab bar.
QDockWidget* ContentDockOf(QWidget* widget) {
  auto* dock = qobject_cast<QDockWidget*>(widget->parentWidget());
  return dock && dock->widget() == widget ? dock : nullptr;
}

}  // namespace

void SaveScreenshot(QWidget* widget, const ScreenshotSpec& spec) {
  if (!widget)
    return;

  // On-page views are laid-out children (docked / tabbed), so resize() alone is
  // immediately overridden by the parent layout and grab() captures the
  // layout-controlled size rather than the requested spec size — a sparse page
  // (e.g. a --only run with few windows) tiles them narrow. Detach the widget
  // to a top-level for the grab so the requested dimensions stick, then restore
  // its parent so the widget tree is left as we found it.
  QWidget* const parent = widget->parentWidget();
  const bool was_visible = widget->isVisible();
  // A dock's content goes back with its own hidden flag, not isVisible(): the
  // sweep keeps its main window hidden between captures, so isVisible() is
  // false for every view there, and restoring "not visible" hid the journal
  // inside the Events dock for good — the dock collapsed to a strip in every
  // later window capture. Other parents keep the old rule: a page set back
  // with setParent is not laid out by its container, and hiding it is what
  // keeps it from drawing over the workspace at the container's origin.
  const bool was_hidden = widget->isHidden();
  QDockWidget* const dock = ContentDockOf(widget);
  if (parent)
    widget->setParent(nullptr);

  widget->resize(spec.width, spec.height);
  QApplication::processEvents();

  // Settle at the capture geometry, not the layout-controlled one: a row's
  // sparkline window and any lazily-fetched cell only reach their final state
  // once the widget has been laid out the way it will be grabbed.
  QPixmap pixmap = GrabWhenSettled(widget);

  if (parent) {
    if (dock) {
      dock->setWidget(widget);
      widget->setHidden(was_hidden);
    } else {
      widget->setParent(parent);
      widget->setVisible(was_visible);
    }
  }

  auto path = OutputPathFor(spec.filename);
  WriteCapture(pixmap.toImage(), path);
}
