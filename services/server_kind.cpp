#include "services/server_kind.h"

#include "model/data_items_node_ids.h"
#include "scada/attribute_service.h"
#include "scada/standard_node_ids.h"
#include "scada/view_service.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

// Whether ObjectsFolder holds the SCADA DataItems folder, or nullopt when the
// server could not say. The NodeId is the canonical one: the Client's OPC UA
// services remap the server's namespace indexes onto the compiled-in ones
// (`CreateRemappingClientDataServices`).
Awaitable<std::optional<bool>> BrowseForDataItems(
    scada::ViewService& view_service,
    scada::ServiceContext context) {
  // OPC UA Part 4 §5.9.2 Browse,
  // https://reference.opcfoundation.org/Core/Part4/v105/docs/5.9.2 ; the
  // folders hang off ObjectsFolder by Organizes, a HierarchicalReferences
  // subtype.
  const scada::BrowseResult result = co_await scada::Browse(
      view_service, std::move(context),
      scada::BrowseDescription{
          .node_id = scada::NodeId{scada::id::ObjectsFolder},
          .direction = scada::BrowseDirection::Forward,
          .reference_type_id = scada::NodeId{scada::id::HierarchicalReferences},
          .include_subtypes = true});
  if (!scada::IsGood(result.status_code))
    co_return std::nullopt;
  const bool found = std::ranges::any_of(
      result.references, [](const scada::ReferenceDescription& reference) {
        return reference.node_id == scada::data_items::id::DataItems;
      });
  // Only part of the answer: absence is not proven.
  if (!found && !result.continuation_point.empty())
    co_return std::nullopt;
  co_return found;
}

}  // namespace

Awaitable<scada::model::ServerKind> ReadServerKind(
    std::shared_ptr<scada::AttributeService> attribute_service,
    std::shared_ptr<scada::ViewService> view_service,
    scada::ServiceContext context) {
  if (!attribute_service)
    co_return scada::model::ServerKind::kOurs;

  const scada::DataValue value = co_await scada::Read(
      *attribute_service, context,
      scada::ReadValueId{
          .node_id = scada::NodeId{scada::id::Server_NamespaceArray},
          .attribute_id = scada::AttributeId::Value});
  if (!scada::IsGood(value.status_code))
    co_return scada::model::ServerKind::kOurs;

  // An empty array is not an answer either: a real server's always starts
  // with the OPC UA namespace at index 0. The Client's in-process address
  // spaces (the screenshot generator's, the tests') can hold the node with no
  // value, and they are ours.
  const auto* uris = value.value.get_if<std::vector<scada::String>>();
  if (!uris || uris->empty())
    co_return scada::model::ServerKind::kOurs;

  if (scada::model::ClassifyServer(*uris) == scada::model::ServerKind::kForeign)
    co_return scada::model::ServerKind::kForeign;
  if (!view_service)
    co_return scada::model::ServerKind::kOurs;

  const std::optional<bool> has_data_items =
      co_await BrowseForDataItems(*view_service, std::move(context));
  if (!has_data_items)
    co_return scada::model::ServerKind::kOurs;
  co_return scada::model::ClassifyServer(*uris, *has_data_items);
}

ServerKindSessionService::ServerKindSessionService(
    std::shared_ptr<scada::SessionService> inner)
    : inner_{std::move(inner)} {}

Awaitable<void> ServerKindSessionService::Connect(
    scada::SessionConnectParams params) {
  return inner_->Connect(std::move(params));
}

scada::CoStatus ServerKindSessionService::ConnectStatus(
    scada::SessionConnectParams params) {
  return inner_->ConnectStatus(std::move(params));
}

Awaitable<void> ServerKindSessionService::Reconnect() {
  return inner_->Reconnect();
}

Awaitable<void> ServerKindSessionService::Disconnect() {
  return inner_->Disconnect();
}

bool ServerKindSessionService::IsConnected(scada::Duration* ping_delay) const {
  return inner_->IsConnected(ping_delay);
}

scada::NodeId ServerKindSessionService::GetUserId() const {
  return inner_->GetUserId();
}

std::uint32_t ServerKindSessionService::GetAccessRights() const {
  return inner_->GetAccessRights();
}

bool ServerKindSessionService::IsAnonymous() const {
  return inner_->IsAnonymous();
}

std::string ServerKindSessionService::GetHostName() const {
  return inner_->GetHostName();
}

bool ServerKindSessionService::IsScada() const {
  return kind_ == scada::model::ServerKind::kOurs;
}

boost::signals2::scoped_connection
ServerKindSessionService::SubscribeSessionStateChanged(
    const SessionStateChangedCallback& callback) {
  return inner_->SubscribeSessionStateChanged(callback);
}

scada::SessionDebugger* ServerKindSessionService::GetSessionDebugger() {
  return inner_->GetSessionDebugger();
}
