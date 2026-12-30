#pragma once

#include "base/any_executor.h"
#include "common/aliases.h"
#include "scada/client.h"

#include <functional>
#include <string>
#include <string_view>

class NodeService;

namespace scada {
class SessionService;
}

// The server's aliases and short names, as the timed-data service asks them.
struct ClientAliases {
  AliasResolver resolve;
  // TimedDataContext::expand_short_names_.
  std::function<std::string(std::string_view address)> expand_short_names;
};

// Builds an alias resolver backed by an AliasService, which reads the aliases
// through `scada_client` and hears of their changes from `node_service` and,
// after a lost connection, from `session_service` if there is one.
// Diagnostic logging is emitted on the "AliasService" Boost.Log channel only
// when the `log-alias-service` command-line option is set; otherwise it is
// suppressed.
ClientAliases CreateAliasResolver(AnyExecutor executor,
                                  scada::client scada_client,
                                  NodeService& node_service,
                                  scada::SessionService* session_service);
