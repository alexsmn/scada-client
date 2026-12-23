#include "main_window/main_window_util.h"

#include "aui/key_codes.h"
#include "base/awaitable.h"
#include "base/check.h"
#include "controller/contents_model.h"
#include "controller/window_info.h"
#include "main_window/main_window.h"
#include "main_window/opened_view/opened_view.h"
#include "model/data_items_node_ids.h"
#include "model/devices_node_ids.h"
#include "modules/node_properties/node_property_component.h"
#include "modules/node_table/node_table_component.h"
#include "modules/table/table_component.h"
#include "modules/watch/watch_component.h"
#include "net/net_executor_adapter.h"
#include "node_service/node_ref.h"
#include "node_service/node_util.h"
#include "resources/common_resources.h"
#include "ui/common/client_utils.h"
#include "window_definition_builder.h"

#include "graph/graph_component.h"

Awaitable<void> OpenView(MainWindowInterface* main_window,
                         const WindowDefinition& window_def,
                         bool activate) {
  scada::base::Check(main_window);
  co_await main_window->OpenView(window_def, activate);
  co_return;
}

const WindowInfo& GetDefaultNodeWindowInfo(
    const NodeRef& node,
    scada::aui::KeyModifiers key_modifiers) {
  if (IsInstanceOf(node, scada::data_items::id::DataGroupType))
    return kTableWindowInfo;
  else if (IsInstanceOf(node, scada::data_items::id::DataItemType))
    return kGraphWindowInfo;
  else if (IsInstanceOf(node, scada::devices::id::DeviceType))
    return kWatchWindowInfo;
  // Any other Variable — every variable of a third-party server, which has no
  // DataItemType — opens on its value in the current-value table rather than
  // on the property sheet: watching the value is what an operator opens a
  // variable for, and the table shows any data type, where a graph needs a
  // number. Ctrl still opens the configuration editor, as for every node
  // (docs/product/multi-server-and-distribution.md, "foreign server" item 5).
  else if (!(key_modifiers & scada::aui::ControlModifier) &&
           node.node_class() == scada::NodeClass::Variable)
    return kTableWindowInfo;
  else
    return (key_modifiers & scada::aui::ControlModifier)
               ? kTableEditorWindowInfo
               : kNodePropertyWindowInfo;
}

bool ExecuteDefaultNodeCommand(const AnyExecutor& executor,
                               const NodeCommandContext& context) {
  scada::base::Check(context.main_window);

  const auto& window_info =
      GetDefaultNodeWindowInfo(context.node, context.key_modifiers);

  auto* view = context.main_window->GetActiveDataView();
  ContentsModel* contents = view ? view->GetContents() : nullptr;
  if (view && contents && view->GetWindowInfo().can_insert_item()) {
    if ((&view->GetWindowInfo() == &window_info) ||
        (context.key_modifiers & scada::aui::ControlModifier)) {
      // insert items into active frame
      // The view, and `contents` with it, can close while the group expands.
      CoSpawn(
          executor,
          [executor, contents, contents_alive = contents->GetLifetimeRef(),
           node = context.node, key_modifiers = context.key_modifiers,
           is_group = IsInstanceOf(
               context.node, scada::data_items::id::DataGroupType)]() mutable
              -> Awaitable<void> {
            NodeIdSet node_ids;
            if (is_group) {
              node_ids = co_await ExpandGroupItemIdsAsync(executor, node);
            } else {
              node_ids = MakeNodeIdSet(node.node_id());
            }
            if (contents_alive.canceled())
              co_return;
            unsigned flags = (key_modifiers & scada::aui::ControlModifier)
                                 ? ContentsModel::APPEND
                                 : 0;
            for (const auto& node_id : node_ids) {
              contents->AddContainedItem(node_id, flags);
              flags |= ContentsModel::APPEND;
            }
            co_return;
          });
      return true;
    }
  }

  // The window can close while the definition is built from server reads.
  scada::base::Check(context.main_window);
  const MainWindowRef main_window = context.main_window->GetRef();
  const auto* window_info_ptr = &window_info;
  CoSpawn(executor,
          [executor, main_window, window_info_ptr,
           node = context.node]() mutable -> Awaitable<void> {
            auto window_definition = co_await MakeWindowDefinitionAsync(
                executor, window_info_ptr, node,
                /*expand_groups=*/true);
            if (MainWindowInterface* window = main_window.get())
              co_await OpenView(window, window_definition);
            co_return;
          });
  return true;
}

std::vector<MenuContribution> FindEmptyViewCommands(
    const UiCommandRegistry& ui_command_registry,
    const std::function<bool(unsigned command_id)>& is_enabled) {
  std::vector<MenuContribution> result;
  // Name the menus, not the commands: it is the window-id test below that
  // decides what belongs, so a new empty-view command in either menu arrives
  // here on its own.
  for (MainMenuId menu_id : {MainMenuId::Graph, MainMenuId::Table}) {
    for (const MenuContribution& contribution :
         ui_command_registry.GetMenuContributions(menu_id)) {
      if (!FindWindowInfo(contribution.command_id))
        continue;
      if (is_enabled && !is_enabled(contribution.command_id))
        continue;
      result.push_back(contribution);
    }
  }
  return result;
}
