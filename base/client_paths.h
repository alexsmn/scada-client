#pragma once

#include <expected>
#include <filesystem>
#include <string>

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

// Answers the directory of `key`, creating the per-user data ones, or false
// when it cannot be found or created. DIR_LOG is left to PrepareLogDirectory,
// which can say why it could not be created. PathService calls it once
// registered.
bool PathProvider(int key, std::filesystem::path* result);

// Makes PathService resolve the keys above.
void RegisterPathProvider();

// The directory for the logs, DIR_LOG, created when it is not there. An error
// is a text for the person who started the client, in UTF-8. Needs
// RegisterPathProvider.
std::expected<std::filesystem::path, std::string> PrepareLogDirectory();

}  // namespace client
