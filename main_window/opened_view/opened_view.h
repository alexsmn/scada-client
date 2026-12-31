#pragma once

#include "base/any_executor.h"
#include "base/check.h"
#include "base/lifetime.h"

#include "aui/types.h"
#include "controller/command_handler.h"
#include "controller/controller_delegate.h"
#include "controller/controller_factory.h"
#include "main_window/opened_view/opened_view_interface.h"
#include "profile/window_definition.h"

#include <expected>
#include <functional>
#include <memory>
#include <string>

class CommandHandler;
class ContentsModel;
class Controller;
class DialogService;
class MainWindow;
class WindowDefinition;
class PrintService;
struct WindowInfo;

using PopupMenuHandler = std::function<void(scada::aui::MenuModel* merge_menu,
                                            const scada::aui::Point& point,
                                            bool right_click)>;

using DefaultNodeCommandHandler = std::function<void(const NodeRef& node)>;

struct OpenedViewContext {
  const AnyExecutor executor_;
  MainWindow* main_window_ = nullptr;
  const WindowInfo& window_info_;
  WindowDefinition& window_def_;
  DialogService& dialog_service_;
  const ControllerFactory controller_factory_;
  const PopupMenuHandler popup_menu_handler_;
  const DefaultNodeCommandHandler default_node_command_handler_;
};

class OpenedView final : private OpenedViewContext,
                         private ControllerDelegate,
                         public OpenedViewInterface {
 public:
  explicit OpenedView(OpenedViewContext&& context);
  virtual ~OpenedView();

  // Creates the controller and its widget. The error says why there is no view
  // to show; the object can only be destroyed then.
  [[nodiscard]] std::expected<void, std::string> Init();

  Controller& controller() {
    scada::base::Check(controller_);
    return *controller_;
  }
  const WindowInfo& window_info() const SCADA_LIFETIME_BOUND {
    return window_info_;
  }
  const WindowInfo& GetWindowInfo() const override { return window_info_; }
  WindowDefinition& window_def() { return window_def_; }
  int window_id() const { return window_def_.id; }
  MainWindow& main_window() const {
    scada::base::Check(main_window_);
    return *main_window_;
  }
  bool locked() const { return locked_; }

  UiView* view() const { return view_.get(); }
  UiView* ReleaseView() { return view_.release(); }

  // True for a pane the shell opened by itself, which it may therefore close
  // by itself (BaseMainWindow::UpdateEventsPane). A pane the operator opened
  // is theirs. Saved with the page, so a reopened page still knows which it is.
  bool auto_shown() const { return auto_shown_; }
  void set_auto_shown(bool auto_shown) { auto_shown_ = auto_shown; }

  void Print(PrintService& print_service);

  void Activate();
  void Select(const scada::NodeId& node_id) override;
  ContentsModel* GetContents() override;
  void SetWindowTitle(std::u16string_view title) override;
  WindowDefinition Save() override;
  std::u16string GetWindowTitle() const override;
  // The tab or dock title as shown: GetWindowTitle() plus the "[Loading]"
  // marker while the controller reports it is working.
  std::u16string GetDisplayTitle() const;
  virtual void Close() override;

  // True while the controller holds changes the operator has not written
  // (Controller::HasPendingChanges).
  bool HasPendingChanges() const;

  // Lets the controller settle its pending changes (usually by asking the
  // operator); resolves true when the view may close. The view may be
  // destroyed while this is suspended, so it touches nothing after the await.
  Awaitable<bool> ResolvePendingChanges();

  // An operator-requested close (the tab's close button, «Закрыть»). With
  // nothing pending, runs `close` now; otherwise asks the controller first
  // and runs `close` only if it agrees and the view still exists. A second
  // request while the first is asking is ignored. `close` defaults to
  // Close(). Programmatic closes (the node was deleted, the page is closing)
  // keep calling Close() directly.
  void RequestClose(std::function<void()> close = {});

  // ControllerDelegate
  // TODO: Move to private.
  virtual void SetModified(bool modified) override;
  virtual void SetWorking(bool working) override;

  Awaitable<WindowDefinition> GetOpenWindowDefinition(
      const WindowInfo* window_info) const override;

  std::unique_ptr<CommandHandler> commands;

 private:
  void UpdateTitle();

  // ControllerDelegate
  virtual void SetTitle(std::u16string_view) override;
  virtual CommandHandler* ResolveViewCommand(unsigned command_id) override;
  virtual bool IsActiveView() const override;
  virtual void ShowPopupMenu(scada::aui::MenuModel* merge_menu,
                             const scada::aui::Point& point,
                             bool right_click) override;
  virtual void OpenView(const WindowDefinition& def) override;
  virtual void ExecuteDefaultNodeCommand(const NodeRef& node) override;
  virtual ContentsModel* GetActiveContentsModel() override;
  [[nodiscard]] virtual boost::signals2::scoped_connection
  SubscribeContentsChanged(const ContentsChangedCallback& callback) override;
  [[nodiscard]] virtual boost::signals2::scoped_connection
  SubscribeContainedItemChanged(
      const ContainedItemChangedCallback& callback) override;
  virtual void Focus() override;
  virtual void RevealInspector() override;
  virtual void OnShowsCurrentAlarmsChanged() override;

  std::unique_ptr<Controller> controller_;

  std::u16string title_;

  // Reported by the controller through SetWorking; shown as a title marker.
  bool working_ = false;

  std::unique_ptr<UiView> view_;

  // TODO: Next members should be out of this class.

  std::u16string user_title_;
  // Window is locked for adding of new items.
  bool locked_ = false;

  bool auto_shown_ = false;

  // RequestClose is waiting on ResolvePendingChanges.
  bool resolving_close_ = false;
};
