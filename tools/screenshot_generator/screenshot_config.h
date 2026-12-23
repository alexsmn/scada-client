#pragma once

#include <boost/json/value.hpp>

#include "scada/node_id.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

// One cell of a spreadsheet-backed view (`CusTable`), matching a `SheetCell`
// item in a saved `WindowDefinition`. `text` is either a literal label or a
// `"=<formula>"` binding, which is what makes the cell show a live value.
// Coordinates are 1-based, as the profile stores them.
struct SheetCellSpec {
  int row = 0;
  int column = 0;
  std::string text;
  // "left" (default), "center" or "right".
  std::string align;
  // Cell background as `#AARRGGBB`; an alpha of 0 reads as "no colour".
  std::string color;
  // A label cell, drawn from the palette's header role rather than a fill
  // (the sheet's `header` flag, task 696).
  bool header = false;
};

// Configuration for a single main-window view capture. Matches one row
// in the `screenshots:` array of `screenshot_data.json`.
//
// A row carries either `type` or `capture`, never both:
//
//   `type` names a registered `WindowInfo` — the spec becomes a window on the
//   generator's profile page and is grabbed from the opened view.
//
//   `capture` names a standalone capture routine dispatched in the
//   CaptureAllWindows TEST_F, the same way `DialogSpec::kind` is dispatched in
//   `dialog_capture.cpp`. Such a spec never reaches the profile page: most
//   name chrome that has no registered window type at all, and the few that do
//   (the Administration explorer, Roles, the users-admin grid) still need a
//   bespoke fixture, such as an authenticated identity.
struct ScreenshotSpec {
  // Registered window type; empty when `capture` drives this spec.
  std::string window_type;
  // Standalone capture key; empty when `window_type` drives this spec.
  std::string capture;
  std::string filename;
  std::string path;
  // Optional multiple item paths/formulas. Views that hold a list of data
  // items (Table, Watch) seed one row per entry so the capture shows a
  // populated grid instead of an empty view.
  std::vector<std::string> paths;
  // The scheduled report whose stored results a `Summ` window shows; empty for
  // an ordinary summary.
  std::string report;
  // Optional per-item column width, in pixels, for views that store one per
  // data item (Summ, Sheet). 0 leaves the view's own default. The summary's
  // 100 px default truncates a column title down to a fragment of the node's
  // full display path, so a capture whose headers must be readable pins a
  // wider column here rather than shipping elided headers.
  int column_width = 0;
  // Per-column widths, in pixels, for a view that stores them individually
  // (`Sheet`) — entry i sets column i. Use `column_width` when one width fits
  // every column.
  std::vector<int> column_widths;
  // Cells of a spreadsheet-backed view. A `CusTable` capture has nothing to
  // show without them: the view starts as an empty sheet, and its content is
  // whatever the saved window holds.
  std::vector<SheetCellSpec> cells;
  int width = 800;
  int height = 600;
  // Minimum number of grid rows the rendered window must show. 0 disables
  // the check. Set it for grid-backed windows (node tables, transmission)
  // so a data-path regression fails the capture instead of silently saving
  // an empty frame.
  int min_rows = 0;
  // Exact grid row count: additionally catches rows leaking IN from outside
  // the captured scope, not just an empty grid.
  int exact_rows = 0;
  // Minimum number of grid columns the rendered window must show. 0 disables
  // the check. The row-count checks above cannot see a grid whose columns come
  // from the fixture rather than its rows: the summary renders one column per
  // configured data item over a fixed time axis, so it kept its full set of
  // time rows while showing no data at all, and shipped that way.
  int min_columns = 0;
  // Optional: objectName of a child button to click before grabbing (e.g. a
  // subtab), so a capture can show a non-default tab of a multi-tab view.
  std::string click_object;
  // Expand every row of a tree-backed window before grabbing. A collapsed
  // tree captures its folders and hides everything the capture is about.
  bool expand = false;
  // With `expand`, how many levels to open; 0 opens every level. A debug tree
  // opened all the way buries its second top-level branch under the first.
  int expand_depth = 0;
  // How much of the surrounding chrome the capture keeps.
  //
  // A pane captured bare is a rectangle of content with nothing saying what
  // it is or where it lives, and the manual's hand-captured originals all
  // carry the frame: `menu-files.png` is a titled `Файлы` panel, which is what
  // tells a reader the pane is dockable and closable at all. Auditing the two
  // side by side on 2026-09-26 (backlog 39) is what put this here — the docs
  // image and the generated one were called duplicates on the strength of
  // rendering the same view, and they do not show the same thing.
  //
  // `kNone` is the default: most captures are of the content, and chrome
  // around a grid is noise. Set it where the capture's subject IS the pane or
  // where it lives.
  //
  // **`kWindow` cannot give you the OS title bar.** `grab()` renders the Qt
  // widget tree, and the title bar belongs to the window manager — which is
  // why `screenshot_fixture.cpp` says PrintWindow(PW_RENDERFULLCONTENT) was
  // tried for exactly this and abandoned. So a window capture is the menu bar,
  // the toolbars, the docks and the status strip, and a hand-captured original
  // that shows a title bar cannot be reproduced byte-for-byte by any spec.
  enum class Frame {
    kNone,    // the view widget alone
    kDock,    // the pane's QDockWidget: its title and float/close buttons
    kWindow,  // the whole main window around it, minus the OS title bar
  };
  Frame frame = Frame::kNone;
  // Name of the graph configuration this capture plots ("graph" in the JSON),
  // resolved against the fixture's top-level `graphs` object. Empty means the
  // fixture-wide `graph` object. Two `Graph` captures illustrate different
  // things — a time cursor and its legend readout, severity-coloured limit
  // bands — and while both read one shared configuration they rendered the
  // same picture twice, byte for byte, so neither image showed its own
  // subject.
  std::string graph_config;
};

// Configuration for a single modal-dialog capture. `kind` is the
// dispatch key in `dialog_capture.cpp`.
struct DialogSpec {
  std::string kind;
  std::string filename;
  int width = 0;
  int height = 0;
  // objectName of a QComboBox to drop open before grabbing. The open list is
  // a separate top-level window, so the capture composes it onto the dialog
  // and the saved image is taller than `height`.
  std::string expand_combo;
  // Node this capture operates on ("node" in the JSON), overriding the
  // fixture-wide `dialog_analog_node_id` for the node-driven kinds (limits,
  // write-manual, write-remote, control-confirm). Null means "use the
  // fixture-wide node". Two captures of one kind can differ only in the state
  // of their target — the satisfied and unsatisfied variants of the control
  // dialog's output condition are the same dialog over two nodes — and a
  // single fixture-wide node cannot render both in one run.
  scada::NodeId node_id;
  // Renders the operate stage of a select-before-operate command
  // ("second_stage" in the JSON) rather than the ordinary one-shot control
  // review. The two differ by a leading "the remote device is ready" line,
  // which WriteModel::GetConfirmationMessage adds — so this selects between
  // the two prompts the operator actually sees, not between two renderings of
  // one prompt.
  bool second_stage = false;
  // Value the command would write ("command_value" in the JSON). Absent means
  // the capture's own default. It has to be per-spec because the confirmation
  // quotes Present and Command side by side: a value that coincides with the
  // fixture reading renders a review of a no-op, and a discrete item's states
  // are not on the same scale as an analog one's engineering units.
  std::optional<double> command_value;
  // Text typed into a filtering dialog before the grab ("filter" in the JSON,
  // UTF-8), so the capture shows the dialog answering a query rather than its
  // unfiltered first screen. Read by the command palette. Lives in the fixture
  // because client source may not carry Russian literals.
  std::string filter;
};

// Screenshot-generator fixture, loaded once from `screenshot_data.json`.
// Holds the parsed JSON tree plus the lightweight spec vectors; the
// per-capture files consult one or the other.
struct ScreenshotConfig {
  boost::json::value json;
  std::vector<ScreenshotSpec> screenshots;
  std::vector<DialogSpec> dialogs;
  scada::NodeId dialog_analog_node_id;
  // The user the fixture's session is signed in as ("session_user_node_id").
  // `LocalSessionService` reports a null id by default, so the status strip's
  // user cell resolved to nothing and rendered a bare role label; naming a
  // fixture user here is what puts an operator name in it. Fixture data rather
  // than a literal in the capture, for the same reason `login_user_list` is:
  // the name is Russian and belongs next to the rest of the fixture's Russian.
  scada::NodeId session_user_node_id;
  // Accounts the login dialog offers in its user combo ("login_user_list").
  // Fixture data rather than a literal in the capture: these are the operator
  // names the manual's login page shows, and they are Russian — which belongs
  // in the fixture next to the rest of the fixture's Russian, not in client
  // source. The first entry is also seeded as the pre-selected user.
  std::vector<std::string> login_user_list;

  // Reads `path` and populates the fields. Uses `ASSERT_*` on failure
  // so a bad fixture fails the test suite before any TEST_F runs.
  void Load(const std::filesystem::path& path);
};

// Returns true when `filename` is tagged `auto-*` in the image manifest and
// should therefore be rendered by the screenshot generator.
bool IsAutoManagedImageFilename(std::string_view filename);

// Locates `screenshot_data.json` on disk: next to this file, then the
// current working directory. Falls back to a bare filename if neither
// exists.
std::filesystem::path GetDataFilePath();
