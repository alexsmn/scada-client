#pragma once

#include "common/node_state.h"

#include <optional>
#include <string>

class SummaryModel;

// A Summary turned into a scheduled report.
struct SummaryReport {
  // The new report, ready for TaskManager::PostInsertTask.
  scada::NodeState node_state;
  // How many of the Summary's columns it leaves out: a report reads the history
  // of configured objects, so a formula has no place in it.
  int skipped_column_count = 0;
};

// Makes a report called `name` that repeats what `model` shows: its objects,
// function, interval, comparison and period, by the clock of the IANA zone
// `time_zone`. A period that is not a day, a week or a month becomes the
// previous day. It runs as often as its period, at the type's default time.
// Nullopt when no column can be reported.
std::optional<SummaryReport> MakeSummaryReport(SummaryModel& model,
                                               std::u16string name,
                                               std::string time_zone);
