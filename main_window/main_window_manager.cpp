#include "main_window/main_window_manager.h"

#include "base/check.h"
#include "main_window/main_window.h"
#include "profile/profile.h"

#include <QGuiApplication>
#include <QThread>

#include <chrono>
#include <ranges>
#include <utility>

using namespace std::chrono_literals;

MainWindowManager::MainWindowManager(MainWindowManagerContext&& context)
    : MainWindowManagerContext{std::move(context)} {
  delete_closed_timer_.setSingleShot(true);
  QObject::connect(&delete_closed_timer_, &QTimer::timeout,
                   [this] { DeleteClosedWindows(); });
}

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

MainWindowManager::~MainWindowManager() {}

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

void MainWindowManager::DeleteClosedWindows() {
  // A menu or dialog that runs a loop of its own has a closed window's code
  // below it on the stack. This is why QObject::deleteLater() will not do: that
  // same loop would delete the window. A drag on Windows runs the system's own
  // loop, which Qt does not count, with a button held.
  if (QThread::currentThread()->loopLevel() > 1 ||
      QGuiApplication::mouseButtons() != Qt::NoButton) {
    delete_closed_timer_.start(100ms);
    return;
  }
  // Moved out first: a window that goes may close another.
  std::exchange(closed_windows_, {}).clear();
}

void MainWindowManager::OnMainWindowClosed(int window_id) {
  auto i = main_windows_.find(window_id);
  scada::base::Check(i != main_windows_.end());
  if (i == main_windows_.end()) {
    return;
  }

  // Called from the window's own close event, so it is deleted later.
  closed_windows_.push_back(std::move(i->second));
  main_windows_.erase(i);
  delete_closed_timer_.start(0ms);

  if (main_windows_.empty()) {
    quit_handler_();

  } else {
    profile_.main_windows.erase(window_id);
  }
}