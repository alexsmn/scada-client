#include "user_access/role_membership.h"

#include "aui/translation.h"
#include "base/utf_convert.h"
#include "model/data_items_node_ids.h"
#include "model/security_node_ids.h"
#include "node_service/node_awaitable.h"
#include "node_service/node_ref.h"
#include "node_service/node_service.h"
#include "node_service/node_util.h"
#include "scada/attribute_service.h"
#include "scada/authorization.h"
#include "scada/basic_types.h"
#include "scada/identity_mapping_rule_encoding.h"
#include "scada/role_permission_encoding.h"
#include "scada/standard_node_ids.h"
#include "scada/status.h"
#include "scada/variant.h"

#include <algorithm>

namespace {

const scada::NodeId kRoleSet{scada::id::Server_ServerCapabilities_RoleSet,
                             scada::NamespaceIndexes::NS0};

// The Server object. Its RolePermissions attribute carries no per-node
// override, so it publishes the server-wide default map (OPC UA Part 3
// §5.2.9) — which is precisely "what each Role grants on this server".
//
// There is deliberately no vendor property for this: OPC UA models grants
// per node (§5.2.9) and per namespace (Part 5 §6.3.13), never on RoleType,
// whose properties are Identities / Applications / Endpoints (Part 18 §4.4).
// So the standard way to ask "what does this Role grant" is to read the
// RolePermissions of a node, and the Server object is the natural anchor for
// the server-wide answer.
const scada::NodeId kServerObject{scada::id::Server,
                                  scada::NamespaceIndexes::NS0};

bool IsWellKnownRole(const scada::NodeId& node_id) {
  for (const scada::WellKnownRole role :
       {scada::WellKnownRole::kAnonymous,
        scada::WellKnownRole::kAuthenticatedUser,
        scada::WellKnownRole::kObserver, scada::WellKnownRole::kOperator,
        scada::WellKnownRole::kEngineer, scada::WellKnownRole::kSupervisor,
        scada::WellKnownRole::kConfigureAdmin,
        scada::WellKnownRole::kSecurityAdmin}) {
    if (scada::WellKnownRoleId(role) == node_id) {
      return true;
    }
  }
  return false;
}

// The published grant for `role_id`, or nullopt when the server published no
// entry for it.
std::optional<scada::Permission> PublishedGrant(
    std::span<const scada::RolePermissionType> published,
    const scada::NodeId& role_id) {
  for (const scada::RolePermissionType& entry : published) {
    if (entry.role_id == role_id) {
      return entry.permissions;
    }
  }
  return std::nullopt;
}

// Whether `status` says that the node was deleted since it was listed.
bool IsGone(const scada::Status& status) {
  return status.code() == scada::StatusCode::Bad_WrongNodeId;
}

// The account name a rule grants to, or nullopt when the rule names something
// other than a user name or is gone. Bad when it could not be read: the account
// may hold the Role all the same.
Awaitable<scada::StatusOr<std::optional<std::u16string>>> ReadRuleCriteria(
    NodeRef rule) {
  if (scada::Status status = co_await FetchChildrenStatus(rule); !status) {
    if (IsGone(status))
      co_return std::nullopt;
    co_return status;
  }
  if (!IsInstanceOf(rule, scada::security::id::IdentityMappingRuleType)) {
    co_return std::nullopt;
  }

  // The property lookups below go through the TYPE, not the instance:
  // `rule[<declaration id>]` resolves by walking
  // `type_definition.targets(Aggregates)` for the declaration and then mapping
  // its browse name onto an instance child (`NodeModelImpl::GetAggregate`).
  // Fetching the rule alone leaves the type's children unfetched, so the
  // declaration is never found and BOTH lookups return a null NodeRef — which
  // reads here as "the rule names no user" and renders as a server whose Roles
  // have no members at all. Fetch the chain first.
  //
  // This is invisible to a StaticNodeService-based test, which resolves the
  // declaration whether or not anything fetched the type.
  if (scada::Status status =
          co_await FetchTypeChainStatus(rule.type_definition());
      !status) {
    co_return status;
  }

  scada::Status failure = scada::StatusCode::Good;
  for (const NodeRef& property : rule.targets(scada::id::HasProperty)) {
    if (scada::Status status = co_await FetchNodeStatus(property);
        !status && !IsGone(status)) {
      failure = status;
    }
  }
  const NodeRef type_node =
      rule[scada::security::id::IdentityMappingRuleType_CriteriaType];
  const NodeRef criteria_node =
      rule[scada::security::id::IdentityMappingRuleType_Criteria];
  // A property that failed may not be found by its declaration, so it may be
  // one of the two unless both are here and read.
  const auto is_read = [](const NodeRef& node) {
    return node && node.status();
  };
  if (!failure && !(is_read(type_node) && is_read(criteria_node)))
    co_return failure;

  scada::Int32 criteria_type = 0;
  if (type_node) {
    if (!type_node.value().get(criteria_type)) {
      co_return std::nullopt;
    }
  }
  if (criteria_type !=
      static_cast<scada::Int32>(scada::IdentityCriteriaType::kUserName)) {
    co_return std::nullopt;
  }

  if (criteria_node) {
    scada::String criteria;
    if (criteria_node.value().get(criteria) && !criteria.empty()) {
      co_return UtfConvert<char16_t>(criteria);
    }
  }
  co_return std::nullopt;
}

// Reads the RolePermissions attribute of `node_id`.
Awaitable<scada::StatusOr<std::vector<scada::RolePermissionType>>>
ReadRolePermissions(scada::AttributeService& attribute_service,
                    scada::NodeId node_id) {
  const scada::DataValue value = co_await scada::Read(
      attribute_service, scada::ServiceContext{},
      scada::ReadValueId{node_id, scada::AttributeId::RolePermissions});
  if (scada::IsBad(value.status_code))
    co_return scada::Status{value.status_code};
  // An uncertain answer is no error that a StatusOr can hold.
  if (!scada::IsGood(value.status_code))
    co_return scada::Status{scada::StatusCode::Bad};
  auto entries = scada::DecodeRolePermissions(value.value);
  if (!entries)
    co_return scada::Status{scada::StatusCode::Bad};
  co_return std::move(*entries);
}

// Reads what every Role grants and its members once.
Awaitable<scada::StatusOr<std::vector<RoleMembership>>> ReadRolesOnce(
    NodeRef role_set,
    scada::AttributeService& attribute_service) {
  // What each Role grants comes from the server, not from this client. Without
  // it there is nothing truthful to say about any Role, so the whole read
  // fails rather than falling back to an assumed map.
  const auto published = co_await ReadServerRolePermissions(attribute_service);
  if (!published.ok())
    co_return published.status();
  // The process map is optional: a server that predates it enforced the
  // default map on process nodes too, so falling back to it is the truth for
  // that server rather than a guess. A read that may succeed later says nothing
  // about the server.
  const auto process = co_await ReadProcessRolePermissions(attribute_service);
  if (!process.ok() && MayReadLater(process.status()))
    co_return process.status();

  if (scada::Status status = co_await FetchChildrenStatus(role_set); !status)
    co_return status;

  std::vector<RoleMembership> roles;
  for (NodeRef& role : role_set.targets(scada::id::HierarchicalReferences)) {
    if (scada::Status status = co_await FetchChildrenStatus(role); !status) {
      if (IsGone(status))
        continue;
      co_return status;
    }

    RoleMembership membership{
        .node_id = role.node_id(),
        .name = ToString16(role.display_name()),
        .well_known = IsWellKnownRole(role.node_id()),
        .permissions = PublishedGrant(*published, role.node_id()),
        .process_permissions = PublishedGrant(
            process.ok() ? *process : *published, role.node_id())};
    for (NodeRef& rule : role.targets(scada::id::HierarchicalReferences)) {
      const scada::StatusOr<std::optional<std::u16string>> member =
          co_await ReadRuleCriteria(rule);
      if (!member.ok())
        co_return member.status();
      if (member->has_value() &&
          std::ranges::find(membership.members, **member) ==
              membership.members.end()) {
        membership.members.push_back(**member);
      }
    }
    roles.push_back(std::move(membership));
  }
  co_return roles;
}

}  // namespace

Awaitable<scada::StatusOr<std::vector<scada::RolePermissionType>>>
ReadServerRolePermissions(scada::AttributeService& attribute_service) {
  return ReadRolePermissions(attribute_service, kServerObject);
}

Awaitable<scada::StatusOr<std::vector<scada::RolePermissionType>>>
ReadProcessRolePermissions(scada::AttributeService& attribute_service) {
  return ReadRolePermissions(
      attribute_service, scada::data_items::id::DataItemControlType_Operate);
}

Awaitable<std::optional<std::vector<RoleMembership>>> ReadRoleMemberships(
    AnyExecutor executor,
    NodeService& node_service,
    scada::AttributeService& attribute_service,
    std::function<bool()> is_wanted,
    std::chrono::milliseconds reread_pause) {
  NodeRef role_set = node_service.GetNode(kRoleSet);
  if (!role_set) {
    co_return std::nullopt;
  }
  // A failure that may pass is not shown at once, since the views read this
  // when they are opened and not again.
  constexpr int kAttempts = 3;
  scada::StatusOr<std::vector<RoleMembership>> read =
      scada::Status{scada::StatusCode::Bad};
  for (int attempt = 0; attempt < kAttempts; ++attempt) {
    if (attempt != 0) {
      if (!is_wanted)
        break;
      co_await WaitToReread(executor, reread_pause);
      // The session, and the services with it, may be gone.
      if (!is_wanted())
        co_return std::nullopt;
    }
    read = co_await ReadRolesOnce(role_set, attribute_service);
    if (read.ok() || !MayReadLater(read.status()))
      break;
  }

  // A RoleSet that browsed to nothing is indistinguishable from one that could
  // not be browsed, and a conformant server always publishes the well-known
  // Roles — so report unknown rather than "this server has no Roles".
  if (!read.ok() || read->empty()) {
    co_return std::nullopt;
  }
  co_return std::move(*read);
}

std::map<std::u16string, std::vector<AccountRole>> RolesByAccount(
    const std::vector<RoleMembership>& roles) {
  std::map<std::u16string, std::vector<AccountRole>> by_account;
  for (const RoleMembership& role : roles) {
    for (const std::u16string& member : role.members) {
      std::vector<AccountRole>& held = by_account[member];
      if (std::ranges::find(held, role.node_id, &AccountRole::node_id) ==
          held.end()) {
        held.push_back(AccountRole{role.node_id, role.name, role.permissions,
                                   role.process_permissions});
      }
    }
  }
  return by_account;
}

bool IsRoleMembershipEditable(const scada::NodeId& role_id) {
  return role_id != scada::WellKnownRoleId(scada::WellKnownRole::kAnonymous) &&
         role_id !=
             scada::WellKnownRoleId(scada::WellKnownRole::kAuthenticatedUser);
}

std::vector<RoleMembershipChange> ComputeRoleMembershipChanges(
    std::span<const RoleMembership> roles,
    std::u16string_view account,
    std::span<const scada::NodeId> desired) {
  std::vector<RoleMembershipChange> changes;
  for (const RoleMembership& role : roles) {
    if (!IsRoleMembershipEditable(role.node_id)) {
      continue;
    }
    const bool held =
        std::ranges::find(role.members, account) != role.members.end();
    const bool wanted =
        std::ranges::find(desired, role.node_id) != desired.end();
    if (held != wanted) {
      changes.push_back({.role_id = role.node_id, .grant = wanted});
    }
  }
  return changes;
}

Awaitable<scada::Status> ApplyRoleMembershipChanges(
    NodeService& node_service,
    std::u16string account,
    std::vector<RoleMembershipChange> changes) {
  // The rule names the account; it is the same UserName criteria the read
  // path above recognises, so what is written here reads back as membership.
  const scada::Variant rule{scada::MakeIdentityMappingRuleObject(
      {.criteria_type = scada::IdentityCriteriaType::kUserName,
       .criteria = UtfConvert<char>(account)})};
  for (const RoleMembershipChange& change : changes) {
    NodeRef role = node_service.GetNode(change.role_id);
    const scada::Status status = co_await role.scada_node().call(
        change.grant ? scada::security::id::RoleType_AddIdentity
                     : scada::security::id::RoleType_RemoveIdentity,
        rule);
    if (!status) {
      co_return status;
    }
  }
  co_return scada::StatusCode::Good;
}

const char* WellKnownRoleLabelKey(const scada::NodeId& role_id) {
  using scada::WellKnownRole;
  using scada::WellKnownRoleId;
  if (role_id == WellKnownRoleId(WellKnownRole::kAnonymous))
    return "Anonymous";
  if (role_id == WellKnownRoleId(WellKnownRole::kAuthenticatedUser))
    return "Authenticated user";
  if (role_id == WellKnownRoleId(WellKnownRole::kObserver))
    return "Observer";
  if (role_id == WellKnownRoleId(WellKnownRole::kOperator))
    return "Operator";
  if (role_id == WellKnownRoleId(WellKnownRole::kEngineer))
    return "Engineer";
  if (role_id == WellKnownRoleId(WellKnownRole::kSupervisor))
    return "Supervisor";
  if (role_id == WellKnownRoleId(WellKnownRole::kConfigureAdmin))
    return "Configuration administrator";
  if (role_id == WellKnownRoleId(WellKnownRole::kSecurityAdmin))
    return "Security administrator";
  return nullptr;
}

std::u16string RoleDisplayName(const scada::NodeId& role_id,
                               std::u16string_view server_name) {
  if (const char* key = WellKnownRoleLabelKey(role_id)) {
    return Translate(key);
  }
  return std::u16string{server_name};
}
