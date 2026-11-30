#pragma once

#include "base/settings_store.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string_view>

namespace client {

bool IsE2eTestMode();
std::shared_ptr<SettingsStore> CreateE2eSettingsStore();

void ReportE2eStatus(std::string_view status);
void ReportE2eStatusIfUnset(std::string_view status);

std::filesystem::path GetE2eOperatorUseCasesReportPath();
std::filesystem::path GetE2eObjectViewValuesReportPath();
std::filesystem::path GetE2eObjectTreeLabelsReportPath();
std::filesystem::path GetE2eHardwareTreeDevicesReportPath();
std::filesystem::path GetE2eHistoricalTimedDataReportPath();
// End of the historical window the E2E timed-data check must read
// (--test-historical-timed-data-end, a scada::Time internal value).
// The harness passes a timestamp predating the client's launch so live
// monitored-item updates cannot satisfy the check — only history served by
// the server (the historian, in the Cluster topology) can.
std::optional<int64_t> GetE2eHistoricalTimedDataEndTime();
std::filesystem::path GetE2eProfileSaveReportPath();
std::string GetE2eProfileSaveUserId();
// Where the Display menu check reports (--test-display-menu-file): whom the
// session is to, the menu's rows, the view its first row opened, and the
// readings that view's schematic was given. Empty when the check is not
// requested.
std::filesystem::path GetE2eDisplayMenuReportPath();
// How many bindings the Display menu check waits to read with good quality
// (--test-display-menu-readings); 1 when not given or not a positive number.
size_t GetE2eDisplayMenuReadingCount();
// How many rows of the open Table views the same check waits to read with good
// quality (--test-display-menu-table-rows); 0, so it waits for none, when not
// given or not a number.
size_t GetE2eDisplayMenuTableRowCount();
// Where the alarms check reports (--test-alarms-file): the events in the
// client's one alarm list and whether each is acknowledged. Empty when the
// check is not requested.
std::filesystem::path GetE2eAlarmsReportPath();
// How many events the alarms check waits to hold, all acknowledged, before it
// reports done (--test-alarms-count); 1 when not given or not a positive
// number.
size_t GetE2eAlarmsCount();

}  // namespace client
