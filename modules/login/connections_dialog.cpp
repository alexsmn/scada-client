#include "modules/login/connections_dialog.h"

#include "aui/translation.h"
#include "base/u16format.h"
#include "base/utf_convert.h"

#include <boost/json.hpp>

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

namespace {

// Pretty-prints `value` two spaces to a level: boost::json::serialize writes
// one line, and the file is meant to be read and diffed by an integrator.
void WriteIndented(std::string& out,
                   const boost::json::value& value,
                   int depth) {
  const std::string indent(2 * (depth + 1), ' ');
  const std::string closing_indent(2 * depth, ' ');
  if (const boost::json::array* array = value.if_array()) {
    if (array->empty()) {
      out += "[]";
      return;
    }
    out += "[\n";
    for (std::size_t i = 0; i < array->size(); ++i) {
      out += indent;
      WriteIndented(out, (*array)[i], depth + 1);
      out += i + 1 < array->size() ? ",\n" : "\n";
    }
    out += closing_indent + "]";
  } else if (const boost::json::object* object = value.if_object()) {
    if (object->empty()) {
      out += "{}";
      return;
    }
    out += "{\n";
    std::size_t i = 0;
    for (const auto& [key, member] : *object) {
      out += indent + boost::json::serialize(boost::json::value{key}) + ": ";
      WriteIndented(out, member, depth + 1);
      out += ++i < object->size() ? ",\n" : "\n";
    }
    out += closing_indent + "}";
  } else {
    out += boost::json::serialize(value);
  }
}

}  // namespace

std::string ConnectionDefinitionsToFileText(
    const std::vector<ConnectionDefinition>& definitions) {
  std::string text;
  WriteIndented(text, ConnectionDefinitionsToJson(definitions), 0);
  text += "\n";
  return text;
}

std::optional<std::vector<ConnectionDefinition>>
ConnectionDefinitionsFromFileText(std::string_view text) {
  boost::system::error_code error;
  const boost::json::value json = boost::json::parse(text, error);
  if (error || !json.is_array())
    return std::nullopt;
  std::vector<ConnectionDefinition> definitions =
      ConnectionDefinitionsFromJson(json);
  if (definitions.size() != json.get_array().size())
    return std::nullopt;
  return definitions;
}
