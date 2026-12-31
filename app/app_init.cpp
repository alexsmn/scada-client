#include "app/app_init.h"

#include "model/node_id_util.h"
#include "opcua_bridge/conversion.h"
#include "services/core_ui_text.h"

#include "base/boost_log_init.h"
#include "base/client_paths.h"
#include "base/path_service.h"
#include "base/program_options.h"
#include "base/utf_convert.h"
#ifdef _WIN32
#include "base/win/dump.h"
#endif
#include "common/common_paths.h"

#ifdef _WIN32
#include <Windows.h>
#endif
#include <filesystem>
#include <format>
#include <string>
#include <system_error>

namespace {

std::expected<void, std::string> CreateLogDirectory(
    const std::filesystem::path& path) {
  std::error_code error;
  std::filesystem::create_directories(path, error);
  if (error) {
    return std::unexpected{std::format(
        "Cannot create client log directory {}: {} (error {})",
        UtfConvert<char>(path.u16string()), error.message(), error.value())};
  }
  return {};
}

void InitE2eLogPathOverride() {
  auto log_dir = client::GetOptionValue("test-log-dir");
  if (!log_dir.empty())
    scada::base::PathService::Override(client::DIR_LOG, log_dir);
}

#ifdef _WIN32
LONG WINAPI ProcessUnhandledException(_EXCEPTION_POINTERS* exception) {
  auto name = GetDumpFileName("client");

  std::filesystem::path base_path;
  scada::base::PathService::Get(client::DIR_LOG, &base_path);
  auto path = base_path / name;

  DumpException(path.c_str(), *exception);

  return EXCEPTION_EXECUTE_HANDLER;
}
#endif

}  // namespace

void InitCrashDump() {
#ifdef _WIN32
  SetUnhandledExceptionFilter(ProcessUnhandledException);
#endif
}

// Path service must be initialized before calling this function.
std::expected<void, std::string> InitLogging() {
  std::filesystem::path log_path;
  if (!scada::base::PathService::Get(client::DIR_LOG, &log_path) ||
      log_path.empty()) {
    return std::unexpected{std::string{"Cannot resolve client log directory"}};
  }
  if (auto created = CreateLogDirectory(log_path); !created)
    return created;

  {
    auto path = log_path / "components.log";
    InitBoostLogging({.path = path});
  }
  return {};
}

AppInit::AppInit(int argc, char* argv[]) {
  client::InitProgramOptions(argc, argv);

  scada::RegisterPathProvider();
  scada::RegisterModelNamespaceResolver();
  // Core and common hold no operator-facing wording for status codes, quality
  // flags, booleans or common's fallback labels; the client's tables supply
  // it. Installed here, but only called at display time — after
  // InstalledTranslation loads the .qm.
  InstallCoreUiText();
  // ExtensionObject equality compares payloads through the bridge's codec.
  scada::opcua_bridge::InstallExtensionObjectEncoder();
  client::RegisterPathProvider();
  InitE2eLogPathOverride();

  InitCrashDump();
  status_ = InitLogging();
}

AppInit::~AppInit() {
  ShutdownBoostLogging();
}
