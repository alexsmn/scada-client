#include "selection_edit/opened_view_paste_command.h"

#include "base/boost_log.h"
#include "base/check.h"
#include "clipboard/clipboard_util.h"
#include "controller/controller.h"
#include "controller/selection_model.h"
#include "net/net_executor_adapter.h"
#include "node_service/node_util.h"
#include "resources/common_resources.h"
#include "services/create_tree.h"
#include "services/task_manager.h"

OpenedViewPasteCommand::OpenedViewPasteCommand(
    OpenedViewPasteCommandContext&& context)
    : OpenedViewPasteCommandContext{std::move(context)} {}

OpenedViewPasteCommand::~OpenedViewPasteCommand() = default;

CommandHandler* OpenedViewPasteCommand::GetCommandHandler(unsigned command_id) {
  return command_id == ID_PASTE &&
                 session_service_.HasPermission(scada::Permission::kAddNode)
             ? this
             : nullptr;
}

bool OpenedViewPasteCommand::IsCommandEnabled(unsigned command_id) const {
  scada::base::Check(command_id == ID_PASTE);
  auto* selection_model = controller_.GetSelectionModel();
  return selection_model &&
         session_service_.HasPermission(scada::Permission::kAddNode) &&
         GetPasteParentNode(node_service_, create_tree_,
                            selection_model->node(), controller_.GetRootNode());
}

void OpenedViewPasteCommand::ExecuteCommand(unsigned command_id) {
  scada::base::Check(command_id == ID_PASTE);
  CoSpawn(executor_, cancelation_, [this]() mutable -> Awaitable<void> {
    // `this` may be gone after the wait.
    const scada::Status status = co_await PasteFromClipboardAsync();
    if (!status) {
      BoostLogger logger{LOG_NAME("OpenedViewPasteCommand")};
      LOG_WARNING(logger) << "Paste failed"
                          << LOG_TAG("Status", ToString(status));
    }
  });
}

Awaitable<scada::Status> OpenedViewPasteCommand::PasteFromClipboardAsync() {
  if (!session_service_.HasPermission(scada::Permission::kAddNode)) {
    co_return scada::StatusCode::Bad_UserAccessDenied;
  }

  const auto* selection_model = controller_.GetSelectionModel();
  if (!selection_model) {
    co_return scada::StatusCode::Bad_InvalidState;
  }

  const auto& parent_node =
      GetPasteParentNode(node_service_, create_tree_, selection_model->node(),
                         controller_.GetRootNode());
  if (!parent_node) {
    co_return scada::StatusCode::Bad_WrongParentId;
  }

  co_return co_await PasteNodesFromClipboard(
      task_manager_, parent_node.node_id(),
      session_service_.HasProcessPermission(scada::Permission::kWrite)
          ? PasteLimits::kKeep
          : PasteLimits::kDrop);
}
