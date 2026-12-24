#include "main_window/pages/page_switcher.h"

#include "aui/dialog_service.h"
#include "aui/show_message_box.h"
#include "aui/translation.h"
#include "base/awaitable.h"
#include "base/u16format.h"
#include "main_window/main_window_interface.h"
#include "main_window/main_window_manager.h"
#include "main_window/page_icons.h"
#include "profile/profile.h"

#include <algorithm>
#include <ranges>

PageSwitcher::PageSwitcher(PageSwitcherContext&& context)
    : PageSwitcherContext{std::move(context)} {}

PageSwitcher::~PageSwitcher() {}

std::vector<PageEntry> PageSwitcher::ListPages() const {
  const int current_page_id = main_window_.GetCurrentPage().id;

  std::vector<PageEntry> entries;
  entries.reserve(profile_.pages.size());
  for (const auto& [page_id, page] : profile_.pages) {
    const bool current = page_id == current_page_id;
    entries.push_back(PageEntry{
        // GetTitle() rather than the raw `title` field: a page saved without
        // an explicit title still has to name itself in the list.
        .page_id = page_id,
        .title = page.GetTitle(),
        .current = current,
        .opened_elsewhere =
            !current && main_window_manager_.IsPageOpened(page_id),
        .order = page.order,
        .icon = page.icon});
  }

  // Unordered pages (order == 0) sort last, by id, so a profile written before
  // reordering existed keeps the order it always had.
  std::ranges::stable_sort(entries, [](const PageEntry& a, const PageEntry& b) {
    const bool a_ordered = a.order != 0;
    const bool b_ordered = b.order != 0;
    if (a_ordered != b_ordered)
      return a_ordered;
    if (a.order != b.order)
      return a.order < b.order;
    return a.page_id < b.page_id;
  });

  return entries;
}

void PageSwitcher::ReorderPage(int page_id, int new_index) {
  std::vector<PageEntry> entries = ListPages();

  const auto moved = std::ranges::find(entries, page_id, &PageEntry::page_id);
  if (moved == entries.end())
    return;

  const int old_index = static_cast<int>(moved - entries.begin());
  new_index = std::clamp(new_index, 0, static_cast<int>(entries.size()) - 1);
  if (new_index == old_index)
    return;

  const PageEntry entry = *moved;
  entries.erase(moved);
  entries.insert(entries.begin() + new_index, entry);

  // Renumber densely from 1: order 0 means "unordered", so every page has to
  // pick up a real position once the operator has expressed one.
  for (std::size_t index = 0; index < entries.size(); ++index) {
    auto page = profile_.pages.find(entries[index].page_id);
    if (page != profile_.pages.end())
      page->second.order = static_cast<int>(index) + 1;
  }

  profile_.NotifyChange();
}

void PageSwitcher::SetPageIcon(int page_id, std::string_view key) {
  auto page = profile_.pages.find(page_id);
  if (page == profile_.pages.end())
    return;

  // Empty clears the icon; anything else has to be a key this build can draw.
  if (!key.empty() && !IsPageIconKey(key))
    return;

  if (page->second.icon == key)
    return;

  page->second.icon = std::string{key};
  profile_.NotifyChange();
}

void PageSwitcher::ActivatePage(int page_id) {
  if (!profile_.pages.contains(page_id))
    return;

  const Page& current_page = main_window_.GetCurrentPage();
  const bool revert = page_id == current_page.id;
  if (!revert) {
    // Don't allow to open same page in different windows. Refused before any
    // staged-edits prompt, so the operator is not asked about edits for a
    // switch that cannot happen.
    if (main_window_manager_.IsPageOpened(page_id)) {
      ShowMessageBox(executor_, dialog_service_,
                     Translate("The specified page is open in another window."),
                     /*title=*/{}, MessageBoxMode::Info);
      return;
    }
    CoSpawn(executor_, cancelation_,
            [this, page_id, cancelation = cancelation_.ref()] {
              return SwitchToPageAsync(page_id, false, cancelation);
            });
    return;
  }

  // Re-activating the open page means "throw away my unsaved layout changes",
  // which is destructive enough to confirm.
  std::u16string message =
      u16format(Translate("Return to saved page {}?"), current_page.GetTitle());
  CoSpawn(executor_, cancelation_,
          [this, page_id, message = std::move(message),
           cancelation = cancelation_.ref(),
           main_window = main_window_.GetRef()]() -> Awaitable<void> {
            auto message_box_result = co_await dialog_service_.RunMessageBox(
                // Default No: Yes discards the layout changes (backlog 1099).
                message, {}, MessageBoxMode::QuestionYesNoDefaultNo);
            // The window can close under the prompt. That destroys this, or,
            // for a window that outlives its close, only turns the reference
            // null.
            if (cancelation.canceled() || !main_window.get())
              co_return;
            if (message_box_result == MessageBoxResult::Yes)
              co_await SwitchToPageAsync(page_id, true, cancelation);
            co_return;
          });
}

Awaitable<void> PageSwitcher::SwitchToPageAsync(int page_id,
                                                bool revert,
                                                CancelationRef cancelation) {
  // Opening a page closes every view of the current one, and the Properties
  // window's staged edits with it, so they are settled first (backlog 1077).
  const MainWindowRef main_window = main_window_.GetRef();
  const bool resolved = co_await main_window_.ResolvePendingChanges();
  if (cancelation.canceled() || !main_window.get() || !resolved)
    co_return;

  // The prompts may have stayed up a while: the page can have been deleted, or
  // opened in another window, meanwhile. Looked up again rather than held.
  auto i = profile_.pages.find(page_id);
  if (i == profile_.pages.end())
    co_return;
  if (!revert && main_window_manager_.IsPageOpened(page_id))
    co_return;

  if (!revert)
    main_window_.SaveCurrentPage();

  main_window_.OpenPage(i->second);
}
