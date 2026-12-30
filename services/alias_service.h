#pragma once

#include "base/any_executor.h"
#include "base/awaitable.h"
#include "base/boost_log.h"
#include "base/cancelation.h"
#include "common/aliases.h"
#include "common/tag_address.h"
#include "scada/client.h"
#include "scada/status.h"

#include <boost/signals2/connection.hpp>
#include <chrono>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

class NodeService;

namespace scada {
class SessionService;
}

struct AliasServiceContext {
  const std::shared_ptr<BoostLogger> logger_;
  const AnyExecutor executor_;
  const scada::client scada_client_;
  // Reports that the server's aliases have changed.
  NodeService& node_service_;
  // Reports that the connection is back: a change made while it was down is
  // reported by nothing else. Null for none.
  scada::SessionService* const session_service_ = nullptr;
  // How long after a failed read of the aliases to read them again.
  const std::chrono::milliseconds retry_delay_ = std::chrono::seconds{5};
};

// The server's aliases and short names, and which node a name or a tag address
// of a display means among them (`TagAddressIndex`).
//
// They are read whole, straight from the server and many to a request: through
// the node service each alias would be a node with two requests of its own, and
// of some thousands the first would be forgotten before the last arrived.
class AliasService final : private AliasServiceContext {
 public:
  explicit AliasService(AliasServiceContext&& context);
  ~AliasService();

  // Calls back with the node `alias` names, at once if the aliases are here
  // and otherwise when they arrive. The status is bad when it names none, or
  // several, or when the server refuses to give its aliases.
  void Resolve(std::string_view alias, const AliasResolveCallback& callback);

  // `address` with the server's short names replaced, or as it is while they
  // are not here.
  std::string ExpandShortNames(std::string_view address) const;

 private:
  void StartLoad();
  Awaitable<void> Load(CancelationRef cancelation);
  void OnLoaded(scada::TagAddressIndex index);
  void OnLoadFailed(const scada::Status& status);
  // Answers those who wait, with `status` when it is bad.
  void AnswerPending(const scada::Status& status);

  void ResolveNow(std::string_view alias,
                  const AliasResolveCallback& callback) const;

  scada::TagAddressIndex index_;
  // `index_` holds the server's aliases, though maybe not the latest.
  bool loaded_ = false;
  bool loading_ = false;
  // The aliases changed while they were being read.
  bool stale_ = false;
  std::unordered_map<std::string, std::vector<AliasResolveCallback>>
      pending_aliases_;

  boost::signals2::scoped_connection model_changed_connection_;
  boost::signals2::scoped_connection short_names_model_changed_connection_;
  boost::signals2::scoped_connection short_names_edited_connection_;
  boost::signals2::scoped_connection session_connection_;
  Cancelation cancelation_;
};
