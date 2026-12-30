#pragma once

#include "base/any_executor.h"
#include "common/aliases.h"
#include "scada/client.h"

class NodeService;

// Builds an alias resolver backed by an AliasService, which reads the aliases
// through `scada_client` and hears of their changes from `node_service`.
// Diagnostic logging is emitted on the "AliasService" Boost.Log channel only
// when the `log-alias-service` command-line option is set; otherwise it is
// suppressed.
AliasResolver CreateAliasResolver(AnyExecutor executor,
                                  scada::client scada_client,
                                  NodeService& node_service);
