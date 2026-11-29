#pragma once

#include "base/any_executor.h"
#include "base/awaitable.h"
#include "base/relative_time_range.h"
#include "scada/node_id.h"

#include <functional>
#include <optional>
#include <string>
#include <vector>

class QWidget;
class NodeService;

// Inputs and callbacks for the event-journal filter strip (Qt).
//
// The bar is the discoverable, always-visible surfacing of the journal filters,
// complementing the right-click context menu (`EventMenuModel`). It hosts an
// "Unacknowledged only" toggle, a minimum-severity control, a Period
// selector, an area choice when the caller supplies one (`area_filter`, from
// `MakeEventAreaFilter`), a message search box and a Statistics button. The
// caller gates it
// on the active UX theme and only builds it for the full historical journal
// (where the time range is meaningful), not the docked current-events panel.
//
// The Period selector offers the fixed quick-pick ranges; an arbitrary/custom
// range (via the toolbar or context menu) is still reflected when it matches a
// preset and otherwise leaves the selector unselected.
struct EventFilterBarContext {
  // Async work host (kept for parity with the sidebar; the bar itself runs no
  // async work today).
  AnyExecutor executor;
  NodeService& node_service;

  // Current filter state reflected in the controls.
  // False hides the unacknowledged-only toggle entirely. The audit log sets
  // it: acknowledgement has no meaning for a trail of what happened, so the
  // control would describe the surface as something it is not.
  bool show_unacknowledged_only = true;
  bool unacknowledged_only = false;
  unsigned severity_min = 0;
  unsigned severity_max = 0;
  scada::RelativeTimeRange time_range;
  // The message search box's text.
  std::u16string text_filter;

  // Invoked on user changes. Any callback may be empty.
  std::function<void(bool)> on_unacknowledged_only;
  std::function<void(unsigned)> on_severity_min;
  std::function<void(const scada::RelativeTimeRange&)> on_time_range;
  // Called once typing pauses (kEventSearchDelay), not per keystroke: each
  // call rebuilds the journal, and a month of history is a long rebuild to
  // repeat for every letter. Clearing the box applies at once.
  std::function<void(const std::u16string&)> on_text_filter;
  // Opens the statistics of what the journal shows. Empty hides the button.
  std::function<void()> on_statistics;
  // The area choice, placed after the Period selector under a «Зона» label;
  // the bar takes it over. Null leaves it out (the Audit log).
  QWidget* area_filter = nullptr;
};

// Builds the filter strip. The returned widget owns its controls and invokes
// the callbacks on user changes.
QWidget* MakeEventFilterBar(EventFilterBarContext context);

// How long the search box waits after the last keystroke before filtering.
inline constexpr int kEventSearchDelayMs = 300;

// The fixed period ranges the bar offers, in display order. Mirrors the
// toolbar's quick-pick ranges so a range set there reflects onto a preset.
// Exposed for testing.
const std::vector<scada::RelativeTimeRange>& EventPeriodRanges();

// Index into `EventPeriodRanges()` whose range equals `range`, or -1 when none
// matches (an arbitrary/custom range that has no quick-pick). Exposed for
// testing.
int EventPeriodPresetIndex(const scada::RelativeTimeRange& range);

// A top-level area filterable in the journal: an object grouping (a folder or
// object, not a leaf data item) directly under the address space's DataItems
// root — the same root the object tree browses.
struct EventAreaEntry {
  scada::NodeId node_id;
  std::u16string name;
};

// Enumerates the top-level areas — the immediate object-grouping children of
// the DataItems root, leaf data items excluded — as {node_id, display name}.
// This is exactly what the Area selector lists; the bar populates the dropdown
// from it asynchronously. Exposed so the enumeration can be verified against a
// real NodeService.
Awaitable<std::vector<EventAreaEntry>> BrowseEventAreas(
    NodeService& node_service);
