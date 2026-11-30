#include "base/e2e_test_hooks.h"

#include "base/file_settings_store.h"
#include "base/program_options.h"

#include <atomic>
#include <charconv>
#include <fstream>

namespace client {
namespace {

constexpr std::string_view kTestSettingsFileOption = "test-settings-file";
constexpr std::string_view kTestStatusFileOption = "test-status-file";
constexpr std::string_view kTestOperatorUseCasesFileOption =
    "test-operator-use-cases-file";
constexpr std::string_view kTestObjectViewValuesFileOption =
    "test-object-view-values-file";
constexpr std::string_view kTestObjectTreeLabelsFileOption =
    "test-object-tree-labels-file";
constexpr std::string_view kTestHardwareTreeDevicesFileOption =
    "test-hardware-tree-devices-file";
constexpr std::string_view kTestHistoricalTimedDataFileOption =
    "test-historical-timed-data-file";
constexpr std::string_view kTestHistoricalTimedDataEndOption =
    "test-historical-timed-data-end";
constexpr std::string_view kTestProfileSaveFileOption =
    "test-profile-save-file";
constexpr std::string_view kTestProfileSaveUserIdOption =
    "test-profile-save-user-id";
constexpr std::string_view kTestDisplayMenuFileOption =
    "test-display-menu-file";
constexpr std::string_view kTestDisplayMenuReadingsOption =
    "test-display-menu-readings";
constexpr std::string_view kTestDisplayMenuTableRowsOption =
    "test-display-menu-table-rows";
constexpr std::string_view kTestAlarmsFileOption = "test-alarms-file";
constexpr std::string_view kTestAlarmsCountOption = "test-alarms-count";

std::atomic_bool& GetStatusReported() {
  static std::atomic_bool status_reported = false;
  return status_reported;
}

std::filesystem::path GetOptionPath(std::string_view option_name) {
  auto value = GetOptionValue(option_name);
  return value.empty() ? std::filesystem::path{} : std::filesystem::path{value};
}

void WriteFile(const std::filesystem::path& path, std::string_view contents) {
  if (path.empty())
    return;

  std::error_code ec;
  if (path.has_parent_path())
    std::filesystem::create_directories(path.parent_path(), ec);

  std::ofstream output{path, std::ios::binary | std::ios::trunc};
  if (!output)
    return;
  output << contents;
}

}  // namespace

bool IsE2eTestMode() {
  return !GetOptionValue(kTestSettingsFileOption).empty();
}

std::shared_ptr<SettingsStore> CreateE2eSettingsStore() {
  auto path = GetOptionPath(kTestSettingsFileOption);
  if (path.empty())
    return {};
  return std::make_shared<FileSettingsStore>(std::move(path));
}

void ReportE2eStatus(std::string_view status) {
  WriteFile(GetOptionPath(kTestStatusFileOption), status);
  GetStatusReported().store(true);
}

void ReportE2eStatusIfUnset(std::string_view status) {
  bool expected = false;
  if (GetStatusReported().compare_exchange_strong(expected, true)) {
    WriteFile(GetOptionPath(kTestStatusFileOption), status);
  }
}

std::filesystem::path GetE2eOperatorUseCasesReportPath() {
  return GetOptionPath(kTestOperatorUseCasesFileOption);
}

std::filesystem::path GetE2eObjectViewValuesReportPath() {
  return GetOptionPath(kTestObjectViewValuesFileOption);
}

std::filesystem::path GetE2eObjectTreeLabelsReportPath() {
  return GetOptionPath(kTestObjectTreeLabelsFileOption);
}

std::filesystem::path GetE2eHardwareTreeDevicesReportPath() {
  return GetOptionPath(kTestHardwareTreeDevicesFileOption);
}

std::filesystem::path GetE2eHistoricalTimedDataReportPath() {
  return GetOptionPath(kTestHistoricalTimedDataFileOption);
}

std::optional<int64_t> GetE2eHistoricalTimedDataEndTime() {
  const std::string value = GetOptionValue(kTestHistoricalTimedDataEndOption);
  if (value.empty())
    return std::nullopt;
  try {
    return std::stoll(value);
  } catch (const std::exception&) {
    return std::nullopt;
  }
}

std::filesystem::path GetE2eProfileSaveReportPath() {
  return GetOptionPath(kTestProfileSaveFileOption);
}

std::string GetE2eProfileSaveUserId() {
  return GetOptionValue(kTestProfileSaveUserIdOption);
}

std::filesystem::path GetE2eDisplayMenuReportPath() {
  return GetOptionPath(kTestDisplayMenuFileOption);
}

size_t GetE2eDisplayMenuReadingCount() {
  const std::string value = GetOptionValue(kTestDisplayMenuReadingsOption);
  size_t count = 0;
  const auto [end, error] =
      std::from_chars(value.data(), value.data() + value.size(), count);
  if (error != std::errc{} || end != value.data() + value.size() || count == 0)
    return 1;
  return count;
}

std::filesystem::path GetE2eAlarmsReportPath() {
  return GetOptionPath(kTestAlarmsFileOption);
}

size_t GetE2eAlarmsCount() {
  const std::string value = GetOptionValue(kTestAlarmsCountOption);
  size_t count = 0;
  const auto [end, error] =
      std::from_chars(value.data(), value.data() + value.size(), count);
  if (error != std::errc{} || end != value.data() + value.size() || count == 0)
    return 1;
  return count;
}

size_t GetE2eDisplayMenuTableRowCount() {
  const std::string value = GetOptionValue(kTestDisplayMenuTableRowsOption);
  size_t count = 0;
  const auto [end, error] =
      std::from_chars(value.data(), value.data() + value.size(), count);
  if (error != std::errc{} || end != value.data() + value.size())
    return 0;
  return count;
}

}  // namespace client
