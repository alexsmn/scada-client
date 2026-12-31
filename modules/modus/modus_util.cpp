#include "modus/modus_util.h"

#include <boost/algorithm/string/predicate.hpp>

bool IsModusFilePath(const std::filesystem::path& path) {
  auto ext = path.extension().string();
  return boost::iequals(ext, ".sde") || boost::iequals(ext, ".xsde");
}
