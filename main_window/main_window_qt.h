#pragma once

#include "aui/qt/dialog_service_impl_qt.h"
#include "controller/action_manager.h"
#include "controller/command_ui_registry.h"
#include "main_window/base_main_window.h"
#include "main_window/pane_modes.h"

#include <QMainWindow>
#include <QPointer>

#include <boost/signals2/connection.hpp>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace scada {
class NodeId;
}

class ActivityBar;
class ContextBar;
class ContextBarDock;
class InspectorVisibility;
class RailPagesController;
class RailUtilitiesController;
class CommandShortcuts;
class PaneModeController;
class InspectorPanel;
struct InspectorOpenAction;
struct InspectorSeriesView;
class SeriesModel;
class SelectionPanel;
class CommandPaletteLauncher;
class QAction;
class QDockWidget;
class QLabel;
class QMenu;
class QPoint;
class QWidget;
class ProgressController;
class SettingsPanel;
class ViewManager;

class MainWindow final : public QMainWindow, public BaseMainWindow {
  Q_OBJECT

 public:
  explicit MainWindow(MainWindowContext&& context);
  ~MainWindow();

  // BaseMainWindow
  void RevealInspector() override;

  // MainWindowInterface
  bool HasInspector() const override { return inspector_dock_ != nullptr; }
  bool IsInspectorVisible() const override;
  void SetInspectorVisible(bool visible) override;

  // Switches the left sidebar to `mode`: closes the panes that do not belong
  // to it, opens the ones that do, fronts the first, and records the choice in
  // the window's profile preferences. Public because selecting a pane's mode
  // is how any caller — the rail, or the screenshot generator capturing that
  // pane — brings it on screen.
  void SetPaneMode(PaneModeId mode);
  // Selects the mode that owns `window_type`, if any. Returns false when no
  // mode claims it (a workspace view, or the bottom-docked Events pane).
  bool SelectPaneModeForPane(std::string_view window_type);

  // BaseMainWindow
  virtual DialogService& GetDialogService() override { return dialog_service_; }
  // The same service, for the manager to keep once the window is deleted: a
  // command that waits for the server reports its result through it, and may
  // still be waiting then. Its boxes have no parent window after that.
  std::shared_ptr<DialogService> ShareDialogService() const {
    return shared_dialog_service_;
  }
  virtual void SetWindowFlashing(bool flashing) override;
  // Public because sign-out asks every main window in turn (backlog 1077).
  virtual Awaitable<bool> ResolvePendingChanges() override;
  // Whether the window is currently asking for the operator's attention.
  // Qt owns the alert itself and exposes no way to read it back — the platform
  // alert state lives behind QPlatformWindow — so the request is mirrored here.
  // It is the requested state, not the state of the taskbar entry: the platform
  // drops the alert on activation without telling us.
  bool IsWindowFlashing() const { return window_flashing_; }
  int window_alert_count() const { return window_alert_count_; }
  virtual void ShowPopupMenu(scada::aui::MenuModel* merge_menu,
                             const scada::aui::Point& point,
                             bool right_click) override;

  // Receives a populated context menu in place of it being popped up.
  using PopupMenuInterceptor = std::function<void(QMenu&)>;

  // Diverts `ShowPopupMenu` to `interceptor`, which is handed the menu after
  // it has been built and before `exec()` would run. Pass an empty function to
  // restore the normal behaviour.
  //
  // This exists for the screenshot generator's `auto-menu` context captures,
  // and the diversion point is deliberate: the menu is built by the one code
  // path the operator's right-click uses, so the published image cannot
  // document a menu nobody sees. Nothing before this point is bypassed either,
  // which is what makes the capture faithful — the view that was clicked
  // supplies its own `merge_menu` (a grid's command set differs from the
  // object tree's), and `BuildMenu` calls `MenuWillShow()` so each row's
  // enabled state is resolved against the live selection. Several of the
  // manual's images show disabled rows, and a menu assembled some other way
  // would render them all enabled.
  //
  // A capture cannot simply call `ShowPopupMenu` and grab the result: Qt's
  // `QMenu::exec` runs a nested event loop and does not return until something
  // dismisses the menu, and offscreen nothing does.
  void SetPopupMenuInterceptor(PopupMenuInterceptor interceptor);

 protected:
  // BaseMainWindow
  virtual void UpdateTitle() override;
  virtual void OnSelectionChanged() override;
  virtual std::unique_ptr<OpenedView> OnCreateView(
      WindowDefinition& def) override;

  // ViewManagerDelegate
  // The tab strip's `+`: a "New view for <subject>" group over the views the
  // selection accepts, then an "Empty" group of the ones that open with no
  // selection at all (docs/product/ui-mockups/screens/shell-chrome.html).
  virtual void OnShowNewViewMenu(const scada::aui::Point& point) override;
  virtual void OnShowTabPopupMenu(OpenedView& view,
                                  const scada::aui::Point& point) override;
  // Both re-derive the rail marker: closing a pane by hand or activating a
  // different one changes which mode the sidebar is actually showing.
  virtual void OnViewClosed(OpenedView& view) override;
  virtual void OnActiveViewChanged(OpenedView* view) override;

  // BaseMainWindow
  virtual void OpenPage(const Page& page) override;

  virtual bool IsViewShown(const OpenedView& view) const override;

  // QObject. Watches the views' widgets come on screen and leave it.
  bool eventFilter(QObject* watched, QEvent* event) override;

  // QWidget
  virtual void closeEvent(QCloseEvent* event) override;

 private:
  MainWindow(MainWindowContext&& context,
             std::shared_ptr<DialogServiceImplQt> dialog_service);

  // Asks each view holding pending changes in turn, fronting it first, and
  // completes true when none of them answered Cancel. `self` rather than
  // `this`: the window can be destroyed while a prompt is up. A second call
  // while one is running completes false at once rather than stacking prompts.
  static Awaitable<bool> ResolveAllPendingChanges(QPointer<MainWindow> self);

  // ResolveAllPendingChanges (backlog 1073), then closes the window again if it
  // succeeded. Runs detached from closeEvent, which has already ignored the
  // event.
  static Awaitable<void> ResolvePendingChangesThenClose(
      QPointer<MainWindow> self);

  void CreateMenuBar();
  void CreateStatusBar();
  // The top context bar: the command/search field and alarm state.
  void CreateContextBar();
  // Re-derives the context bar's breadcrumb: page → active view → selected
  // object. Cheap and idempotent, so it is called from every hook that can move
  // any of the three rather than trying to work out which one moved.
  void RefreshBreadcrumb();
  // The left activity rail (backlog 1.1): selects which panes occupy the
  // left sidebar. It never opens a workspace tab and never switches the page.
  void CreateActivityBar();
  // The right Inspector dock (backlog 2.6): reflects the active view's
  // selection — identity, live value, control action.
  // Why the selection-scoped control command is unavailable, for the
  // Inspector's disabled Control button. Empty when nothing is selected.
  QString ControlUnavailableReason();
  void CreateInspectorPanel();
  // The active view's plotted-series model, or null for a view that plots
  // nothing (every view but the chart). Resolved per call rather than cached:
  // a view can close between a click and its handler.
  SeriesModel* ActiveSeriesModel();
  // That model read out for the Inspector's series section, or nullopt when
  // there is no series to describe.
  std::optional<InspectorSeriesView> ActiveSeriesView();
  // The CATEGORY_OPEN selection commands the current selection accepts, in
  // registration order, for the Inspector's Open section. Availability is not
  // uniform — two of the seven additionally need a connected item — so a short
  // list is the healthy case, and an empty one (nothing selected) hides the
  // section. See docs/product/ui-mockups/authoring.md 4b "Opening a view".
  std::vector<InspectorOpenAction> OpenViewActions();
  // The current selection's display title, for a surface that has to name its
  // subject. Empty when nothing is selected.
  QString SelectionSubjectTitle();
  // The menu contributions that open a view with no selection -- the "Empty"
  // group of the tab strip's `+`. Derived from the registry rather than listed:
  // a contribution under the Graph or Table menu whose command id is a
  // registered WINDOW id is one that opens a view, which is what makes it an
  // empty-view opener. `Group Table` sits in the same menu and is not one,
  // because it is a selection command over the parent group.
  std::vector<MenuContribution> EmptyViewCommands();
  // Builds one dock per panel the feature modules registered, tabified onto
  // the Inspector in registration order.
  void CreateSelectionPanels();
  // Runs a registered command through the shell's command resolution, doing
  // nothing when it does not resolve or is disabled. The rail's pages, its
  // pinned utilities and the page context menu all reach their commands this
  // way, so none of them can drift from what the menus and the Ctrl-K palette
  // do.
  void ExecuteShellCommand(unsigned command_id);

 public:
  // MainWindowInterface — raises the Settings overlay over this window,
  // creating it on first use. See `SettingsPanel`.
  //
  // Public for the screenshot generator, which opens the surface the way the
  // menu item and the rail utility do rather than constructing a panel of its
  // own — a capture that assembled its own form would document a surface the
  // client does not ship.
  void ShowSettings() override;

 private:
  // The height the Settings overlay must leave for the status strip, or 0 when
  // the strip is switched off. Re-measured rather than cached: `Status Bar` is
  // a row on that very surface.
  int StatusStripInset() const;

 public:
  // The shell's menu model. Exposed for the screenshot generator for the same
  // reason.
  scada::aui::MenuModel* main_menu_model() SCADA_LIFETIME_BOUND {
    return main_menu_model_.get();
  }

 private:
  // Re-derives the pinned-utility marker from the active view. A utility opens
  // a view in the current page rather than owning shell state, so the marker
  // is a projection of what the workspace is showing, like the mode marker.
  void RefreshUtilityMarker();
  // Opens an address-space tag (from the palette) in a table view.
  void OpenTag(const scada::NodeId& node_id, const std::u16string& title);
  // Opens the Ctrl-K command palette over every registered command, optionally
  // seeded with `initial_text` (type-to-search from the context-bar field).
  void ShowCommandPalette(const QString& initial_text = QString());

  std::unique_ptr<ViewManager> view_manager_;

  const std::shared_ptr<DialogServiceImplQt> shared_dialog_service_;
  DialogServiceImplQt& dialog_service_ = *shared_dialog_service_;

  std::unique_ptr<scada::aui::MenuModel> main_menu_model_;

  std::unique_ptr<ProgressController> progress_controller_;

  // The Settings overlay, created on first use and kept afterwards so reopening
  // it is instant and so it keeps the operator's search text and scope tab.
  // Parented to this window and raised over everything below the status strip;
  // it is never in a layout, so it disturbs nothing it covers.
  SettingsPanel* settings_panel_ = nullptr;

  // Top context bar: breadcrumb, command field and alarm state. See
  // ContextBar.
  ContextBar* context_bar_ = nullptr;
  // Holds the bar to the right of the sidebar.
  ContextBarDock* context_bar_dock_ = nullptr;
  // Drives the bar's alarm-state cluster (AlarmStateCluster) from the
  // status-bar model's counts.
  boost::signals2::scoped_connection context_bar_connection_;

  // Left activity rail. Selects the sidebar's pane mode.
  ActivityBar* activity_bar_ = nullptr;
  // The rail's pages group: its buttons, reordering and per-page context
  // menu. Built with the rail, so null until CreateActivityBar has run.
  std::unique_ptr<RailPagesController> rail_pages_;
  // The rail's pinned utilities (Settings, Users) and their marker. Built with
  // the rail, so null until CreateActivityBar has run.
  std::unique_ptr<RailUtilitiesController> rail_utilities_;
  // The catalog's keyboard shortcuts (Copy, Paste, Delete), window-wide.
  std::unique_ptr<CommandShortcuts> command_shortcuts_;
  // The sidebar's mode policy, and the adapter it drives this window through.
  // Built with the rail, so both are null until CreateActivityBar has run.
  class PaneModeHostImpl;
  std::unique_ptr<PaneModeHostImpl> pane_mode_host_;
  std::unique_ptr<PaneModeController> pane_modes_;
  // Mirrors the last state asked for through SetWindowFlashing.
  bool window_flashing_ = false;

  // ResolveAllPendingChanges is running; a second request (a close, a page
  // switch, a sign-out) while its prompt is up must not start another.
  bool resolving_pending_changes_ = false;
  // How many times the taskbar alert was raised; Qt offers no way to read the
  // alert state back, so this is what a test can observe.
  int window_alert_count_ = 0;
  // Empty in the shipping client; set only by the screenshot generator. See
  // SetPopupMenuInterceptor.
  PopupMenuInterceptor popup_menu_interceptor_;

  // Right Inspector dock. Updated from OnSelectionChanged with the
  // active view's SelectionModel.
  InspectorPanel* inspector_ = nullptr;
  // The Inspector's host dock, kept so the Device-diagnostics dock can tabify
  // onto it.
  QDockWidget* inspector_dock_ = nullptr;
  // Shows that dock while something is selected.
  std::unique_ptr<InspectorVisibility> inspector_visibility_;

  // The right dock's specialist panels, contributed by feature modules
  // through the SelectionPanelRegistry. Each is fed every selection change and
  // decides for itself which selections it shows.
  std::vector<std::unique_ptr<SelectionPanel>> selection_panels_;
  // Each panel's section in the Inspector, by the same index; -1 for none.
  std::vector<int> selection_panel_sections_;

  // The Ctrl-K palette and the tag index behind its tag search.
  std::unique_ptr<CommandPaletteLauncher> palette_;

  boost::signals2::scoped_connection change_profile_connection_;
};
