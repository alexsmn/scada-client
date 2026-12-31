#include "alias_service.h"

#include "model/data_items_node_ids.h"
#include "model/namespaces.h"
#include "model/node_id_util.h"
#include "node_service/node_service.h"
#include "scada/session_service.h"
#include "scada/standard_node_ids.h"

#include <algorithm>
#include <format>
#include <utility>

namespace {

// How many aliases one Browse asks about at first: half of what our servers
// allow unless configured otherwise (MaxNodesPerBrowse). A server that refuses
// so many is asked about fewer.
constexpr size_t kAliasesPerRequest = 500;

// Whether `node_id` is a row of the table of short names, or a part of one.
bool IsShortName(const scada::NodeId& node_id) {
  return node_id.namespace_index() == scada::NamespaceIndexes::SHORT_NAME;
}

// Whether a read failed because the server could not be asked, and not because
// it refused.
bool IsConnectionLoss(const scada::Status& status) {
  return status.code() == scada::StatusCode::Bad_Disconnected ||
         status.code() == scada::StatusCode::Bad_Timeout;
}

// What `folder_id` organizes. A server without the folder has nothing there.
scada::CoStatusOr<std::vector<scada::ReferenceDescription>> ReadFolder(
    scada::client client,
    scada::NodeId folder_id) {
  std::vector<scada::BrowseDescription> folder;
  folder.push_back({.node_id = std::move(folder_id),
                    .direction = scada::BrowseDirection::Forward,
                    .reference_type_id = scada::id::Organizes});
  auto children = co_await client.browse(std::move(folder));
  if (!children.ok())
    co_return children.status();
  if (children->size() != 1)
    co_return scada::Status{scada::StatusCode::Bad};
  if (!children->front().ok()) {
    const scada::Status status = children->front().status();
    if (status.code() == scada::StatusCode::Bad_WrongNodeId)
      co_return std::vector<scada::ReferenceDescription>{};
    co_return status;
  }
  co_return std::move(*children->front());
}

// Reads the server's short names: a few rows, each a name and an address. A row
// that cannot be read fails the whole table, as an alias does: without it a tag
// that exists would read as missing.
scada::CoStatusOr<scada::ShortNames> ReadShortNames(scada::client client) {
  auto rows = co_await ReadFolder(client, scada::data_items::id::ShortNames);
  if (!rows.ok())
    co_return rows.status();
  scada::ShortNames short_names;
  for (const scada::ReferenceDescription& row : *rows) {
    const scada::StatusOr<scada::DataValue> address =
        co_await client.node(scada::MakeNestedNodeId(row.node_id, "Address"))
            .read_value();
    const scada::Status status =
        address.ok() ? scada::Status{address->status_code} : address.status();
    // Deleted since the folder was read.
    if (status.code() == scada::StatusCode::Bad_WrongNodeId)
      continue;
    if (!status)
      co_return status;
    short_names.Add(ToString(row.display_name),
                    address->value.get_or(std::string{}));
  }
  co_return short_names;
}

// Reads every alias of the server.
scada::CoStatusOr<scada::TagAddressIndex> ReadAliases(scada::client client) {
  auto short_names = co_await ReadShortNames(client);
  if (!short_names.ok())
    co_return short_names.status();
  auto folder = co_await ReadFolder(client, scada::data_items::id::Aliases);
  if (!folder.ok())
    co_return folder.status();

  scada::TagAddressIndex index{std::move(*short_names)};
  const std::vector<scada::ReferenceDescription> aliases = std::move(*folder);

  size_t limit = kAliasesPerRequest;
  size_t end = 0;
  for (size_t begin = 0; begin < aliases.size(); begin = end) {
    end = std::min(begin + limit, aliases.size());
    std::vector<scada::BrowseDescription> requests;
    requests.reserve(end - begin);
    for (size_t i = begin; i < end; ++i) {
      requests.push_back({.node_id = aliases[i].node_id,
                          .direction = scada::BrowseDirection::Forward,
                          .reference_type_id = scada::data_items::id::AliasOf});
    }
    auto targets = co_await client.browse(std::move(requests));
    if (targets.status().code() == scada::StatusCode::Bad_TooManyOperations &&
        limit > 1) {
      limit /= 2;
      end = begin;
      continue;
    }
    if (!targets.ok())
      co_return targets.status();
    if (targets->size() != end - begin)
      co_return scada::Status{scada::StatusCode::Bad};
    for (size_t i = begin; i < end; ++i) {
      const auto& result = (*targets)[i - begin];
      // An alias may have been removed since the folder was read. Any other
      // failure would leave a hole that reads as "no such tag".
      if (result.status().code() == scada::StatusCode::Bad_WrongNodeId)
        continue;
      if (!result.ok())
        co_return result.status();
      for (const scada::ReferenceDescription& target : *result)
        index.Add(aliases[i].browse_name.name(), target.node_id);
    }
  }
  co_return index;
}

}  // namespace

AliasService::AliasService(AliasServiceContext&& context)
    : AliasServiceContext{std::move(context)} {
  model_changed_connection_ = node_service_.SubscribeModelChanged(
      scada::data_items::id::Aliases,
      [this](const scada::ModelChangeEvent&) { StartLoad(); });
  short_names_model_changed_connection_ = node_service_.SubscribeModelChanged(
      [this](const scada::ModelChangeEvent& event) {
        if (event.node_id == scada::data_items::id::ShortNames ||
            IsShortName(event.node_id)) {
          StartLoad();
        }
      });
  short_names_edited_connection_ = node_service_.SubscribeNodeSemanticChanged(
      [this](const scada::NodeId& node_id) {
        if (IsShortName(node_id))
          StartLoad();
      });
  if (session_service_) {
    session_connection_ = session_service_->SubscribeSessionStateChanged(
        [this](bool connected, const scada::Status&) {
          if (connected)
            StartLoad();
        });
  }
  StartLoad();
}

AliasService::~AliasService() = default;

void AliasService::Resolve(std::string_view alias,
                           const AliasResolveCallback& callback) {
  if (loaded_) {
    ResolveNow(alias, callback);
    return;
  }
  if (logger_)
    LOG_INFO(*logger_) << std::format("Pending resolution: {}", alias);
  pending_aliases_[std::string{alias}].emplace_back(callback);
}

std::string AliasService::ExpandShortNames(std::string_view address) const {
  return index_.short_names().Expand(address);
}

void AliasService::StartLoad() {
  if (loading_) {
    stale_ = true;
    return;
  }
  loading_ = true;
  CoSpawn(executor_, cancelation_, [this, cancelation = cancelation_.ref()] {
    return Load(cancelation);
  });
}

Awaitable<void> AliasService::Load(CancelationRef cancelation) {
  scada::StatusOr<scada::TagAddressIndex> index{
      scada::Status{scada::StatusCode::Bad}};
  try {
    index = co_await Guarded(cancelation, ReadAliases(scada_client_));
  } catch (...) {
    // Nothing would read the aliases again, nor answer those who wait, if this
    // ended here.
    if (cancelation.canceled())
      co_return;
  }
  loading_ = false;
  const bool changed = std::exchange(stale_, false);
  if (!index.ok()) {
    PostDelayedTask(executor_, retry_delay_,
                    cancelation_.Bind([this] { StartLoad(); }));
    OnLoadFailed(index.status());
    co_return;
  }
  OnLoaded(std::move(*index));
  // A callback may have closed the session, and this with it.
  if (!cancelation.canceled() && changed)
    StartLoad();
}

void AliasService::OnLoaded(scada::TagAddressIndex index) {
  if (logger_)
    LOG_INFO(*logger_) << std::format("{} aliases read", index.size());
  index_ = std::move(index);
  loaded_ = true;
  AnswerPending(scada::StatusCode::Good);
}

void AliasService::OnLoadFailed(const scada::Status& status) {
  if (logger_) {
    LOG_WARNING(*logger_) << std::format("Aliases not read: {}",
                                         ToString(status));
  }
  // The connection will be back; a refusal may be for good, and a display must
  // not wait for it without a sign.
  if (!IsConnectionLoss(status))
    AnswerPending(status);
}

void AliasService::AnswerPending(const scada::Status& status) {
  // A callback may ask for more names, and may destroy this.
  const CancelationRef cancelation = cancelation_.ref();
  const auto pending = std::exchange(pending_aliases_, {});
  for (const auto& [alias, callbacks] : pending) {
    for (const AliasResolveCallback& callback : callbacks) {
      if (cancelation.canceled())
        return;
      if (status)
        ResolveNow(alias, callback);
      else
        callback(status, scada::NodeId{});
    }
  }
}

void AliasService::ResolveNow(std::string_view alias,
                              const AliasResolveCallback& callback) const {
  const scada::TagAddressIndex::Match match = index_.Find(alias);
  if (logger_) {
    LOG_INFO(*logger_) << std::format(
        "{} = {}", alias,
        match.ambiguous ? "several nodes" : match.node_id.ToString());
  }
  callback(match.node_id.is_null() ? scada::StatusCode::Bad
                                   : scada::StatusCode::Good,
           match.node_id);
}
