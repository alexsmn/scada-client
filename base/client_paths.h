#pragma once

#include <filesystem>

namespace client {

enum {
  PATH_START = 10000,

  DIR_INSTALL,

  DIR_DATA,

  DIR_PUBLIC,

  DIR_PRIVATE,

  DIR_DOCUMENTATION,

  DIR_LOG,

  PATH_END
};

// Answers the directory of `key`, creating the per-user ones, or false when it
// cannot be found or created. PathService calls it once registered.
bool PathProvider(int key, std::filesystem::path* result);

// Makes PathService resolve the keys above.
void RegisterPathProvider();

}  // namespace client
