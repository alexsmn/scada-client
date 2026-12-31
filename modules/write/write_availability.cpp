#include "modules/write/write_availability.h"

#include "model/data_items_node_ids.h"
#include "node_service/node_awaitable.h"
#include "node_service/node_ref.h"
#include "node_service/node_util.h"
#include "scada/node_class.h"
#include "scada/standard_node_ids.h"

WriteBlock GetWriteBlock(const NodeRef& node) {
  // TODO: Use `scada::AttributeId::UserWriteMask` when available. Until then
  // every Variable is writable, except a data item that drives no output.
  if (node.node_class() != scada::NodeClass::Variable)
    return WriteBlock::kNotCommandable;

  if (IsInstanceOf(node, scada::data_items::id::DataItemType) &&
      node[scada::data_items::id::DataItemType_Output].value().is_null()) {
    return WriteBlock::kNoOutputChannel;
  }

  return WriteBlock::kNone;
}

namespace {

// Whether `status` leaves unknown what was asked for. A node this account may
// not read, or that the server does not have, is an answer: the window treats
// it as it does wherever it is opened from.
bool IsUnread(const scada::Status& status) {
  return !status && status.code() != scada::StatusCode::Bad_UserAccessDenied &&
         status.code() != scada::StatusCode::Bad_WrongNodeId;
}

}  // namespace

scada::CoStatus FetchWriteBlock(NodeRef node) {
  if (!node)
    co_return scada::StatusCode::Good;
  if (scada::Status status = co_await FetchChildrenStatus(node); !status)
    co_return status;
  // A property is found by its declaration, which may be a supertype's.
  if (scada::Status status =
          co_await FetchTypeChainStatus(node.type_definition());
      IsUnread(status)) {
    co_return status;
  }
  // Every property, not the output alone: the control window takes a condition
  // or a lock that was not read for none. A property that failed is not found
  // by its declaration, so they are gone through as they are.
  for (const NodeRef& property : node.targets(scada::id::HasProperty)) {
    if (scada::Status status = co_await FetchNodeStatus(property);
        IsUnread(status)) {
      co_return status;
    }
  }
  co_return scada::StatusCode::Good;
}

bool IsTwoStagedControl(const NodeRef& node, bool scada_server) {
  // The property defaults to Yes when absent, which is right for our data
  // items and wrong for every Variable of a foreign server: it has no Control
  // object to select, and the Select would fail before the write was tried.
  return scada_server &&
         node[scada::data_items::id::DataItemType_OutputTwoStaged]
             .value()
             .get_or(true);
}

std::string_view ControlFlowText(bool two_staged, bool confirmation) {
  // One literal per return, unsplit: tools/check_ui_translations.py reads the
  // strings a function returns into Translate(), and a concatenation is not
  // one it can match against client_ru.ts.
  // clang-format off
  if (two_staged && confirmation)
    return "Opens the Control dialog. The command is sent in two stages, select then execute, and you confirm it before it is executed.";
  if (two_staged)
    return "Opens the Control dialog. The command is sent in two stages, select then execute, without confirmation.";
  if (confirmation)
    return "Opens the Control dialog. You confirm the command before it is sent.";
  return "Opens the Control dialog. The command is sent without confirmation.";
  // clang-format on
}

std::string_view WriteBlockText(WriteBlock block) {
  switch (block) {
    case WriteBlock::kNotCommandable:
      return "This object cannot be controlled";
    case WriteBlock::kNoOutputChannel:
      return "The signal has no output channel";
    case WriteBlock::kNone:
      return {};
  }
  return {};
}
