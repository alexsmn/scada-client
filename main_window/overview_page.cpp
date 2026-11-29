#include "main_window/overview_page.h"

#include "aui/translation.h"
#include "profile/window_definition.h"

#include <string_view>

Page MakeOverviewPage() {
  Page page;
  page.title = Translate("Overview");

  // Dominant trend.
  WindowDefinition& trend =
      page.AddWindow(WindowDefinition{std::string_view{"Graph"}});

  // Active-alarm table: the event journal in "Current" mode surfaces only the
  // unacknowledged (actionable) alarms.
  WindowDefinition alarms_definition{std::string_view{"EventJournal"}};
  alarms_definition.AddItem("mode", "Current");
  WindowDefinition& alarms = page.AddWindow(alarms_definition);

  // The sidebar, seeded with the activity rail's default Objects mode. These
  // are `WIN_SING` panes, so the view manager docks them
  // (`ViewManagerViewInfo::dock`) and tabifies them together rather than
  // opening them as workspace tabs. The object tree is added first because
  // tabifying keeps the first pane fronted, and it is the one an operator
  // lands on. Panes of the other modes are deliberately absent: the rail
  // conforms the page to the active mode on open (see pane_modes.h), so
  // listing them here would only create definitions it immediately hides.
  page.AddWindow(WindowDefinition{std::string_view{"Struct"}});
  page.AddWindow(WindowDefinition{std::string_view{"Portfolio"}});

  // One tab block: the trend takes the whole workspace and the alarm table is
  // the tab beside it. Until 2026-11-28 the page split the workspace, trend
  // over alarms, but the docked Events pane under the workspace already lists
  // the same actionable alarms, so the split showed them twice. A split is now
  // something the operator asks for (Window > Split, or a tab dragged to an
  // edge), never a default (docs/client/ux/view-detail-consolidation.md,
  // slice 5). The panes above are not part of this block — docked panes live
  // outside the central area.
  PageLayoutBlock& main = page.layout.main;
  main.central = true;
  main.add(trend.id);
  main.add(alarms.id);
  main.active_window = trend.id;

  return page;
}
