#pragma once

#include "base/awaitable.h"

#include <memory>
#include <string_view>
#include <utility>
#include <vector>

class MainWindowInterface;
class OpenedViewInterface;
class Page;
class WindowDefinition;

// A main window that may close while a coroutine waits. Take one from
// MainWindowInterface::GetRef() before the first `co_await`, and call get()
// again after each one: it answers null once the window has closed.
//
// Not a std::weak_ptr on purpose: a locked pointer kept across an await would
// hold the window's token alive and hide the close from every later check.
class MainWindowRef {
 public:
  // The window, or null when it has closed. Do not keep it across an await.
  [[nodiscard]] MainWindowInterface* get() const {
    return token_.expired() ? nullptr : main_window_;
  }

 private:
  friend class MainWindowInterface;

  MainWindowRef(MainWindowInterface& main_window, std::weak_ptr<void> token)
      : main_window_{&main_window}, token_{std::move(token)} {}

  MainWindowInterface* main_window_;
  std::weak_ptr<void> token_;
};

// A top-level window of the workbench, as the modules and commands see it.
class MainWindowInterface {
 public:
  // A reference that turns null when this window closes.
  [[nodiscard]] MainWindowRef GetRef() { return MainWindowRef{*this, token_}; }

  [[nodiscard]] virtual int GetMainWindowId() const = 0;

  // Pages.

  [[nodiscard]] virtual const Page& GetCurrentPage() const = 0;
  virtual void OpenPage(const Page& page) = 0;
  virtual void SetCurrentPageTitle(std::u16string_view title) = 0;
  virtual void SaveCurrentPage() = 0;
  virtual void DeleteCurrentPage() = 0;

  // Staged edits.

  // Puts each view holding staged edits (the Properties form's) to the
  // operator in turn, fronting it first. Anything that closes views wholesale
  // -- switching, reverting or deleting a page, signing out -- runs this first
  // (backlog 1077), as closing the window does (backlog 1073).
  //
  // Completes true when nothing is staged any more, each view having applied
  // or discarded its edits; false when the operator cancelled, a prompt failed,
  // another resolution was already running, or the window went away meanwhile.
  // On false the caller leaves every view open. Defaulted so a test double
  // with no views need not override it.
  virtual Awaitable<bool> ResolvePendingChanges() { co_return true; }

  // Views.

  [[nodiscard]] virtual OpenedViewInterface* GetActiveView() const = 0;
  [[nodiscard]] virtual OpenedViewInterface* GetActiveDataView() const = 0;
  virtual void ActivateView(const OpenedViewInterface& view) = 0;

  [[nodiscard]] virtual std::vector<OpenedViewInterface*> GetOpenedViews()
      const = 0;

  // Opens a view, first refreshing its file from the server when the
  // definition names one. Completes with null when the view cannot be created,
  // and throws when the window has closed, before the call or during the
  // download, so that no caller
  // goes on to use the closed window or its dialog service.
  virtual Awaitable<OpenedViewInterface*> OpenView(
      const WindowDefinition& window_definition,
      bool activate = true) = 0;

  [[nodiscard]] virtual OpenedViewInterface* FindViewByType(
      std::string_view window_type) const = 0;

  // Layout.

  virtual void SplitView(OpenedViewInterface& view, bool vertically) = 0;

  // Whether this window has an Inspector at all. Window > Inspector is offered
  // only where it does. Defaulted, as are the two below, so a shell or test
  // double with no Inspector need not override them.
  [[nodiscard]] virtual bool HasInspector() const { return false; }

  // Whether the Inspector is on screen.
  [[nodiscard]] virtual bool IsInspectorVisible() const { return false; }

  // Shows or hides the Inspector. Closing it from its own title bar is one
  // click, so getting it back must be as cheap: this is what Window >
  // Inspector and its Ctrl+I shortcut run.
  virtual void SetInspectorVisible(bool visible) { (void)visible; }

  // Preferences.

  // Opens the Settings surface over this window. Reached from Settings >
  // Settings... and from the activity rail's pinned Settings utility, which
  // share this one command so the two entry points cannot diverge.
  //
  // A surface rather than a dialog, and an overlay rather than a workspace tab:
  // it covers the whole workbench below the status strip — rail, Explorer,
  // tab strip and the bottom events dock — and closing it puts nothing back,
  // because it moved nothing. See `settings/qt/settings_panel.h`.
  //
  // Defaulted rather than pure so an implementation with no preferences
  // surface — a test double, or a build without the Qt UI config — need not
  // override it.
  virtual void ShowSettings() {}

 protected:
  virtual ~MainWindowInterface() = default;

  // Turns every MainWindowRef null. Called as the window closes, which comes
  // before its destruction.
  void InvalidateRefs() { token_.reset(); }

 private:
  std::shared_ptr<void> token_ = std::make_shared<bool>();
};
