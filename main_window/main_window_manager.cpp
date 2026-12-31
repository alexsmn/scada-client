#include "main_window/main_window_manager.h"

#include "base/check.h"
#include "main_window/main_window.h"
#include "profile/profile.h"

#include <ranges>

MainWindowManager::MainWindowManager(MainWindowManagerContext&& context)
    : MainWindowManagerContext{std::move(context)} {}

void MainWindowManager::Init() {
  const auto& window_defs = profile_.main_windows;
  if (window_defs.empty()) {
    auto window_id = profile_.CreateWindowId();
    OpenMainWindow(window_id);
  } else {
    for (const auto& [_, window_def] : window_defs) {
      OpenMainWindow(window_def.id);
    }
  }
}

MainWindowManager::~MainWindowManager() {
  // Those whose turn to be deleted has not come use what this manager's owner
  // is about to destroy.
  for (const QPointer<MainWindow>& window : closed_windows_)
    delete window.data();
}

MainWindow* MainWindowManager::OpenMainWindow(int window_id) {
  if (auto i = main_windows_.find(window_id); i != main_windows_.end()) {
    return i->second.get();
  }

  if (auto window = main_window_factory_(window_id)) {
    auto [it, ok] = main_windows_.try_emplace(window_id, std::move(window));
    return it->second.get();
  }

  return nullptr;
}

void MainWindowManager::CloseMainWindow(int window_id) {
  main_windows_.erase(window_id);

  if (main_windows_.empty())
    quit_handler_();
  else
    profile_.main_windows.erase(window_id);
}

bool MainWindowManager::IsPageOpened(int page_id) const {
  return std::ranges::any_of(
      main_windows_ | std::views::values, [page_id](const auto& main_window) {
        return main_window->GetCurrentPage().id == page_id;
      });
}

Page* MainWindowManager::FindFirstNotOpenedPage() {
  const auto& pages = profile_.pages | std::views::values;
  auto i = std::ranges::find_if(
      pages, [this](const Page& page) { return !IsPageOpened(page.id); });
  return i != pages.end() ? &*i : nullptr;
}

OpenedView* MainWindowManager::FindOpenedViewByFilePath(
    const std::filesystem::path& path) {
  for (const auto& main_window : main_windows_ | std::views::values) {
    if (auto* view = main_window->FindOpenedViewByFilePath(path)) {
      return view;
    }
  }
  return nullptr;
}

MainWindow* MainWindowManager::CreateMainWindow() {
  int window_id = profile_.CreateWindowId();
  return OpenMainWindow(window_id);
}

void MainWindowManager::OnMainWindowClosed(int window_id) {
  auto i = main_windows_.find(window_id);
  scada::base::Check(i != main_windows_.end());
  if (i == main_windows_.end()) {
    return;
  }

  // Called from the window's own close event, so it is deleted later.
  MainWindow* window = i->second.release();
  main_windows_.erase(i);
  std::erase_if(closed_windows_, [](const QPointer<MainWindow>& closed) {
    return closed.isNull();
  });
  closed_windows_.emplace_back(window);
  closed_dialog_services_.push_back(window->ShareDialogService());
  window->deleteLater();

  if (main_windows_.empty()) {
    quit_handler_();

  } else {
    profile_.main_windows.erase(window_id);
  }
}