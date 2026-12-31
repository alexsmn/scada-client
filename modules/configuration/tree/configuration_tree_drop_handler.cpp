#include "configuration/tree/configuration_tree_drop_handler.h"

#include "base/awaitable.h"
#include "common/formula_util.h"
#include "configuration/tree/configuration_tree_node.h"
#include "model/data_items_node_ids.h"
#include "model/devices_node_ids.h"
#include "net/net_executor_adapter.h"
#include "node_service/node_service.h"
#include "node_service/node_util.h"
#include "services/create_tree.h"
#include "services/task_manager.h"
#include "ui/dragdrop/item_drag_data.h"

#include <algorithm>
#include <span>
#include <vector>

namespace {

// A node has one parent: the server takes it from the old one when it gets a
// new one, and does both or neither.
Awaitable<void> RunMoveDropTask(AnyExecutor executor,
                                TaskManager& task_manager,
                                const scada::NodeId& node_id,
                                const scada::NodeId& new_parent_id) {
  co_await task_manager.PostAddReference(scada::id::Organizes, new_parent_id,
                                         node_id);
}

Awaitable<void> RunCreateDataItemTask(AnyExecutor executor,
                                      TaskManager& task_manager,
                                      scada::NodeState node_state) {
  auto result = co_await task_manager.PostInsertTask(node_state);
  (void)result;
  co_return;
}

Awaitable<void> RunAssignChannelTask(AnyExecutor executor,
                                     TaskManager& task_manager,
                                     const scada::NodeId& node_id,
                                     scada::NodeProperties properties) {
  co_await task_manager.PostUpdateTask(node_id, {}, std::move(properties));
  co_return;
}

DropAction MakeMoveDropAction(AnyExecutor executor,
                              TaskManager& task_manager,
                              const scada::NodeId& node_id,
                              const scada::NodeId& new_parent_id) {
  return [=, executor = std::move(executor), &task_manager] {
    CoSpawn(
        executor,
        [executor, &task_manager, node_id, new_parent_id]() -> Awaitable<void> {
          co_await RunMoveDropTask(executor, task_manager, node_id,
                                   new_parent_id);
        });
    return scada::aui::DragDropTypes::DRAG_MOVE;
  };
}

DropAction MakeCreateDataItemAction(AnyExecutor executor,
                                    TaskManager& task_manager,
                                    const scada::NodeId& parent_id,
                                    scada::NodeAttributes attributes,
                                    std::string formula,
                                    bool control_item) {
  return [executor = std::move(executor), &task_manager, parent_id,
          attributes = std::move(attributes), formula = std::move(formula),
          control_item]() mutable {
    auto type_definition_id =
        (control_item || attributes.data_type == scada::id::Boolean)
            ? scada::data_items::id::DiscreteItemType
            : scada::data_items::id::AnalogItemType;

    auto channel_prop_id = control_item
                               ? scada::data_items::id::DataItemType_Output
                               : scada::data_items::id::DataItemType_Input1;

    CoSpawn(executor, [executor, &task_manager,
                       node_state = scada::NodeState{
                           .type_definition_id = std::move(type_definition_id),
                           .parent_id = parent_id,
                           .attributes = std::move(attributes),
                           .properties = {{std::move(channel_prop_id),
                                           std::move(formula)}}}]() mutable
                      -> Awaitable<void> {
      co_await RunCreateDataItemTask(executor, task_manager,
                                     std::move(node_state));
    });

    return scada::aui::DragDropTypes::DRAG_COPY;
  };
}

DropAction MakeAssignChannelAction(AnyExecutor executor,
                                   TaskManager& task_manager,
                                   const scada::NodeId& node_id,
                                   std::string formula,
                                   bool control_item) {
  return [executor = std::move(executor), &task_manager, node_id,
          formula = std::move(formula), control_item]() mutable {
    auto channel_prop_id = control_item
                               ? scada::data_items::id::DataItemType_Output
                               : scada::data_items::id::DataItemType_Input1;

    CoSpawn(executor, [executor, &task_manager, node_id,
                       properties = scada::NodeProperties{
                           {std::move(channel_prop_id),
                            std::move(formula)}}]() mutable -> Awaitable<void> {
      co_await RunAssignChannelTask(executor, task_manager, node_id,
                                    std::move(properties));
    });

    return scada::aui::DragDropTypes::DRAG_LINK;
  };
}

bool IsIec61850Channel(const NodeRef& node) {
  return IsInstanceOf(node, scada::devices::id::Iec61850DataVariableType) ||
         IsInstanceOf(node, scada::devices::id::Iec61850ControlObjectType);
}

// Whether dropping `node` on `target` makes a new data item of it. Such a node
// is copied, not moved.
bool MakesDataItem(const NodeRef& node, const NodeRef& target) {
  return IsIec61850Channel(node) &&
         IsSubtypeOf(target.type_definition(),
                     scada::data_items::id::DataGroupType);
}

// Whether a node above `node` is one of `node_ids`.
bool IsInsideOf(const NodeRef& node, std::span<const scada::NodeId> node_ids) {
  if (!node) {
    return false;
  }
  for (NodeRef parent = node.parent(); parent; parent = parent.parent()) {
    if (std::ranges::contains(node_ids, parent.node_id())) {
      return true;
    }
  }
  return false;
}

}  // namespace

ConfigurationTreeDropHandler::ConfigurationTreeDropHandler(
    ConfigurationTreeDropHandlerContext&& context)
    : ConfigurationTreeDropHandlerContext{std::move(context)} {}

int ConfigurationTreeDropHandler::GetDropAction(
    const scada::NodeId& dragging_id,
    const ConfigurationTreeNode* target_node,
    DropAction& action) {
  if (!target_node)
    return scada::aui::DragDropTypes::DRAG_NONE;

  auto dragging_node = node_service_.GetNode(dragging_id);
  if (!dragging_node)
    return scada::aui::DragDropTypes::DRAG_NONE;

  // Dropping of IEC-61850 channel into id::DataGroupType causes
  // creation of new id::DataItemType.
  const bool is_iec61850_channel = IsIec61850Channel(dragging_node);

  if (MakesDataItem(dragging_node, target_node->node())) {
    action = MakeCreateDataItemAction(
        executor_, task_manager_, /*parent_id=*/target_node->node().node_id(),
        /*attributes=*/
        {.browse_name = dragging_node.browse_name(),
         .display_name = dragging_node.display_name(),
         .data_type = dragging_node.data_type().node_id()},
        /*formula=*/MakeNodeIdFormula(dragging_node.node_id()),
        /*control_item=*/
        IsInstanceOf(dragging_node,
                     scada::devices::id::Iec61850ControlObjectType));

    return scada::aui::DragDropTypes::DRAG_COPY;
  }

  // Dropping of IEC-61850 channel on id::DataItem assigns its' channel.
  if (is_iec61850_channel &&
      IsInstanceOf(target_node->node(), scada::data_items::id::DataItemType)) {
    auto formula = MakeNodeIdFormula(dragging_node.node_id());

    action = MakeAssignChannelAction(
        executor_, task_manager_, target_node->node().node_id(),
        std::move(formula),
        IsInstanceOf(dragging_node,
                     scada::devices::id::Iec61850ControlObjectType));
    return scada::aui::DragDropTypes::DRAG_LINK;
  }

  // Dropping a node to a node that can contain the node type causes move.
  {
    auto type_definition = dragging_node.type_definition();
    if (!type_definition ||
        !create_tree_.CanCreate(target_node->node(), type_definition)) {
      return scada::aui::DragDropTypes::DRAG_NONE;
    }

    if (target_node->node() != dragging_node &&
        target_node->node() != dragging_node.parent()) {
      action = MakeMoveDropAction(executor_, task_manager_, dragging_id,
                                  target_node->node().node_id());

      return scada::aui::DragDropTypes::DRAG_MOVE;
    }
  }

  return scada::aui::DragDropTypes::DRAG_NONE;
}

int ConfigurationTreeDropHandler::GetDropAction(
    const DragData& drag_data,
    const ConfigurationTreeNode* target_node,
    DropAction& action) {
  ItemDragData item_drag_data;
  if (!item_drag_data.Load(drag_data)) {
    return scada::aui::DragDropTypes::DRAG_NONE;
  }

  std::span<const scada::NodeId> dragging_ids = item_drag_data.item_ids();
  if (dragging_ids.size() == 1)
    return GetDropAction(dragging_ids.front(), target_node, action);

  // A multi-node drop is all or nothing: every node must accept the same
  // operation on the target. Dropping only the nodes that fit, or moving some
  // while linking others, would do something the user did not see offered.
  std::vector<DropAction> actions;
  actions.reserve(dragging_ids.size());
  if (!target_node) {
    return scada::aui::DragDropTypes::DRAG_NONE;
  }
  int operation = scada::aui::DragDropTypes::DRAG_NONE;
  for (const scada::NodeId& dragging_id : dragging_ids) {
    // What is inside a node that moves goes with it, and stays there. Channels
    // are inside one another, and a data item is made of each.
    if (const NodeRef dragging_node = node_service_.GetNode(dragging_id);
        !MakesDataItem(dragging_node, target_node->node()) &&
        IsInsideOf(dragging_node, dragging_ids)) {
      continue;
    }
    DropAction node_action;
    int node_operation = GetDropAction(dragging_id, target_node, node_action);
    if (node_operation == scada::aui::DragDropTypes::DRAG_NONE ||
        !node_action || (!actions.empty() && node_operation != operation)) {
      return scada::aui::DragDropTypes::DRAG_NONE;
    }
    operation = node_operation;
    actions.emplace_back(std::move(node_action));
  }

  action = [actions = std::move(actions), operation] {
    for (const DropAction& node_action : actions)
      node_action();
    return operation;
  };
  return operation;
}
