#include "modules/login/connections_dialog.h"

#include "aui/translation.h"
#include "base/u16format.h"
#include "base/utf_convert.h"

#include <set>

std::u16string ValidateConnectionDefinitions(
    const std::vector<ConnectionDefinition>& definitions) {
  std::set<std::string> server_uris;
  for (const ConnectionDefinition& definition : definitions) {
    if (definition.endpoint.empty() || definition.server_uri.empty())
      return Translate("Every connection needs an endpoint and a server URI.");
    if (!server_uris.insert(definition.server_uri).second) {
      return u16format(Translate("Two connections have the server URI {}."),
                       UtfConvert<char16_t>(definition.server_uri));
    }
  }
  return {};
}
