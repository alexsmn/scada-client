#include "faceplate/faceplate_lookup.h"

#include "model/data_items_node_ids.h"
#include "model/node_id_util.h"
#include "node_service/node_ref.h"

#include <system_error>

std::optional<std::filesystem::path> FindFaceplateFile(
    const std::filesystem::path& faceplates_dir,
    std::string_view type_name) {
  // A type's browse name is configuration, not a path: one that could leave
  // the folder, or name it, finds nothing.
  if (type_name.empty() || type_name == "." || type_name == ".." ||
      type_name.find_first_of("/\\:") != std::string_view::npos) {
    return std::nullopt;
  }
  std::filesystem::path path =
      faceplates_dir /
      std::filesystem::path{std::u8string{type_name.begin(), type_name.end()}};
  path += ".vds";
  std::error_code ec;
  if (!std::filesystem::is_regular_file(path, ec))
    return std::nullopt;
  return path;
}

std::string FaceplateParameterValue(const NodeRef& node) {
  const NodeRef alias = node.inverse_target(scada::data_items::id::AliasOf);
  if (alias && !alias.node_id().is_null()) {
    std::string name = alias.browse_name().name();
    if (!name.empty())
      return name;
  }
  return scada::NodeIdToStoredString(node.node_id(),
                                     scada::NamespaceUriForIndex{});
}
