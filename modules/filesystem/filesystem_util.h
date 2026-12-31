#pragma once

#include "model/filesystem_node_ids.h"
#include "node_service/node_ref.h"
#include "node_service/node_util.h"

#include <filesystem>

// Folders deeper than this are taken for a loop, which a server may report.
inline constexpr int kMaxFileDepth = 100;

// The path of a file or a folder of the server under its file system root,
// which is also the path of the local copy under the public folder. Empty when
// the walk up does not reach the root, which needs the parents fetched, or when
// a name on it is not a plain file name here: a server must not make the client
// write outside that folder.
inline std::filesystem::path GetFilePath(const NodeRef& file_node) {
  std::filesystem::path path;
  NodeRef node = file_node;
  for (int depth = 0; node && depth < kMaxFileDepth; ++depth) {
    if (node.node_id() == scada::filesystem::id::FileSystem)
      return path;
    const std::filesystem::path name{ToString16(node.display_name())};
    if (name.empty() || name == "." || name == ".." || name != name.filename())
      return {};
    path = path.empty() ? name : name / path;
    node = node.parent();
  }
  return {};
}
