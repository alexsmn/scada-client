#include "main_window/context_bar_dock_qt.h"

#include "main_window/context_bar_qt.h"

#include <QAction>
#include <QEvent>
#include <QHBoxLayout>
#include <QMainWindow>

#include <algorithm>

ContextBarDock::ContextBarDock(ContextBar& context_bar,
                               QMainWindow& main_window)
    : QDockWidget{&main_window},
      context_bar_{context_bar},
      main_window_{main_window} {
  // `QMainWindow::saveState` names each dock by this.
  setObjectName(QStringLiteral("ContextBarDock"));
  setFeatures(QDockWidget::NoDockWidgetFeatures);
  setContextMenuPolicy(Qt::PreventContextMenu);
  toggleViewAction()->setVisible(false);

  // The empty layout is what makes the title 0 high: a widget without one has a
  // size hint of -1, and the dock would cut a pixel off the bar.
  auto* no_title = new QWidget{this};
  auto* no_title_layout = new QHBoxLayout{no_title};
  no_title_layout->setContentsMargins(0, 0, 0, 0);
  setTitleBarWidget(no_title);

  setWidget(&context_bar);
  main_window_.addDockWidget(Qt::TopDockWidgetArea, this);
  main_window_.installEventFilter(this);
  UpdatePlacement();
}

ContextBarDock::~ContextBarDock() = default;

void ContextBarDock::UpdatePlacement() {
  KeepOnTop();

  const Qt::DockWidgetArea corner =
      FitsBesideSidebar() ? Qt::LeftDockWidgetArea : Qt::TopDockWidgetArea;
  if (main_window_.corner(Qt::TopLeftCorner) != corner)
    main_window_.setCorner(Qt::TopLeftCorner, corner);
}

bool ContextBarDock::eventFilter(QObject* watched, QEvent* event) {
  if (watched == &main_window_ && (event->type() == QEvent::Resize ||
                                   event->type() == QEvent::LayoutRequest)) {
    ScheduleUpdate();
  }
  return QDockWidget::eventFilter(watched, event);
}

void ContextBarDock::resizeEvent(QResizeEvent* event) {
  QDockWidget::resizeEvent(event);
  // The sidebar's splitter moved.
  ScheduleUpdate();
}

void ContextBarDock::ScheduleUpdate() {
  if (update_scheduled_)
    return;
  update_scheduled_ = true;
  QMetaObject::invokeMethod(
      this,
      [this] {
        update_scheduled_ = false;
        UpdatePlacement();
      },
      Qt::QueuedConnection);
}

bool ContextBarDock::FitsBesideSidebar() const {
  // The workspace starts where the sidebar ends, whichever has the corner.
  const QWidget* workspace = main_window_.centralWidget();
  const int left = workspace ? workspace->geometry().left() : 0;
  return main_window_.width() - left >= context_bar_.RequiredWidth();
}

bool ContextBarDock::IsUnderBar(QDockWidget& pane) const {
  // Of panes tabbed together only the one in front has its real geometry.
  QList<QDockWidget*> tabs = main_window_.tabifiedDockWidgets(&pane);
  tabs.push_back(&pane);
  return std::ranges::any_of(tabs, [this](const QDockWidget* tab) {
    return tab->geometry().top() > geometry().bottom();
  });
}

void ContextBarDock::KeepOnTop() {
  // Before the window is shown its docks have no geometry to judge by. Showing
  // it resizes it, and that brings the next update.
  if (!main_window_.isVisible())
    return;

  const QList<QDockWidget*> tabbed = main_window_.tabifiedDockWidgets(this);
  QList<QDockWidget*> others;
  bool on_top = tabbed.isEmpty();
  for (QDockWidget* dock :
       main_window_.findChildren<QDockWidget*>(Qt::FindDirectChildrenOnly)) {
    if (dock == this || dock->isHidden() || dock->isFloating() ||
        main_window_.dockWidgetArea(dock) != Qt::TopDockWidgetArea) {
      continue;
    }
    others.push_back(dock);
    on_top = on_top && IsUnderBar(*dock);
  }
  if (on_top)
    return;

  main_window_.removeDockWidget(this);
  for (QDockWidget* dock : others)
    main_window_.removeDockWidget(dock);

  main_window_.addDockWidget(Qt::TopDockWidgetArea, this);
  show();
  for (QDockWidget* dock : others) {
    main_window_.addDockWidget(Qt::TopDockWidgetArea, dock, Qt::Vertical);
    dock->show();
  }
}
