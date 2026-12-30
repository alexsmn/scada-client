#include "main_window/inspector_visibility_qt.h"

#include "profile/profile.h"

#include <QAction>
#include <QDockWidget>
#include <QEvent>
#include <QMainWindow>
#include <QTimer>

#include <chrono>
#include <utility>

namespace {

// The web client's INSPECTOR_OPEN_DELAY_MS.
constexpr std::chrono::milliseconds kSettleDelay{300};

}  // namespace

InspectorVisibility::InspectorVisibility(QDockWidget& dock,
                                         const Profile& profile,
                                         WindowDefProvider window_def)
    : dock_{dock},
      profile_{profile},
      window_def_{std::move(window_def)},
      settle_timer_{new QTimer{this}} {
  settle_timer_->setSingleShot(true);
  settle_timer_->setInterval(kSettleDelay);
  connect(settle_timer_, &QTimer::timeout, this,
          [this] { OnSubjectSettled(); });

  // A floating dock comes up beside the operator's work, not in front of it.
  dock_.setAttribute(Qt::WA_ShowWithoutActivating);
  dock_.installEventFilter(this);
  // The window's own show/hide menu. Hiding through it closes the dock, which
  // the event filter sees.
  connect(dock_.toggleViewAction(), &QAction::triggered, this,
          [this](bool checked) {
            if (checked)
              SetVisible(true);
          });

  Update();
}

InspectorVisibility::~InspectorVisibility() = default;

bool InspectorVisibility::IsVisible() const {
  return !dock_.isHidden();
}

void InspectorVisibility::SetVisible(bool visible) {
  const bool wanted = IsWanted();
  summoned_ = visible && !wanted;
  // Putting away a dock that only the command had brought is not a wish to
  // have none at the next selection.
  if (visible || wanted)
    window_def_().inspector = visible;
  Update();
  if (visible)
    dock_.raise();
}

void InspectorVisibility::SetSubject(bool has_subject) {
  if (has_subject_ == has_subject)
    return;
  has_subject_ = has_subject;
  // Moving from one row to another passes through no selection at all, and must
  // not blink the dock.
  if (has_subject_ == settled_subject_)
    settle_timer_->stop();
  else
    settle_timer_->start();
}

void InspectorVisibility::Update() {
  const bool visible = window_def_().inspector && (IsWanted() || summoned_);
  if (visible == IsVisible())
    return;
  // The card was filled while the dock was away. It sits in a scroll area,
  // which tells no one that its content got wider: without this the dock comes
  // up at the empty card's minimum and cuts the new one off. Before the dock
  // shows, so that it is laid out once, at its right width.
  if (visible && dock_.widget())
    dock_.widget()->updateGeometry();
  dock_.setVisible(visible);
}

bool InspectorVisibility::eventFilter(QObject* watched, QEvent* event) {
  if (watched == &dock_ && event->type() == QEvent::Close) {
    // Quitting closes a floating dock too, and that is not the operator's
    // choice. By the time this runs the main window is then closed as well.
    QMetaObject::invokeMethod(
        this, [this] { OnDockClosed(); }, Qt::QueuedConnection);
  }
  return QObject::eventFilter(watched, event);
}

bool InspectorVisibility::IsWanted() const {
  return profile_.inspector_always || settled_subject_;
}

void InspectorVisibility::OnSubjectSettled() {
  settled_subject_ = has_subject_;
  if (settled_subject_)
    summoned_ = false;
  Update();
}

void InspectorVisibility::OnDockClosed() {
  const QWidget* window = dock_.parentWidget();
  if (IsVisible() || !window || window->isHidden())
    return;
  SetVisible(false);
}
