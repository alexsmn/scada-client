#include "main_window/main_window.h"

#include "aui/key_codes.h"
#include "aui/models/menu_model.h"
#include "base/any_executor_dispatch.h"
#include "base/boost_log.h"
#include "base/check.h"
#include "controller/command_manager.h"
#include "controller/command_ui_registry.h"
#include "controller/contents_model.h"
#include "controller/controller.h"
#include "controller/selection_model.h"
#include "controller/series_model.h"
#include "controller/window_info.h"
#include "filesystem/file_manager.h"
#include "main_window/main_window_manager.h"
#include "main_window/opened_view/opened_view.h"
#include "main_window/pages/initial_page.h"
#include "main_window/selection_command_router.h"
#include "main_window/tab_popup_menu.h"
#include "main_window/view_manager.h"
#include "net/net_executor_adapter.h"
#include "profile/profile.h"
#include "resources/common_resources.h"

#if defined(UI_QT)
#include <QGuiApplication>
#endif

#include <algorithm>
#include <stdexcept>

bool BaseMainWindow::g_hide_for_testing = false;
int BaseMainWindow::g_desktop_width_for_testing = 0;
int BaseMainWindow::g_desktop_height_for_testing = 0;

namespace {

Awaitable<OpenedViewInterface*> OpenViewAsync(AnyExecutor executor,
                                              FileManager& file_manager,
                                              ViewManager& view_manager,
                                              BaseMainWindow& main_window,
                                              WindowDefinition window_def,
                                              bool make_active) {
  const MainWindowRef main_window_ref = main_window.GetRef();

  if (!window_def.path.empty()) {
    try {
      co_await file_manager.DownloadFileFromServer(window_def.path);
    } catch (...) {
      // Open the cached/local view definition when the server-side refresh
      // fails. The caller can still work with the last available file.
    }
  }

  // The operator can close the window while the file downloads; a view opened
  // in it now would live on, subscribed, where nobody can see or close it.
  // Thrown rather than returned as null, which callers report to the operator
  // through this window's dialog service.
  if (!main_window_ref.get())
    throw std::runtime_error{"The main window closed while opening a view"};

  const auto* window_info = FindWindowInfoByName(window_def.type);
  OpenedView* after_view = window_info && !window_info->is_pane()
                               ? main_window.active_data_view()
                               : nullptr;
  co_return view_manager.OpenView(window_def, make_active, after_view);
}

}  // namespace

BaseMainWindow::BaseMainWindow(MainWindowContext&& context,
                               DialogService& dialog_service)
    : MainWindowContext{std::move(context)},
      commands_{main_command_router_factory_(*this, dialog_service)},
      context_menu_model_{context_menu_factory_(*this, *commands_)},
      tab_popup_menu_{std::make_unique<TabPopupMenu>(*commands_)} {}

void BaseMainWindow::AttachViewManager(ViewManager& view_manager) {
  view_manager_ = &view_manager;
}

void BaseMainWindow::Init(ViewManager& view_manager) {
  AttachViewManager(view_manager);

  const Page* page = nullptr;
  const auto& pages = profile_.pages;
  if (auto i = profile_.pages.find(GetPrefs().page_id); i != pages.end()) {
    page = &i->second;
  } else if (!pages.empty()) {
    page = main_window_manager_.FindFirstNotOpenedPage();
  }

  if (!page) {
    page = &profile_.AddPage(CreateInitialPage());
  }

  OpenPage(*page);
}

BaseMainWindow::~BaseMainWindow() {}

void BaseMainWindow::CleanupForTesting() {
  active_view_ = nullptr;
  active_data_view_ = nullptr;

  view_manager_->ClosePage();
}

bool BaseMainWindow::IsContextMenuCommandAvailableForTesting(
    unsigned command_id) {
  if (!context_menu_model_) {
    return false;
  }

  context_menu_model_->MenuWillShow();

  auto* model = context_menu_model_.get();
  int index = -1;
  return scada::aui::MenuModel::GetModelAndIndexForCommandId(command_id, &model,
                                                             &index) &&
         model->IsEnabledAt(index);
}

void BaseMainWindow::BeforeClose() {
  InvalidateRefs();

  SaveCurrentPage();

  SetActiveView(nullptr);
  SetActiveDataView(nullptr);

  view_manager_->ClosePage();
}

std::vector<int> BaseMainWindow::GetViewsWithPendingChanges() const {
  std::vector<int> window_ids;
  for (OpenedView* view : view_manager_->views()) {
    if (view->HasPendingChanges())
      window_ids.push_back(view->window_id());
  }
  return window_ids;
}

OpenedView* BaseMainWindow::FindOpenedView(int window_id) const {
  for (OpenedView* view : view_manager_->views()) {
    if (view->window_id() == window_id)
      return view;
  }
  return nullptr;
}

MainWindowDef& BaseMainWindow::GetPrefs() const {
  scada::base::Check(window_id_ != 0);
  return profile_.GetMainWindow(window_id_);
}

void BaseMainWindow::Close() {
  main_window_manager_.CloseMainWindow(window_id_);
}

CommandHandler* BaseMainWindow::ResolveViewCommand(unsigned command_id) {
  // The command contexts a shell surface resolves against — the same list the
  // platform toolbar, the Explorer context menu and the command palette use.
  //
  // **Least specific first**: CommandManager::ResolveHandler walks this list in
  // REVERSE, so Controller beats OpenedView beats Selection beats Global, and
  // the array reads back-to-front from the priority it expresses. That matters
  // because three commands are registered in two contexts at once --
  // ID_OPEN_GRAPH and ID_OPEN_TABLE each carry a global command that opens the
  // view EMPTY as well as a selection command that opens it on the selection --
  // so reading this list front-to-front would predict the opposite behaviour
  // from the one every Open surface actually has. (This comment said "in
  // priority order" until 2026-09-12, which is exactly backwards.)
  static constexpr CommandContextId kShellContexts[] = {
      CommandContextId::Global,
      CommandContextId::Selection,
      CommandContextId::OpenedView,
      CommandContextId::Controller,
  };
  return ResolveCommandHandler(ui_command_registry_.command_manager(),
                               command_id, kShellContexts, *commands_);
}

void BaseMainWindow::SetActiveView(OpenedView* view) {
  if (active_view_ == view) {
    return;
  }

  if (active_view_) {
    if (auto* selection_model =
            active_view_->controller().GetSelectionModel()) {
      selection_model->change_handler = nullptr;
    }
    if (auto* series_model = active_view_->controller().GetSeriesModel()) {
      series_model->change_handler = nullptr;
    }
    selection_command_router_->SetContext(nullptr, nullptr, nullptr, nullptr);
  }

  active_view_ = view;

  if (active_view_) {
    auto* selection_model = active_view_->controller().GetSelectionModel();

    selection_command_router_->SetContext(this, &GetDialogService(),
                                          active_view_, selection_model);

    if (selection_model) {
      selection_model->change_handler = [this] { OnSelectionChanged(); };
    }

    // A view that plots something announces a recolour or a display-flag
    // toggle here, because neither moves the selection — and the Inspector's
    // series section would otherwise go stale until something else did.
    // Same refresh as a selection change: one place reads all the panels.
    if (auto* series_model = active_view_->controller().GetSeriesModel()) {
      series_model->change_handler = [this] { OnSelectionChanged(); };
    }
  }

  if (view && !view->window_info().is_pane()) {
    SetActiveDataView(view);
  }

  OnSelectionChanged();
}

void BaseMainWindow::OpenPane(const WindowInfo& window_info, bool activate) {
  CoSpawn(executor_,
          [main_window = GetRef(), window_def = WindowDefinition(window_info),
           activate]() -> Awaitable<void> {
            if (MainWindowInterface* window = main_window.get())
              co_await window->OpenView(window_def, activate);
          });
}

void BaseMainWindow::OpenPaneSync(const WindowInfo& window_info,
                                  bool activate) {
  // Panes never carry a `path`, so OpenViewAsync's only suspension point
  // (DownloadFileFromServer) is skipped for them and the coroutine is pure
  // overhead. Going straight to the view manager makes the call ordered:
  // opening two panes through OpenPane leaves their dock order at the mercy of
  // executor scheduling, and the view manager tabifies onto whichever dock it
  // finds first.
  view_manager_->OpenView(WindowDefinition{window_info}, activate,
                          /*after_view=*/nullptr);
}

void BaseMainWindow::ClosePane(const WindowInfo& window_info) {
  auto* opened_view = view_manager_->FindViewByType(window_info.name);
  if (opened_view) {
    CloseView(*opened_view);
  }
}

bool BaseMainWindow::AreCurrentAlarmsShown() const {
  return std::ranges::any_of(view_manager_->views(), [this](OpenedView* view) {
    return view->controller().ShowsCurrentAlarms() && IsViewShown(*view);
  });
}

void BaseMainWindow::UpdateEventsPane() {
  if (!has_pending_events_)
    return;

  if (!has_pending_events_() && profile_.event_auto_hide)
    ClosePane(GetWindowInfo(ID_EVENT_VIEW));

  YieldEventsPaneToJournal();
}

void BaseMainWindow::YieldEventsPaneToJournal() {
  current_alarms_shown_ = AreCurrentAlarmsShown();
  if (!profile_.event_auto_show)
    return;

  const auto& window_info = GetWindowInfo(ID_EVENT_VIEW);
  OpenedView* pane = view_manager_->FindViewByType(window_info.name);

  if (*current_alarms_shown_) {
    if (pane && pane->auto_shown())
      CloseView(*pane);
  } else if (!pane && has_pending_events_()) {
    OpenPaneSync(window_info, /*activate=*/false);
    if (OpenedView* opened = view_manager_->FindViewByType(window_info.name))
      opened->set_auto_shown(true);
  }
}

void BaseMainWindow::ScheduleEventsPaneUpdate() {
  if (!has_pending_events_ || events_pane_update_scheduled_)
    return;
  events_pane_update_scheduled_ = true;

  // Later, because the callers are in the middle of switching a tab, closing a
  // view or opening a page, and this may close another view.
  Dispatch(executor_, [this, window = GetRef()] {
    if (!window.get())
      return;
    events_pane_update_scheduled_ = false;
    if (current_alarms_shown_ != AreCurrentAlarmsShown())
      YieldEventsPaneToJournal();
  });
}

void BaseMainWindow::OnActiveViewChanged(OpenedView* opened_view) {
  SetActiveView(opened_view);
}

void BaseMainWindow::SetActiveDataView(OpenedView* view) {
  if (view == active_data_view_)
    return;

  if (active_data_view_) {
    auto* contents = active_data_view_->controller().GetContentsModel();
    if (contents) {
      contents->contents_changed_handler = nullptr;
      contents->contained_item_changed_handler = nullptr;
    }
  }

  active_data_view_ = view;

  {
    bool set = false;
    ContentsModel* contents =
        active_data_view_ ? active_data_view_->controller().GetContentsModel()
                          : nullptr;
    if (contents) {
      contents->contents_changed_handler = [this](const NodeIdSet& item_ids) {
        OnContentsChanged(item_ids);
      };
      contents->contained_item_changed_handler =
          [this](const scada::NodeId& item_id, bool added) {
            OnContainedItemChanged(item_id, added);
          };
      if (!view_manager_->is_closing_page()) {
        OnContentsChanged(contents->GetContainedItems());
        set = true;
      }
    }
    if (!set) {
      OnContentsChanged({});
    }
  }
}

Awaitable<OpenedViewInterface*> BaseMainWindow::OpenView(
    const WindowDefinition& window_def,
    bool make_active) {
  co_return co_await OpenViewAsync(executor_, file_manager_, *view_manager_,
                                   *this, window_def, make_active);
}

void BaseMainWindow::OnViewClosed(OpenedView& view) {
  if (&view == active_data_view_) {
    SetActiveDataView(nullptr);
  }

  ScheduleEventsPaneUpdate();

  BOOST_LOG_TRIVIAL(info) << "Window " << view.window_info().title
                          << " closed.";

  if (view_manager_->is_closing_page()) {
    return;
  }

  view.Save();

  // Don't remove window definition if window is single to allow parameter
  // storing.
  if (view.window_info().is_pane()) {
    view.window_def().visible = false;

  } else {
    // append trash
    auto& trash = profile_.trash;
    trash.AddWindow(view.window_def());
    while (trash.GetWindowCount() > kMaxTrashWindows)
      trash.DeleteWindow(0);

    auto& page = view_manager_->current_page();
    page.DeleteWindow(page.FindWindowDef(view.window_def()));
  }
}

void BaseMainWindow::OpenPage(const Page& page) {
  BOOST_LOG_TRIVIAL(info) << "Open page " << page.id;

  view_manager_->OpenPage(page);

  GetPrefs().page_id = page.id;

  current_alarms_shown_.reset();
  ScheduleEventsPaneUpdate();

  UpdateTitle();

  OnSelectionChanged();
}

// static
void BaseMainWindow::MoveWindowsToTrash(const Page& page, Page& trash) {
  for (int i = 0; i < page.GetWindowCount(); ++i) {
    const WindowDefinition& window = page.GetWindow(i);
    // Panes are not documents: a pane's definition only records its layout.
    const WindowInfo* info = FindWindowInfoByName(window.type);
    if (info && info->is_pane())
      continue;
    trash.AddWindow(window);
  }
  while (trash.GetWindowCount() > kMaxTrashWindows)
    trash.DeleteWindow(0);
}

void BaseMainWindow::DeleteCurrentPage() {
  const int page_id = current_page().id;

  // Close the current page before removing it from the profile so view teardown
  // runs against a still-valid page object.
  view_manager_->ClosePage();

  // The page's windows go to the trash, as a window closed on its own does.
  // Closing a page skips that path (OnViewClosed returns early while the page
  // is closing), so a deleted page's windows were simply gone (backlog 924).
  if (auto i = profile_.pages.find(page_id); i != profile_.pages.end())
    MoveWindowsToTrash(i->second, profile_.trash);

  profile_.pages.erase(page_id);

  // Select first not opened page.
  const Page* select_page = main_window_manager_.FindFirstNotOpenedPage();
  if (!select_page) {
    select_page = &profile_.AddPage(CreateInitialPage());
  }

  OpenPage(*select_page);
}

const Page& BaseMainWindow::current_page() const {
  return view_manager_->current_page();
}

OpenedView* BaseMainWindow::GetActiveView() const {
  return active_view_;
}

OpenedView* BaseMainWindow::GetActiveDataView() const {
  return active_data_view_;
}

OpenedView* BaseMainWindow::FindOpenedViewByFilePath(
    const std::filesystem::path& path) {
  for (auto* opened_view : view_manager_->views()) {
    if (opened_view->window_def().path == path)
      return opened_view;
  }
  return nullptr;
}

OpenedViewInterface* BaseMainWindow::FindViewByType(
    std::string_view window_type) const {
  return view_manager_->FindViewByType(window_type);
}

void BaseMainWindow::SaveCurrentPage() {
  BOOST_LOG_TRIVIAL(info) << "Save page " << view_manager_->current_page().id;

  view_manager_->SavePage();

  auto& pages = profile_.pages;
  pages[view_manager_->current_page().id] = view_manager_->current_page();
}

void BaseMainWindow::OnViewTitleUpdated(OpenedView& view,
                                        const std::u16string& title) {
  view_manager_->SetViewTitle(view, title);
}

void BaseMainWindow::ActivateView(const OpenedViewInterface& view) {
  // TODO: Remove the static cast.
  view_manager_->ActivateView(static_cast<const OpenedView&>(view));
}

void BaseMainWindow::CloseView(OpenedView& view) {
  if (view_manager_->is_closing_page())
    return;

  view_manager_->CloseView(view);
}

void BaseMainWindow::SetCurrentPageTitle(std::u16string_view title) {
  const_cast<Page&>(current_page()).title = title;
  UpdateTitle();
}

boost::signals2::scoped_connection BaseMainWindow::SubscribeContentsChanged(
    const ContentsChangedCallback& callback) {
  return contents_changed_signal_.connect(callback);
}

boost::signals2::scoped_connection
BaseMainWindow::SubscribeContainedItemChanged(
    const ContainedItemChangedCallback& callback) {
  return contained_item_changed_signal_.connect(callback);
}

void BaseMainWindow::OnContentsChanged(
    const std::set<scada::NodeId>& item_ids) {
  contents_changed_signal_(item_ids);
}

void BaseMainWindow::OnContainedItemChanged(const scada::NodeId& item_id,
                                            bool added) {
  contained_item_changed_signal_(item_id, added);
}

void BaseMainWindow::SplitView(OpenedViewInterface& view, bool vertically) {
  // TODO: Remove the static cast.
  view_manager_->SplitView(static_cast<OpenedView&>(view), vertically);
}

void BaseMainWindow::ExecuteDefaultNodeCommand(const NodeRef& node) {
  scada::aui::KeyModifiers key_modifiers{};
#if defined(UI_QT)
  auto modifiers = QGuiApplication::keyboardModifiers();
  if (modifiers & Qt::ShiftModifier) {
    key_modifiers |= scada::aui::ShiftModifier;
  }
  if (modifiers & Qt::ControlModifier) {
    key_modifiers |= scada::aui::ControlModifier;
  }
#elif defined(_WIN32)
  if (::GetAsyncKeyState(VK_SHIFT)) {
    key_modifiers |= scada::aui::ShiftModifier;
  }
  if (::GetAsyncKeyState(VK_CONTROL)) {
    key_modifiers |= scada::aui::ControlModifier;
  }
#endif

  node_command_handler_(
      NodeCommandContext{this, GetDialogService(), node, key_modifiers});
}

const std::list<OpenedView*>& BaseMainWindow::opened_views() const {
  return view_manager_->views();
}

std::vector<OpenedViewInterface*> BaseMainWindow::GetOpenedViews() const {
  const auto& views = opened_views();
  return {views.begin(), views.end()};
}
