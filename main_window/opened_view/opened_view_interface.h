#pragma once

#include "base/awaitable.h"
#include "base/cancelation.h"
#include "profile/window_definition.h"

class ContentsModel;
struct WindowInfo;

// An open workspace view, as the modules and commands see it.
class OpenedViewInterface {
 public:
  // Canceled once this view is gone. Whoever holds the view across a `co_await`
  // takes one before it and checks it after.
  [[nodiscard]] CancelationRef GetLifetimeRef() const {
    return lifetime_.ref();
  }

  [[nodiscard]] virtual const WindowInfo& GetWindowInfo() const = 0;

  [[nodiscard]] virtual std::u16string GetWindowTitle() const = 0;

  virtual void SetWindowTitle(std::u16string_view title) = 0;

  // Updates modified flag, and so is not const.
  [[nodiscard]] virtual WindowDefinition Save() = 0;

  [[nodiscard]] virtual ContentsModel* GetContents() = 0;

  virtual void Select(const scada::NodeId& node_id) = 0;

  [[nodiscard]] virtual Awaitable<WindowDefinition> GetOpenWindowDefinition(
      const WindowInfo* window_info) const = 0;

 protected:
  virtual ~OpenedViewInterface() = default;

 private:
  Cancelation lifetime_;
};
