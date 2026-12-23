#pragma once

#include "base/any_executor.h"

#include "base/awaitable.h"
#include "base/cancelation.h"
#include "export/csv/csv_export_util.h"

#include <functional>
#include <optional>
#include <string>

class DialogService;
class ExportModel;
class Profile;

// The bool is whether the data being exported has grouped rows to expand; the
// dialog offers the option only then.
using CsvExportDialogRunner =
    std::function<Awaitable<CsvExportParams>(DialogService&, Profile&, bool)>;

struct CsvExportContext {
  AnyExecutor executor_;
  DialogService& dialog_service_;
  Profile& profile_;
  ExportModel& export_model_;
  std::u16string window_title_;
  CsvExportDialogRunner show_csv_export_dialog;
  // Canceled when the view owning `export_model_` is gone; the export then
  // stops at its next step. Unset when the caller keeps the model alive.
  std::optional<CancelationRef> view_alive_;
};

// Asks where and how to export, writes the file and offers to open it.
Awaitable<void> RunCsvExport(CsvExportContext&& context);
