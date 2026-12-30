#include "alias_service.h"

#include "model/data_items_node_ids.h"
#include "node_service/node_service.h"
#include "scada/standard_node_ids.h"

#include <algorithm>
#include <format>
#include <utility>

namespace {

// How many aliases one Browse asks about: what our servers allow in a request
// (MaxNodesPerBrowse, `operation_limits` of a server's configuration).
constexpr size_t kAliasesPerRequest = 1000;

// Reads every alias of the server. A server without the folder has none.
scada::CoStatusOr<scada::TagAddressIndex> ReadAliases(scada::client client) {
  std::vector<scada::BrowseDescription> folder;
  folder.push_back({.node_id = scada::data_items::id::Aliases,
                    .direction = scada::BrowseDirection::Forward,
                    .reference_type_id = scada::id::Organizes});
  auto children = co_await client.browse(std::move(folder));
  if (!children.ok())
    co_return children.status();

  scada::TagAddressIndex index;
  if (children->size() != 1)
    co_return scada::Status{scada::StatusCode::Bad};
  if (!children->front().ok()) {
    const scada::Status status = children->front().status();
    if (status.code() == scada::StatusCode::Bad_WrongNodeId)
      co_return index;
    co_return status;
  }
  const std::vector<scada::ReferenceDescription> aliases =
      std::move(*children->front());

  for (size_t begin = 0; begin < aliases.size(); begin += kAliasesPerRequest) {
    const size_t end = std::min(begin + kAliasesPerRequest, aliases.size());
    std::vector<scada::BrowseDescription> requests;
    requests.reserve(end - begin);
    for (size_t i = begin; i < end; ++i) {
      requests.push_back({.node_id = aliases[i].node_id,
                          .direction = scada::BrowseDirection::Forward,
                          .reference_type_id = scada::data_items::id::AliasOf});
    }
    auto targets = co_await client.browse(std::move(requests));
    if (!targets.ok())
      co_return targets.status();
    if (targets->size() != end - begin)
      co_return scada::Status{scada::StatusCode::Bad};
    for (size_t i = begin; i < end; ++i) {
      // An alias may have been removed since the folder was read.
      if (!(*targets)[i - begin].ok())
        continue;
      for (const scada::ReferenceDescription& target : *(*targets)[i - begin])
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
  scada::StatusOr<scada::TagAddressIndex> index =
      co_await Guarded(cancelation, ReadAliases(scada_client_));
  loading_ = false;
  const bool changed = std::exchange(stale_, false);
  if (!index.ok()) {
    if (logger_) {
      LOG_WARNING(*logger_)
          << std::format("Aliases not read: {}", ToString(index.status()));
    }
    PostDelayedTask(executor_, retry_delay_,
                    cancelation_.Bind([this] { StartLoad(); }));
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

  // A callback may ask for more names; those are answered at once.
  const auto pending = std::exchange(pending_aliases_, {});
  for (const auto& [alias, callbacks] : pending) {
    for (const AliasResolveCallback& callback : callbacks)
      ResolveNow(alias, callback);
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
