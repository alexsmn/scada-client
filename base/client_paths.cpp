#include "base/client_paths.h"

#include "base/path_service.h"
#include "base/program_options.h"
#include "base/utf_convert.h"
#ifdef _WIN32
#include "base/win/format_hresult.h"
#endif

#include <cstdlib>
#include <filesystem>
#include <format>
#include <optional>
#include <string>
#include <system_error>

namespace client {

namespace {

// Empty when there is neither a home nor a temporary directory.
std::filesystem::path GetHomeDir() {
  if (const char* home = std::getenv("HOME"))
    return home;
  std::error_code ec;
  std::filesystem::path temp = std::filesystem::temp_directory_path(ec);
  return ec ? std::filesystem::path{} : temp;
}

// `--test-data-dir`, the E2E's isolated client data directory.
//
// Without it a test run reads and WRITES the developer's own profile.json and
// file-cache.json, because DIR_PRIVATE/DIR_PUBLIC are per-user. That is not a
// tidiness point: the saved `paneMode` decides which panes the shell docks, so
// a developer who left the client in one mode changed what an E2E assertion
// saw, and a run could equally overwrite their saved workspace. Both
// directories are redirected together — the profile and the file cache share
// this location.
std::optional<std::filesystem::path> GetTestDataDir() {
  const std::string value = client::GetOptionValue("test-data-dir");
  if (value.empty())
    return std::nullopt;
  return std::filesystem::path{value};
}

std::filesystem::path GetInstallDirFromExeDir(std::filesystem::path exe_dir) {
#ifdef __APPLE__
  if (exe_dir.filename() == "MacOS" &&
      exe_dir.parent_path().filename() == "Contents") {
    auto app_dir = exe_dir.parent_path().parent_path();
    if (app_dir.extension() == ".app") {
      return app_dir.parent_path();
    }
  }
#endif

  return exe_dir.parent_path();
}

// `error` of a file system call, in UTF-8.
std::string DescribeError(const std::error_code& error) {
#ifdef _WIN32
  // message() there is in the ANSI code page.
  return UtfConvert<char>(
      FormatHresultUTF16(HRESULT_FROM_WIN32(error.value())));
#else
  return error.message();
#endif
}

}  // namespace

bool PathProvider(int key, std::filesystem::path* result) {
  // Assume that we will not need to create the directory if it does not exist.
  // This flag can be set to true for the cases where we want to create it.
  bool create_dir = false;

  std::filesystem::path cur;
  switch (key) {
    case DIR_INSTALL:
      if (!scada::base::PathService::Get(scada::base::DIR_EXE, &cur))
        return false;
      cur = GetInstallDirFromExeDir(std::move(cur));
      create_dir = false;
      break;

    case DIR_DATA:
      if (!scada::base::PathService::Get(DIR_INSTALL, &cur))
        return false;
      cur = cur / "data";
      create_dir = false;
      break;

    case DIR_PUBLIC:
      if (auto test_dir = GetTestDataDir()) {
        cur = *test_dir;
        create_dir = true;
        break;
      }
#ifdef _WIN32
      if (!scada::base::PathService::Get(scada::base::DIR_COMMON_APP_DATA,
                                         &cur))
        return false;
      cur = cur / "Telecontrol/SCADA Client";
#else
      cur = GetHomeDir();
      if (cur.empty())
        return false;
      cur = cur / "Library/Application Support/Telecontrol/SCADA Client";
#endif
      create_dir = true;
      break;

    case DIR_PRIVATE:
      if (auto test_dir = GetTestDataDir()) {
        cur = *test_dir;
        create_dir = true;
        break;
      }
#ifdef _WIN32
      if (!scada::base::PathService::Get(scada::base::DIR_APP_DATA, &cur))
        return false;
      cur = cur / "Telecontrol/SCADA Client";
#else
      cur = GetHomeDir();
      if (cur.empty())
        return false;
      cur = cur / "Library/Application Support/Telecontrol/SCADA Client";
#endif
      create_dir = true;
      break;

    case DIR_DOCUMENTATION:
      if (!scada::base::PathService::Get(client::DIR_INSTALL, &cur))
        return false;
      cur = cur / "docs";
      create_dir = false;
      break;

    case DIR_LOG:
#ifdef _WIN32
      if (!scada::base::PathService::Get(scada::base::DIR_LOCAL_APP_DATA, &cur))
        return false;
      cur = cur / "Telecontrol/SCADA Client/logs";
#else
      cur = GetHomeDir();
      if (cur.empty())
        return false;
      cur = cur / "Library/Logs/Telecontrol/SCADA Client";
#endif
      create_dir = false;
      break;

    default:
      return false;
  }

  if (create_dir) {
    // The error code decides: the return value is also false for a directory
    // that was there already.
    std::error_code ec;
    std::filesystem::create_directories(cur, ec);
    if (ec)
      return false;
  }

  *result = cur;
  return true;
}

void RegisterPathProvider() {
  scada::base::PathService::RegisterProvider(PathProvider, PATH_START,
                                             PATH_END);
}

std::expected<std::filesystem::path, std::string> PrepareLogDirectory() {
  std::filesystem::path path;
  if (!scada::base::PathService::Get(DIR_LOG, &path) || path.empty())
    return std::unexpected{std::string{"Cannot resolve client log directory"}};

  std::error_code ec;
  std::filesystem::create_directories(path, ec);
  if (ec) {
    return std::unexpected{std::format(
        "Cannot create client log directory {}: {} (error {})",
        UtfConvert<char>(path.u16string()), DescribeError(ec), ec.value())};
  }
  return path;
}

}  // namespace client
