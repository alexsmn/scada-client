#pragma once

#include "base/awaitable.h"
#include "services/connection_manager.h"

#include <optional>
#include <string>
#include <vector>

class DialogService;

// What is wrong with a Connections list, for the dialog to say before it
// saves; empty when nothing is. A row needs an endpoint and a server URI, and
// no two rows may share a server URI, since references name the server by it
// (docs/product/qt-client-multi-server.md, decision A).
std::u16string ValidateConnectionDefinitions(
    const std::vector<ConnectionDefinition>& definitions);

// Shows the Connections dialog over `definitions`; resolves to the edited
// list when accepted, nullopt when cancelled.
Awaitable<std::optional<std::vector<ConnectionDefinition>>>
RunConnectionsDialog(DialogService& dialog_service,
                     std::vector<ConnectionDefinition> definitions);
