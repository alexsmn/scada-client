#include "filesystem/file_manager_impl.h"

#include "filesystem/file_util.h"
#include "model/filesystem_node_ids.h"

#include "base/utf_convert.h"

#include <fstream>
#include <span>

namespace {

scada::StatusOr<scada::NodeId> GetOnlyTargetId(
    std::span<const scada::BrowsePathTarget> targets) {
  if (targets.size() != 1) {
    return scada::StatusCode::Bad;
  }

  return targets[0].target_id.node_id();
}

// `name` with its Latin and Russian capitals made small: two names Windows has
// for one file, as the projects' schematics name each other.
std::u16string FoldFileName(std::u16string name) {
  for (char16_t& c : name) {
    // The Russian alphabet but its seventh letter, which lies apart.
    if ((c >= u'A' && c <= u'Z') || (c >= 0x410 && c <= 0x42F))
      c += 0x20;
    else if (c == 0x401)
      c = 0x451;
  }
  return name;
}

// The node of the folder or file `name` in `folder`, whatever the case of the
// name; null when there is none.
Awaitable<scada::NodeId> FindFileByFoldedName(scada::client client,
                                              scada::NodeId folder,
                                              std::u16string name) {
  const auto references = co_await client.node(folder).browse(
      {.reference_type_id = scada::id::Organizes,
       .direction = scada::BrowseDirection::Forward});
  if (!references.ok())
    co_return scada::NodeId{};
  // Names of one folder may differ in case alone; the exact one goes first.
  const std::u16string folded = FoldFileName(name);
  scada::NodeId found;
  for (const scada::ReferenceDescription& reference : *references) {
    const auto browse_name = UtfConvert<char16_t>(reference.browse_name.name());
    if (browse_name == name)
      co_return reference.node_id;
    if (found.is_null() && FoldFileName(browse_name) == folded)
      found = reference.node_id;
  }
  co_return found;
}

Awaitable<void> WriteFileContents(std::filesystem::path path,
                                  const scada::ByteString& contents) {
  const auto public_path = GetPublicFilePath(path);
  if (public_path.empty())
    co_return;
  std::error_code ec;
  std::filesystem::create_directories(public_path.parent_path(), ec);
  // The last good copy stays when the new one cannot be written whole.
  std::filesystem::path partial_path = public_path;
  partial_path += ".part";
  std::ofstream ofs{partial_path, std::ios::binary};
  ofs.write(contents.data(), contents.size());
  ofs.close();
  if (ofs)
    std::filesystem::rename(partial_path, public_path, ec);
  if (!ofs || ec)
    std::filesystem::remove(partial_path, ec);
  co_return;
}

}  // namespace

Awaitable<void> FileManagerImpl::DownloadFileFromServer(
    const std::filesystem::path& path) const {
  co_await DownloadFileFromServerAsync(path);
}

Awaitable<void> FileManagerImpl::DownloadFileFromServer(
    NodeRef file_node,
    const std::filesystem::path& path) const {
  co_await DownloadFileFromServerAsync(std::move(file_node), path);
}

Awaitable<void> FileManagerImpl::DownloadFileFromServerAsync(
    std::filesystem::path path) const {
  // A window definition from the server names the path too.
  if (!ResolveDisplayHyperlink(path, {})) {
    co_return;
  }

  const scada::NodeId file_node_id = co_await GetFileNodeAsync(path);
  if (file_node_id.is_null()) {
    co_return;
  }

  // TODO: Check cache.
  const auto file_value =
      co_await scada_client_.node(file_node_id).read_value();
  if (!file_value.ok()) {
    co_return;
  }

  const auto* contents = file_value->value.get_if<scada::ByteString>();
  if (!contents) {
    co_return;
  }

  co_await WriteFileContents(std::move(path), *contents);
}

Awaitable<void> FileManagerImpl::DownloadFileFromServerAsync(
    NodeRef file_node,
    std::filesystem::path path) const {
  if (!file_node) {
    co_return;
  }

  const auto file_value = co_await file_node.scada_node().read_value();
  if (!file_value.ok()) {
    co_return;
  }

  const auto* contents = file_value->value.get_if<scada::ByteString>();
  if (!contents) {
    co_return;
  }

  co_await WriteFileContents(std::move(path), *contents);
}

Awaitable<scada::NodeId> FileManagerImpl::GetFileNodeAsync(
    std::filesystem::path path) const {
  if (path.empty()) {
    co_return scada::NodeId{};
  }

  scada::RelativePath relative_path;
  for (const auto& c : path) {
    relative_path.emplace_back(scada::RelativePathElement{
        .reference_type_id = scada::id::Organizes,
        .target_name = UtfConvert<char>(c.wstring())});
  }

  auto targets = co_await scada_client_.node(scada::filesystem::id::FileSystem)
                     .translate_browse_path(relative_path);
  if (targets.ok()) {
    if (const auto node_id = GetOnlyTargetId(*targets); node_id.ok())
      co_return *node_id;
  }

  // A link made on Windows may differ from the file's name in case. The server
  // answers a path it does not find with a bad status.
  scada::NodeId node_id = scada::filesystem::id::FileSystem;
  for (const auto& c : path) {
    node_id = co_await FindFileByFoldedName(scada_client_, std::move(node_id),
                                            c.u16string());
    if (node_id.is_null())
      break;
  }
  co_return node_id;
}
