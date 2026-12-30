#pragma once

#include <QDockWidget>

class ContextBar;
class QMainWindow;

// Holds the top context bar over the workspace and the Inspector, so that the
// activity rail and the left sidebar beside it run to the window's top.
//
// `QMainWindow` gives a toolbar in its top area the window's whole width, over
// the left docks. A dock in the top area can leave the left corner to them
// (`QMainWindow::setCorner`), which is what this one does. It is chrome, not a
// pane: no title, nothing to drag or close, no row in the window's show/hide
// menu, and always the topmost of the top area's docks.
//
// Alarm state may never run off the bar's end. While the space beside the
// sidebar is too narrow for the command field and the alarm state, the bar
// takes the left corner too and spans the sidebar, as the web client's does.
class ContextBarDock final : public QDockWidget {
 public:
  // Takes `context_bar` over and docks itself in `main_window`.
  ContextBarDock(ContextBar& context_bar, QMainWindow& main_window);
  ~ContextBarDock() override;

  // Puts the bar where it belongs. The dock calls it when the window's layout
  // moves. The host calls it after `QMainWindow::restoreState`, which brings
  // back the corners and the docks a page was saved with.
  void UpdatePlacement();

 protected:
  // QObject. Watches the main window's size and layout.
  bool eventFilter(QObject* watched, QEvent* event) override;

  // QWidget
  void resizeEvent(QResizeEvent* event) override;

 private:
  // Calls UpdatePlacement once the layout pass that is running is over.
  void ScheduleUpdate();

  // Whether the bar fits between the left sidebar and the window's right edge.
  bool FitsBesideSidebar() const;

  // Whether `pane`, docked in the top area, lies below the bar.
  bool IsUnderBar(QDockWidget& pane) const;

  // Moves panes the operator dropped beside the bar, or onto it, under it.
  void KeepOnTop();

  ContextBar& context_bar_;
  QMainWindow& main_window_;

  bool update_scheduled_ = false;
};
