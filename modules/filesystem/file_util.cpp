#include "filesystem/file_util.h"

#include "base/client_paths.h"
#include "base/path_service.h"

#include <stdexcept>

#if defined(_WIN32)
#include <Windows.h>
#endif

std::filesystem::path GetPublicFilePath(const std::filesystem::path& path) {
  std::filesystem::path public_path;
  if (!scada::base::PathService::Get(client::DIR_PUBLIC, &public_path) ||
      public_path.empty()) {
    throw std::runtime_error{"Cannot resolve client public directory"};
  }
  return public_path / path;
}

namespace {

// Whether two names of one folder are one file, as the file system has it.
bool IsSameFileName(const std::filesystem::path& a,
                    const std::filesystem::path& b) {
#if defined(_WIN32)
  return ::CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1,
                                /*bIgnoreCase=*/TRUE) == CSTR_EQUAL;
#else
  return a == b;
#endif
}

// `path` relative to the public directory, or nullopt when it is outside it.
std::optional<std::filesystem::path> PublicRelativePath(
    const std::filesystem::path& path) {
  std::filesystem::path public_path;
  if (!scada::base::PathService::Get(client::DIR_PUBLIC, &public_path) ||
      public_path.empty()) {
    return std::nullopt;
  }
  // Not `lexically_relative`, which minds the case on Windows too.
  const std::filesystem::path normal = path.lexically_normal();
  auto name = normal.begin();
  for (const std::filesystem::path& root_name :
       public_path.lexically_normal()) {
    // What a trailing separator leaves.
    if (root_name.empty())
      continue;
    if (name == normal.end() || !IsSameFileName(*name, root_name))
      return std::nullopt;
    ++name;
  }
  std::filesystem::path relative;
  for (; name != normal.end(); ++name)
    relative /= *name;
  if (relative.empty())
    return std::nullopt;
  return relative;
}

}  // namespace

std::filesystem::path FullFilePathToPublic(const std::filesystem::path& path) {
  // The inverse of `GetPublicFilePath`: strip the public root, keep whatever
  // subdirectory the file sits in. This used to be `path.filename()`, which is
  // right only for a file directly in the public root and silently wrong for
  // any other — a hyperlink to `../other/scheme.sde` resolved to whichever
  // `scheme.sde` the public root happened to hold (task 483). A file outside
  // the root still falls back to its name rather than to a traversal.
  return PublicRelativePath(path).value_or(path.filename());
}

std::optional<std::filesystem::path> ResolveDisplayHyperlink(
    const std::filesystem::path& hyperlink_path,
    const std::filesystem::path& current_display_path) {
  // An absolute hyperlink names a location on disk, so it has to come back
  // through the public root to be addressable at all.
  if (hyperlink_path.is_absolute())
    return PublicRelativePath(hyperlink_path);

  // On Windows `\dir\a.vds` and `D:a.vds` are not absolute, and joined to a
  // folder they leave it all the same. Elsewhere a drive is no root, and a link
  // made on Windows would be taken for a folder named `C:`.
  const std::filesystem::path::string_type& link = hyperlink_path.native();
  if (hyperlink_path.has_root_path() || (link.size() >= 2 && link[1] == ':'))
    return std::nullopt;

  // `current_display_path` is already public-relative, so resolving against
  // its directory keeps the result public-relative — return it as such rather
  // than routing it through `FullFilePathToPublic`, whose job is to strip an
  // absolute public root and which therefore cannot see this one.
  //
  // Normalising *after* joining is what collapses `..`, and the check below is
  // what makes it safe: a hyperlink like `../../etc/passwd.sde` normalises to
  // a path that escapes the public directory, and escaping it is exactly what
  // must not be allowed. Before task 483 the whole result was replaced by its
  // filename, which discarded the directory and quietly opened whichever
  // same-named file the public root held.
  const std::filesystem::path resolved =
      (current_display_path.parent_path() / hyperlink_path).lexically_normal();

  // `a\..\D:x.vds` is on Windows a path of another drive once collapsed.
  if (resolved.empty() || resolved.has_root_path() ||
      *resolved.begin() == "..") {
    return std::nullopt;
  }

  return resolved;
}
