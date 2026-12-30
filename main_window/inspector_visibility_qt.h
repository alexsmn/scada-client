#pragma once

#include <QObject>

#include <functional>

class Profile;
class QDockWidget;
class QTimer;
struct MainWindowDef;

// Decides when the Inspector dock is on screen, by the web client's rules
// (`web/.../inspector/use-inspector-visibility.ts`): while something with a
// detail is selected, or always when the profile says so
// (`Profile::inspector_always`). With nothing selected the workspace has the
// space.
//
// The operator's own close wins over both. It is kept in
// `MainWindowDef::inspector` and not read from the dock, because a dock hidden
// for want of a selection is saved as hidden in the page too.
class InspectorVisibility final : public QObject {
 public:
  // Answers the definition of the window that `dock` belongs to.
  using WindowDefProvider = std::function<MainWindowDef&()>;

  // `dock` and `profile` must outlive this object.
  InspectorVisibility(QDockWidget& dock,
                      const Profile& profile,
                      WindowDefProvider window_def);
  ~InspectorVisibility() override;

  // Whether the dock is open. A dock tabbed behind another one is.
  bool IsVisible() const;

  // Shows or hides the dock on the operator's command, selection or not. One
  // shown with nothing selected goes away with the next selection's end.
  void SetVisible(bool visible);

  // Tells whether the selection has a detail to show. Takes effect after a
  // short delay: the workspace gives up the dock's width at once, so a dock
  // opened by the first click of a double-click would put another object under
  // the second.
  void SetSubject(bool has_subject);

  // Brings the dock in line after something else moved it, as restoring a page
  // does, or after the profile changed.
  void Update();

 protected:
  // QObject. Sees the close button of the dock's title bar.
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  // Whether the dock would be on screen if the operator had never closed it.
  bool IsWanted() const;

  void OnSubjectSettled();
  void OnDockClosed();

  QDockWidget& dock_;
  const Profile& profile_;
  const WindowDefProvider window_def_;

  // The last answer given to SetSubject, and the one that is in effect.
  bool has_subject_ = false;
  bool settled_subject_ = false;
  // Shown by command with nothing selected, until there is a selection.
  bool summoned_ = false;

  QTimer* settle_timer_ = nullptr;
};
