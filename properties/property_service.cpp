#include "properties/property_service.h"

#include "base/any_executor.h"
#include "base/check.h"
#include "base/no_destructor.h"
#include "base/range_util.h"
#include "base/u16format.h"
#include "model/data_items_node_ids.h"
#include "model/devices_node_ids.h"
#include "model/history_node_ids.h"
#include "model/scada_node_ids.h"
#include "model/security_node_ids.h"
#include "node_service/node_awaitable.h"
#include "node_service/node_util.h"
#include "properties/channel_property_definition.h"
#include "properties/property_defs.h"
#include "scada/co_result.h"

#include <boost/range/adaptor/filtered.hpp>
#include <boost/range/adaptor/transformed.hpp>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace {

const PropertyDefinition kNamePropDef(scada::aui::TableColumn::LEFT, 150);
const PropertyDefinition kStringPropDef(scada::aui::TableColumn::LEFT);
const PropertyDefinition kIntPropDef(scada::aui::TableColumn::RIGHT);
const PropertyDefinition kDoublePropDef(scada::aui::TableColumn::RIGHT);
const BoolPropertyDefinition kBoolPropDef;
const DateTimePropertyDefinition kDateTimePropDef;
const ReferencePropertyDefinition kRefPropDef;
const ColorPropertyDefinition kColorPropDef;
const EnumPropertyDefinition kEnumPropDef;

struct ChannelPropertyTree {
  // Whole English sources rather than a suffix glued on with u16format, so
  // each title is one catalog entry the Russian client can translate (backlog
  // 916).
  ChannelPropertyTree(const char* device_title, const char* channel_title)
      : device{device_title, true}, channel{channel_title, false} {}

  ChannelPropertyDefinition device;
  ChannelPropertyDefinition channel;

  HierachicalPropertyDefinition root{{&device, &channel}};
};

const ChannelPropertyTree kObjectInput1PropTree{"Device", "Channel"};
const ChannelPropertyTree kObjectInput2PropTree{"Device (backup)",
                                                "Channel (backup)"};
const ChannelPropertyTree kObjectOutputPropTree{"Device (control)",
                                                "Channel (control)"};

const TransportPropertyDefinition kLinkTransportPropDef;

const std::unordered_map<scada::NodeId, const PropertyDefinition*>
    kPropertyDefinitionMap = {
        {scada::data_items::id::DataItemType_Input1,
         &kObjectInput1PropTree.root},
        {scada::data_items::id::DataItemType_Input2,
         &kObjectInput2PropTree.root},
        {scada::data_items::id::DataItemType_Output,
         &kObjectOutputPropTree.root},
        {scada::devices::id::LinkType_Transport, &kLinkTransportPropDef},
        {scada::data_items::id::TsFormatType_OpenColor, &kColorPropDef},
        {scada::data_items::id::TsFormatType_CloseColor, &kColorPropDef},
};

// How the live value `declaration_id` is shown, or null if it is not shown as a
// column. A list, not every component of a type: others are commands, whole
// histories, or belong to a view of their own.
const PropertyDefinition* FindLiveValueDefinition(
    const scada::NodeId& declaration_id) {
  static const scada::base::NoDestructor<LiveValuePropertyDefinition> time{
      scada::aui::TableColumn::LEFT, 130};
  static const scada::base::NoDestructor<LiveValuePropertyDefinition> text{
      scada::aui::TableColumn::LEFT, 150};
  static const scada::base::NoDestructor<LiveValuePropertyDefinition> count{
      scada::aui::TableColumn::RIGHT};

  if (declaration_id == scada::history::id::ReportType_LastRunTime ||
      declaration_id == scada::history::id::ReportType_NextRunTime) {
    return time.get();
  }
  if (declaration_id == scada::history::id::ReportType_LastRunStatus)
    return text.get();
  if (declaration_id == scada::history::id::HistoricalDatabaseType_ItemCount ||
      declaration_id ==
          scada::history::id::HistoricalDatabaseType_WriteValueCount ||
      declaration_id ==
          scada::history::id::HistoricalDatabaseType_PendingTaskCount) {
    return count.get();
  }
  return nullptr;
}

// Returns unfetched type definitions.
std::unordered_set<NodeRef> GetChildTypeDefinitions(
    const NodeRef& parent_node) {
  scada::base::Check(parent_node.fetched());
  scada::base::Check(parent_node.type_definition().fetched());

  std::unordered_set<NodeRef> child_type_definitions;
  for (auto&& type_definition : GetCreatableChildTypes(parent_node))
    child_type_definitions.emplace(std::move(type_definition));
  return child_type_definitions;
}

// True when `type_definition` and its whole supertype chain are resident
// (fetched) right now. The v3 registry holds node models in a bounded MRU
// (NodeServiceImpl::TouchKeepAlive); a model fetched earlier in a coroutine
// can be evicted — and its fetched() state dropped — while later fetches
// suspend, so fetched-ness must be re-verified before any synchronous walk.
bool IsTypeChainResident(const NodeRef& type_definition) {
  for (auto type = type_definition; type; type = type.supertype()) {
    if (!type.fetched())
      return false;
  }
  return true;
}

// Fetches `type_definition`'s supertype chain and re-verifies it is still
// resident after the awaits (see IsTypeChainResident). On success the
// caller's synchronous walk must run with no suspension point in between —
// eviction only happens on the service executor, so verified state cannot
// thrash mid-walk.
scada::CoStatus FetchTypeChainResident(NodeRef type_definition) {
  constexpr int kMaxResidencyAttempts = 3;
  for (int attempt = 0; attempt < kMaxResidencyAttempts; ++attempt) {
    if (auto status = co_await FetchTypeChainStatus(type_definition); !status)
      co_return status;
    if (IsTypeChainResident(type_definition))
      co_return scada::StatusCode::Good;
  }
  co_return scada::Status{scada::StatusCode::Bad_ObjectIsBusy};
}

// Fetches `parent_node` plus its type chain and re-verifies both stayed
// resident, so GetChildTypeDefinitions can be called immediately after
// without tripping its residency preconditions.
scada::CoStatus FetchParentAndTypeChainResident(NodeRef parent_node) {
  constexpr int kMaxResidencyAttempts = 3;
  for (int attempt = 0; attempt < kMaxResidencyAttempts; ++attempt) {
    if (auto status = co_await FetchNodeStatus(parent_node); !status)
      co_return status;
    if (auto status =
            co_await FetchTypeChainResident(parent_node.type_definition());
        !status) {
      co_return status;
    }
    if (parent_node.fetched() && parent_node.type_definition() &&
        IsTypeChainResident(parent_node.type_definition())) {
      co_return scada::StatusCode::Good;
    }
  }
  co_return scada::Status{scada::StatusCode::Bad_ObjectIsBusy};
}

// Fetches each property declaration's DataType with its supertype chain and
// children. GetPropertyDef picks a definition by walking the data type
// (IsSubtypeOf), and an enumeration's cells read its EnumStrings child; with
// the data type absent the walk fails, the declaration gets no definition, and
// its column is silently dropped. Standard NS0 types are always present, so
// only a model-defined type showed it: the «Тип» enumeration of the Simulated
// Signals table had no column. A failed fetch is skipped — that one column
// stays out, as before — rather than failing the whole table.
Awaitable<void> FetchPropertyDataTypes(std::vector<NodeRef> property_decls) {
  for (const auto& property_decl : property_decls) {
    if (property_decl.node_class() != scada::NodeClass::Variable)
      continue;
    if (NodeRef data_type = property_decl.data_type())
      (void)co_await FetchTypeChainStatus(data_type);
  }
}

}  // namespace

// PropertyService

Awaitable<void> PropertyService::GetAllSubtypesPropertiesAsync(
    AnyExecutor executor,
    const NodeRef& type_definition,
    const std::shared_ptr<std::unordered_set<NodeRef>>& property_decls) {
  // Skip on failure rather than walking: GetTypeProperties fail-stops on an
  // unfetched (possibly keep-alive-evicted) chain.
  if (auto status = co_await FetchTypeChainResident(type_definition); !status)
    co_return;

  GetTypeProperties(type_definition, *property_decls);
  GetTypeLiveValues(type_definition, *property_decls);

  for (const auto& subtype : type_definition.targets(scada::id::HasSubtype)) {
    co_await GetAllSubtypesPropertiesAsync(executor, subtype, property_decls);
  }
}

scada::CoStatus PropertyService::GetAllSubtypesPropertiesStatusAsync(
    AnyExecutor executor,
    const NodeRef& type_definition,
    const std::shared_ptr<std::unordered_set<NodeRef>>& property_decls) {
  auto status = co_await FetchTypeChainResident(type_definition);
  if (!status) {
    co_return status;
  }

  GetTypeProperties(type_definition, *property_decls);
  GetTypeLiveValues(type_definition, *property_decls);

  for (const auto& subtype : type_definition.targets(scada::id::HasSubtype)) {
    status = co_await GetAllSubtypesPropertiesStatusAsync(executor, subtype,
                                                          property_decls);
    if (!status) {
      co_return status;
    }
  }
  co_return scada::StatusCode::Good;
}

const PropertyDefinition* PropertyService::GetPropertyDef(
    const NodeRef& prop_decl) {
  // «Права» (UserType.AccessRights) grants nothing: since the role cutover a
  // session's rights come only from the Roles its account holds, and the
  // column survives only as the input of the one-shot 2.5 migration. Showing
  // it — editable — told an administrator that entering 3 made an
  // administrator, when the account could then only look. Roles are granted
  // with Roles... instead (backlog 937). A null definition is what keeps a
  // property out of every grid and the Properties window.
  if (prop_decl.node_id() == scada::security::id::UserType_AccessRights)
    return nullptr;

  if (auto i = kPropertyDefinitionMap.find(prop_decl.node_id());
      i != kPropertyDefinitionMap.end()) {
    return i->second;
  }

  if (const PropertyDefinition* live_value =
          FindLiveValueDefinition(prop_decl.node_id())) {
    return live_value;
  }

  if (prop_decl.node_class() == scada::NodeClass::ReferenceType)
    return &kRefPropDef;

  static const scada::NumericId kIntDataTypeIds[] = {
      scada::id::Int8,  scada::id::UInt8,  scada::id::Int16, scada::id::UInt16,
      scada::id::Int32, scada::id::UInt32, scada::id::Int64, scada::id::UInt64};

  auto data_type = prop_decl.data_type();

  if (IsSubtypeOf(data_type, scada::id::Boolean))
    return &kBoolPropDef;
  if (IsSubtypeOf(data_type, scada::id::DateTime))
    return &kDateTimePropDef;
  if (IsSubtypeOf(data_type, scada::id::Double))
    return &kIntPropDef;
  if (IsSubtypeOf(data_type, scada::id::String) ||
      IsSubtypeOf(data_type, scada::id::LocalizedText))
    return &kStringPropDef;
  if (IsSubtypeOf(data_type, scada::id::Enumeration))
    return &kEnumPropDef;

  // NOTE: Enums are subtypes of INT.
  for (const auto data_type_id : kIntDataTypeIds) {
    if (IsSubtypeOf(data_type, data_type_id))
      return &kIntPropDef;
  }

  return nullptr;
}

void PropertyService::GetTypeProperties(
    const NodeRef& type_definition,
    std::unordered_set<NodeRef>& property_decls) {
  scada::base::Check(type_definition.fetched());
  for (auto supertype_definition = type_definition; supertype_definition;
       supertype_definition = supertype_definition.supertype()) {
    for (const auto& p : supertype_definition.targets(scada::id::HasProperty))
      property_decls.emplace(p);
    for (const auto& r : supertype_definition.references(
             scada::id::NonHierarchicalReferences)) {
      if (!IsSubtypeOf(r.reference_type, scada::id::HasSubtype)) {
        property_decls.emplace(r.reference_type);
      }
    }
  }
}

void PropertyService::GetTypeLiveValues(
    const NodeRef& type_definition,
    std::unordered_set<NodeRef>& property_decls) {
  scada::base::Check(type_definition.fetched());
  for (NodeRef type = type_definition; type; type = type.supertype()) {
    for (const NodeRef& component : type.targets(scada::id::HasComponent)) {
      if (FindLiveValueDefinition(component.node_id()))
        property_decls.emplace(component);
    }
  }
}

PropertyDefs PropertyService::GetTypePropertyDefs(
    const NodeRef& type_definition) {
  scada::base::Check(type_definition.fetched());

  std::unordered_set<NodeRef> prop_decls;
  GetTypeProperties(type_definition, prop_decls);

  PropertyDefs properties;
  properties.reserve(prop_decls.size());

  for (auto& prop_decl : prop_decls) {
    if (auto* def = GetPropertyDef(prop_decl))
      properties.emplace_back(prop_decl, def);
  }
  return properties;
}

Awaitable<PropertyDefs> PropertyService::GetChildPropertyDefsAsync(
    AnyExecutor executor,
    const NodeRef& parent_node) {
  auto property_decls = std::make_shared<std::unordered_set<NodeRef>>();

  // Bail out empty on failure rather than walking: GetChildTypeDefinitions
  // fail-stops on an unfetched (possibly keep-alive-evicted) parent or chain.
  if (auto status = co_await FetchParentAndTypeChainResident(parent_node);
      !status) {
    co_return PropertyDefs{};
  }
  auto child_type_definitions = GetChildTypeDefinitions(parent_node);

  for (const auto& child_type_definition : child_type_definitions) {
    co_await GetAllSubtypesPropertiesAsync(executor, child_type_definition,
                                           property_decls);
  }

  co_await FetchPropertyDataTypes(
      {property_decls->begin(), property_decls->end()});
  co_return GetPropertyDefs(*property_decls);
}

scada::CoStatusOr<PropertyDefs>
PropertyService::GetChildPropertyDefsStatusAsync(AnyExecutor executor,
                                                 const NodeRef& parent_node) {
  auto property_decls = std::make_shared<std::unordered_set<NodeRef>>();

  auto status = co_await FetchParentAndTypeChainResident(parent_node);
  if (!status) {
    co_return status;
  }
  auto child_type_definitions = GetChildTypeDefinitions(parent_node);

  for (const auto& child_type_definition : child_type_definitions) {
    status = co_await GetAllSubtypesPropertiesStatusAsync(
        executor, child_type_definition, property_decls);
    if (!status) {
      co_return status;
    }
  }

  co_await FetchPropertyDataTypes(
      {property_decls->begin(), property_decls->end()});
  co_return GetPropertyDefs(*property_decls);
}

PropertyDefs PropertyService::GetPropertyDefs(
    const std::unordered_set<NodeRef>& property_decls) {
  PropertyDefs property_defs =
      property_decls |
      boost::adaptors::transformed([this](const NodeRef& property_decl) {
        return std::make_pair(property_decl, GetPropertyDef(property_decl));
      }) |
      boost::adaptors::filtered([](const auto& p) { return !!p.second; }) |
      to_vector;
  std::ranges::sort(property_defs);
  return property_defs;
}
