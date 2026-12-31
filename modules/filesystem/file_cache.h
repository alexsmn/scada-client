#pragma once

#include "scada/node_id.h"

#include <filesystem>
#include <map>
#include <unordered_map>
#include <vector>

class FileRegistry;

class FileCache {
 public:
  using ItemTag = int;
  using ItemMap = std::map<scada::NodeId, ItemTag>;
  using DisplayItem = std::pair<std::filesystem::path, ItemTag>;

  explicit FileCache(const FileRegistry& file_registry);
  ~FileCache();

  FileCache(const FileCache&) = delete;
  FileCache& operator=(const FileCache&) = delete;

  // Must be called after all modules registered their types in the
  // `FileRegistry`.
  void Init();

  struct FileEntry {
    std::filesystem::path path;
    std::u16string title;
    ItemMap items;
  };

  class FileList : public std::vector<FileEntry> {
   public:
    int Find(const std::filesystem::path& path) const;

    // Returns the files whose item map holds `item_id`, ordered by title and
    // then by path. The list itself is in cache-load-then-directory-scan
    // order, which differs between machines and after a cache rebuild, so the
    // order is fixed here for callers that act on the first match.
    std::vector<DisplayItem> GetFilesContainingItem(
        const scada::NodeId& item_id) const;
  };

  const FileList& GetList(int type_id) const;

  // Lists a file by its path under the public folder, unless it is listed or
  // is of no registered type. A view that knows more calls Update. The list is
  // saved at once: Refresh does not find a file of a folder.
  void Add(const std::filesystem::path& path);
  void Remove(const std::filesystem::path& path);

  void Refresh();

  // Sets the title and the items of a listed file, or lists it. The title of a
  // file in a folder is shown with the folder's name.
  void Update(int type_id,
              const std::filesystem::path& path,
              const std::u16string& title,
              ItemMap& items);

 private:
  FileList& GetMutableList(int type_id);

  // Add without saving; false when nothing was listed.
  bool AddUnsaved(const std::filesystem::path& path);

  void Load();
  void Save();

  const FileRegistry& file_registry_;

  std::unordered_map<int, FileList> file_map_;
};
