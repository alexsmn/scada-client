#pragma once

#include "base/awaitable.h"
#include "services/connection_manager.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

class DialogService;

// What is wrong with a Connections list, for the dialog to say before it
// saves; empty when nothing is. A row needs an endpoint and a server URI, and
// no two rows may share a server URI, since references name the server by it
// (docs/product/qt-client-multi-server.md, decision A).
std::u16string ValidateConnectionDefinitions(
    const std::vector<ConnectionDefinition>& definitions);

// The Connections list as the file the dialog exports, so a site configures it
// once and copies it to each workstation (decision B): the JSON the settings
// store keeps, indented.
std::string ConnectionDefinitionsToFileText(
    const std::vector<ConnectionDefinition>& definitions);

// A file the dialog imports; nullopt when `text` is not a JSON array of
// connections. Unlike the settings store, one entry that is not a connection
// refuses the whole file: an import replaces the list, so a file that would
// silently lose rows is the operator's to fix.
std::optional<std::vector<ConnectionDefinition>>
ConnectionDefinitionsFromFileText(std::string_view text);

// Shows the Connections dialog over `definitions`; resolves to the edited
// list when accepted, nullopt when cancelled.
Awaitable<std::optional<std::vector<ConnectionDefinition>>>
RunConnectionsDialog(DialogService& dialog_service,
                     std::vector<ConnectionDefinition> definitions);
