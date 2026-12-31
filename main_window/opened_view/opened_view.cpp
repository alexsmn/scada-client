#include "main_window/opened_view/opened_view.h"

#include "aui/translation.h"
#include "base/any_executor.h"
#include "base/awaitable.h"
#include "base/check.h"
#include "base/relative_time_range.h"
#include "base/utf_convert.h"
#include "controller/command_handler.h"
#include "controller/controller.h"
#include "controller/selection_model.h"
#include "controller/time_model.h"
#include "controller/window_info.h"
#include "export/export_model.h"
#include "export/image_export_model.h"
#include "main_window/main_window.h"
#include "main_window/window_definition_builder.h"
#include "net/net_executor_adapter.h"
#include "print/service/print_header.h"
#include "print/service/print_util.h"
#include "resources/common_resources.h"

#if defined(UI_QT)
#include <QWidget>
#endif

namespace {

// The window definition item that keeps OpenedView::auto_shown().
constexpr char kAutoShownItem[] = "AutoShown";

}  // namespace

OpenedView::OpenedView(OpenedViewContext&& context)
    : OpenedViewContext{std::move(context)} {}

OpenedView::~OpenedView() {}

std::expected<void, std::string> OpenedView::Init() {
  scada::base::Check(controller_factory_);
  controller_ =
      controller_factory_(window_info_.command_id, *this, dialog_service_);
  if (!controller_) {
    return std::unexpected{"View type not found"};
  }

  title_ = user_title_ = window_def_.title;
  auto_shown_ = window_def_.FindItem(kAutoShownItem) != nullptr;

  view_ = controller_->Init(window_def_);
  if (!view_) {
    return std::unexpected{"Can't create widget"};
  }

  //  image_ =
  //  ui::ResourceBundle::GetSharedInstance().GetNamedImage(window_info_.type);
  return {};
}

void OpenedView::Activate() {
  if (main_window_)
    main_window_->ActivateView(*this);
}

void OpenedView::SetWindowTitle(std::u16string_view title) {
  scada::base::Check(!window_info().is_pane());

  if (user_title_ != title) {
    user_title_.assign(title.data(), title.size());
    UpdateTitle();
  }
}

std::u16string OpenedView::GetWindowTitle() const {
  // WindowInfo::title is stored as an English literal in the source; run it
  // through Translate() so localized builds show the translated title.
  auto translated_info_title = [this] {
    return Translate(
        UtfConvert<char>(std::u16string_view{window_info().title}));
  };

  // don't allow custom titles for predefined windows
  if (window_info().is_pane())
    return translated_info_title();

  if (!user_title_.empty())
    return user_title_;

  if (!title_.empty())
    return title_;

  return translated_info_title();
}

std::u16string OpenedView::GetDisplayTitle() const {
  std::u16string title = GetWindowTitle();
  if (working_)
    title += u" [" + Translate("Loading") + u"]";
  return title;
}

void OpenedView::UpdateTitle() {
  scada::base::Check(main_window_);
  main_window_->OnViewTitleUpdated(*this, GetDisplayTitle());
}

void OpenedView::Close() {
  scada::base::Check(main_window_);
  main_window_->CloseView(*this);
}

bool OpenedView::HasPendingChanges() const {
  return controller_ && controller_->HasPendingChanges();
}

Awaitable<bool> OpenedView::ResolvePendingChanges() {
  if (!HasPendingChanges())
    co_return true;
  // Nothing of `this` after this await: the view may be gone when it resumes.
  co_return co_await controller_->ResolvePendingChanges();
}

void OpenedView::RequestClose(std::function<void()> close) {
  if (!close)
    close = [this] { Close(); };

  if (!HasPendingChanges()) {
    close();
    return;
  }

  // The prompt is already up; a second click must not stack a second one.
  if (resolving_close_)
    return;
  resolving_close_ = true;

  CoSpawn(executor_,
          [this, alive = GetLifetimeRef(),
           close = std::move(close)]() -> Awaitable<void> {
            bool may_close = false;
            try {
              may_close = co_await ResolvePendingChanges();
            } catch (...) {
              // A prompt that fails to run keeps the view and its edits: losing
              // them silently is the defect this guards against.
              may_close = false;
            }
            if (alive.canceled())
              co_return;
            resolving_close_ = false;
            if (may_close)
              close();
          });
}

void OpenedView::SetModified(bool modified) {
  // Deliberately nothing: the flag used to be stored here and consulted by
  // nobody — no close prompt, no title marker. Views keep calling this through
  // ControllerDelegate so the contract survives; storing the bit again is the
  // first step of whichever feature eventually reads it, not a fix on its own.
}

ContentsModel* OpenedView::GetContents() {
  return controller_->GetContentsModel();
}

void OpenedView::Select(const scada::NodeId& node_id) {
  controller_->ShowContainedItem(node_id);
}

void OpenedView::SetWorking(bool working) {
  if (working == working_)
    return;
  working_ = working;
  // The controller reports its initial state from inside Init, before the
  // view is registered with any main window; the view manager then reads
  // GetDisplayTitle() when it adds the view. Headless hosts have no main
  // window at all.
  if (main_window_)
    UpdateTitle();
}

void OpenedView::SetTitle(std::u16string_view title) {
  scada::base::Check(!window_info().is_pane());
  if (title_ != title) {
    title_.assign(title.data(), title.size());
    UpdateTitle();
  }
}

CommandHandler* OpenedView::ResolveViewCommand(unsigned command_id) {
  // Headless hosts (tests, the screenshot generator's standalone captures) run
  // views without a main window; they offer no shell commands.
  return main_window_ ? main_window().ResolveViewCommand(command_id) : nullptr;
}

WindowDefinition OpenedView::Save() {
  window_def_.Clear();
  window_def_.title = user_title_;
  controller_->Save(window_def_);
  if (auto_shown_)
    window_def_.AddItem(kAutoShownItem);

  SetModified(false);

  return window_def_;
}

void OpenedView::OpenView(const WindowDefinition& def) {
  scada::base::Check(main_window_);
  // Neither this view nor its window has to outlive the wait for the executor.
  CoSpawn(executor_,
          [main_window = main_window_->GetRef(), def]() -> Awaitable<void> {
            if (MainWindowInterface* window = main_window.get())
              co_await window->OpenView(def, /*activate=*/true);
          });
}

void OpenedView::ExecuteDefaultNodeCommand(const NodeRef& node) {
  default_node_command_handler_(node);
}

bool OpenedView::IsActiveView() const {
  return main_window_ && main_window_->active_view() == this;
}

ContentsModel* OpenedView::GetActiveContentsModel() {
  OpenedView* view = main_window_ ? main_window_->active_data_view() : nullptr;
  return view ? view->controller().GetContentsModel() : nullptr;
}

boost::signals2::scoped_connection OpenedView::SubscribeContentsChanged(
    const ContentsChangedCallback& callback) {
  return main_window_->SubscribeContentsChanged(callback);
}

boost::signals2::scoped_connection OpenedView::SubscribeContainedItemChanged(
    const ContainedItemChangedCallback& callback) {
  return main_window_->SubscribeContainedItemChanged(callback);
}

void OpenedView::Print(PrintService& print_service) {
  auto* export_model = controller_->GetExportModel();
  auto* image_export_model = controller_->GetImageExportModel();
  if (!export_model && !image_export_model)
    return;

  // The period comes from the view's own time model where it has one, so the
  // printout says what it covers (backlog 875).
  std::optional<scada::TimeRange> period;
  const scada::Time now = scada::Now();
  if (auto* time_model = controller_->GetTimeModel())
    period = time_model->GetShownTimeRange(now);

  // A picture view (the graph) prints as one scaled page (backlog 874), even
  // when it also exports its values as a table for CSV and Excel.
  if (image_export_model) {
    ::Print(print_service, *image_export_model,
            MakePrintHeader(GetWindowTitle(), period,
                            image_export_model->GetExportDescription(), now));
    return;
  }

  const PrintHeader header = MakePrintHeader(
      GetWindowTitle(), period, export_model->GetExportDescription(), now);

  auto export_data = export_model->GetExportData();
  std::visit([&print_service,
              &header](auto& data) { ::Print(print_service, data, header); },
             export_data);
}

void OpenedView::Focus() {
  Activate();
}

void OpenedView::RevealInspector() {
  if (main_window_)
    main_window_->RevealInspector();
}

void OpenedView::OnShowsCurrentAlarmsChanged() {
  // A controller may report from inside Init, before the view is registered;
  // the window looks at every view again once it is.
  if (main_window_)
    main_window_->ScheduleEventsPaneUpdate();
}

void OpenedView::ShowPopupMenu(scada::aui::MenuModel* merge_menu,
                               const scada::aui::Point& point,
                               bool right_click) {
  Activate();

  // A caller-supplied `merge_menu` carries the view's own commands; the shell
  // always appends the generic context menu built from the active view's
  // registered actions. Callers without a menu model get that generic menu
  // alone (what the legacy Windows-only `IDR_ITEM_POPUP` resource menu, a bare
  // `<Item>` placeholder, expanded to).
  popup_menu_handler_(merge_menu, point, right_click);
}

Awaitable<WindowDefinition> OpenedView::GetOpenWindowDefinition(
    const WindowInfo* window_info) const {
  if (auto open_context = controller_->GetOpenContext();
      open_context.has_value()) {
    co_return co_await MakeWindowDefinitionAsync(executor_, window_info,
                                                 *open_context);
  }

  const SelectionModel* selection = controller_->GetSelectionModel();
  if (!selection) {
    co_return WindowDefinition{*window_info};
  }
  // cppcheck-suppress nullPointerRedundantCheck
  const SelectionModel& selected = *selection;

  if (selected.multiple()) {
    const std::u16string& title = selected.GetTitle();
    const NodeIdSet& node_ids = selected.GetMultipleNodeIds();
    co_return MakeWindowDefinition(window_info,
                                   {node_ids.begin(), node_ids.end()}, title);
  }

  if (!selected.node() && selected.timed_data().connected()) {
    const std::string& formula = selected.timed_data().formula();
    co_return MakeWindowDefinition(window_info, formula);
  }

  co_return co_await MakeWindowDefinitionAsync(executor_, window_info,
                                               selected.node(), true);
}
