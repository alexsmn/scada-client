#pragma once

#include "base/any_executor.h"
#include "base/awaitable.h"
#include "node_service/node_awaitable.h"
#include "scada/authorization.h"
#include "scada/node_id.h"
#include "scada/status.h"
#include "scada/status_or.h"

#include <chrono>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace scada {
class AttributeService;
}

class NodeService;

// One Role of `Server.ServerCapabilities.RoleSet`, with the accounts it grants
// itself to.
//
// Role membership IS this server's authorization model (OPC UA Part 18
// §4.4.1): a session's rights are derived from the Roles its identity mapping
// rules grant, not from the retired access-rights bitmask. So this is the
// shared source both admin surfaces read — the Users grid's Roles column and
// the Roles view — rather than each browsing the RoleSet its own way.
struct RoleMembership {
  scada::NodeId node_id;
  std::u16string name;
  // Account names the Role is granted to, in browse order. EMPTY is a real
  // answer: a Role nobody holds.
  std::vector<std::u16string> members;
  // True for the eight well-known Roles (Part 3 §4.9). Their NODES cannot be
  // deleted, though their membership is editable like any other Role's.
  bool well_known = false;
  // What the SERVER says this Role grants — its entry in the published
  // RolePermissions map, never a client-side table.
  //
  // nullopt has exactly one meaning: the server published no entry for this
  // Role. That is the honest answer for a custom (group) Role, whose grants
  // are a per-namespace policy (Part 3 §5.2.9) this client cannot read.
  // "The map could not be read" is NOT represented here — that fails the whole
  // read (see `ReadRoleMemberships`), so an absent entry never has to stand in
  // for two different facts.
  std::optional<scada::Permission> permissions;
  // What the server says this Role grants on a PROCESS node — a data item's
  // value and limits, and the commanding methods — read off the
  // RolePermissions of the data item Control object's Operate method, which
  // carries the server's process map (scada::ProcessRolePermissions). The
  // Configure right's Roles keep Write and Call in `permissions` and lose them
  // here, which is how the Control capability is told apart (backlog 864).
  //
  // nullopt means the server published no process entry for this Role. When
  // the process map cannot be read at all — a server that predates it — this
  // holds `permissions`, which is what such a server enforced on process nodes
  // too.
  std::optional<scada::Permission> process_permissions;
};

// Reads every Role, its membership, and what the server grants it.
//
// Returns nullopt when the RoleSet could not be browsed at all — a server
// always publishes the well-known Roles, so "no Roles" is not a state a
// working read produces, and rendering it as an empty list would state a fact
// the client does not have (docs/client/ux/principles.md §5).
//
// Also nullopt when the server's role -> permission map could not be read.
// That is deliberately all-or-nothing: this client MUST NOT carry its own copy
// of the map, so without it there is nothing truthful to say about what any
// Role means, and the surfaces already render an unresolved RoleSet correctly.
//
// And nullopt when a Role or a rule could not be read. An account that holds
// the Role would be shown without it, and nobody would think of revoking it.
// What may pass is tried three times, `reread_pause` apart, as long as
// `is_wanted` says that the view that asked is there, and the services with it.
// Without `is_wanted` it is tried once.
//
// Only UserName criteria are read: the other IdentityCriteriaType values
// describe token classes a username/password account never presents (Part 18
// §4.4.4), so treating them as account names would invent memberships.
Awaitable<std::optional<std::vector<RoleMembership>>> ReadRoleMemberships(
    AnyExecutor executor,
    NodeService& node_service,
    scada::AttributeService& attribute_service,
    std::function<bool()> is_wanted = {},
    std::chrono::milliseconds reread_pause = kNodeRereadPause);

// Reads the server's role -> permission map: the RolePermissions attribute of
// the Server object (OPC UA Part 3 §5.2.9), which for a node carrying no
// per-node override publishes the server-wide defaults — every well-known Role
// paired with what it grants.
//
// This is the ONE place the client learns what a Role means. Reading it is
// what stops the client from having an opinion the server can contradict: a
// stale local table is exactly how a client comes to tell an operator that an
// account may do something the server will refuse.
//
// Returns the error when the attribute could not be read, including the
// Bad_UserAccessDenied an anonymous session gets (the map needs the
// ReadRolePermissions permission, which every authenticated Role holds).
Awaitable<scada::StatusOr<std::vector<scada::RolePermissionType>>>
ReadServerRolePermissions(scada::AttributeService& attribute_service);

// Reads the server's role -> permission map for PROCESS nodes: the
// RolePermissions attribute of the data item Control object's Operate method,
// a static node the server gives the process map (Part 3 §4.9.3 node-specific
// Permissions). The error when it could not be read.
Awaitable<scada::StatusOr<std::vector<scada::RolePermissionType>>>
ReadProcessRolePermissions(scada::AttributeService& attribute_service);

// One Role an account holds. The id travels with the name because the two
// answer different questions: the name is what an operator reads, the id is
// what the effective permissions are derived from (a display name is
// server-supplied text and must never be the key of an authorization
// decision).
struct AccountRole {
  scada::NodeId node_id;
  std::u16string name;
  // The grant the server published for this Role, carried through from
  // `RoleMembership::permissions` so a permission breakdown never has to look
  // anything up in a client-side map. nullopt means the server published no
  // entry — a custom (group) Role, which therefore contributes nothing.
  std::optional<scada::Permission> permissions;
  // The Role's grant on process nodes, carried through from
  // `RoleMembership::process_permissions`. It alone decides the Control
  // capability.
  std::optional<scada::Permission> process_permissions;
};

// Inverts `roles` into account name -> the Roles it holds, which is what a
// per-user surface needs. An account named by no rule is simply absent, and
// the caller decides whether that means "holds nothing" or "unknown".
std::map<std::u16string, std::vector<AccountRole>> RolesByAccount(
    const std::vector<RoleMembership>& roles);

// One change the role editor makes to an account's membership: grant
// (AddIdentity) or revoke (RemoveIdentity) one Role.
struct RoleMembershipChange {
  scada::NodeId role_id;
  bool grant = false;

  bool operator==(const RoleMembershipChange&) const = default;
};

// Whether an administrator can change who holds `role_id` by naming accounts.
// True for every Role but Anonymous and AuthenticatedUser: the server grants
// those two by token class, never by name, and refuses AddIdentity on them
// (OPC UA Part 18 §4.3,
// https://reference.opcfoundation.org/Core/Part18/v105/docs/4.3).
bool IsRoleMembershipEditable(const scada::NodeId& role_id);

// The changes that leave `account` holding exactly `desired` among the
// editable Roles in `roles`, in `roles` order. A Role that is not editable is
// never touched, whatever `desired` says about it, and a Role the account
// already holds (or already lacks) produces no change — so an unchanged
// selection issues no call and writes no audit record.
std::vector<RoleMembershipChange> ComputeRoleMembershipChanges(
    std::span<const RoleMembership> roles,
    std::u16string_view account,
    std::span<const scada::NodeId> desired);

// Applies `changes` for `account`: AddIdentity or RemoveIdentity, with a
// UserName identity mapping rule naming the account, on each Role node (OPC UA
// Part 18 §4.4.5/§4.4.6,
// https://reference.opcfoundation.org/Core/Part18/v105/docs/4.4.5). The server
// audits every call, refused or not.
//
// Stops at the first failure and returns it; changes before it stay applied,
// because membership changes are independent and the server has no
// transaction spanning several of them. Returns Good when every change
// applied, including when there were none.
Awaitable<scada::Status> ApplyRoleMembershipChanges(
    NodeService& node_service,
    std::u16string account,
    std::vector<RoleMembershipChange> changes);

// The English label of a well-known Role (OPC UA Part 3 §4.9.2 Well Known
// Roles, https://reference.opcfoundation.org/Core/Part3/v105/docs/4.9.2), as a
// literal for Translate(); nullptr for any other Role. The server publishes
// the standard BrowseNames ("ConfigureAdmin", "AuthenticatedUser"), which are
// identifiers rather than words an operator reads, and the same in every
// language.
const char* WellKnownRoleLabelKey(const scada::NodeId& role_id);

// What a Role is called on screen: the translated label of a well-known Role,
// and otherwise the name the server publishes — a custom Role's name is the
// administrator's own text and has no translation. Display only: never key an
// authorization decision on it.
std::u16string RoleDisplayName(const scada::NodeId& role_id,
                               std::u16string_view server_name);
