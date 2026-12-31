#include "properties/property_util.h"

#include "aui/translation.h"
#include "base/awaitable.h"
#include "base/range_util.h"
#include "base/string_util.h"
#include "common/format.h"
#include "node_service/node_awaitable.h"
#include "node_service/node_service.h"
#include "node_service/node_util.h"
#include "properties/property_context.h"
#include "scada/localized_text.h"
#include "services/task_manager.h"

#include <boost/range/adaptor/filtered.hpp>
#include <boost/range/adaptor/transformed.hpp>
#include <tuple>

namespace {

Awaitable<void> FetchNodeNamesRecursiveAsync(
    AnyExecutor executor,
    const NodeRef& parent_node,
    const scada::NodeId& type_definition_id,
    const scada::aui::EditData::AsyncChoiceCallback& callback) {
  co_await FetchChildren(parent_node);

  auto children = parent_node.targets(scada::id::Organizes);

  auto child_names =
      children |
      boost::adaptors::filtered([type_definition_id](const NodeRef& node) {
        return IsInstanceOf(node, type_definition_id);
      }) |
      boost::adaptors::transformed(&GetFullDisplayName) | to_vector;
  callback(child_names, false);

  for (const auto& child : children) {
    co_await FetchNodeNamesRecursiveAsync(executor, child, type_definition_id,
                                          callback);
  }
}

}  // namespace

std::u16string ChoiceNone() {
  return Translate("<None>");
}

void SetTextHelper(const PropertyContext& context,
                   const NodeRef& node,
                   const scada::NodeId& prop_decl_id,
                   std::u16string_view text) {
  const auto& property = node[prop_decl_id];
  if (!property)
    return;

  scada::Variant value;
  if (!StringToValue(text, ToBuiltInDataType(property.data_type().node_id()),
                     value)) {
    return;
  }

  // The text shown is in one language, and so is the one typed over it: without
  // its locale the server would take an English name of a unit for the Russian
  // one (OPC UA Part 4 §5.11.4.1,
  // https://reference.opcfoundation.org/Core/Part4/v105/docs/5.11.4).
  if (auto* edited = value.get_if<scada::LocalizedText>()) {
    edited->locale = property.value().get_or(scada::LocalizedText{}).locale;
  }

  std::ignore = context.task_manager_.PostUpdateTask(
      node.node_id(), {}, {{prop_decl_id, std::move(value)}});
}

NodeRef FindNodeByNameAndType(const NodeRef& parent_node,
                              const std::u16string_view& name,
                              const scada::NodeId& node_type_id) {
  for (const auto& node : parent_node.targets(scada::id::Organizes)) {
    if (IsInstanceOf(node, node_type_id)) {
      const auto& node_name = GetFullDisplayName(node);
      if (IsAsciiCaseInsensitiveEqual(node_name, name))
        return node;
    }
    if (auto n = FindNodeByNameAndType(node, name, node_type_id))
      return n;
  }
  return nullptr;
}

scada::aui::EditData::AsyncChoiceHandler MakeAsyncChoiceHandler(
    AnyExecutor executor,
    const NodeRef& parent,
    const scada::NodeId& type_definition_id) {
  return [executor = std::move(executor), parent, type_definition_id](
             const scada::aui::EditData::AsyncChoiceCallback& callback) {
    callback({ChoiceNone()}, false);
    CoSpawn(executor, [executor, parent, type_definition_id,
                       callback]() -> Awaitable<void> {
      co_await FetchNodeNamesRecursiveAsync(executor, parent, type_definition_id,
                                            callback);
      callback({}, true);
    });
  };
}
