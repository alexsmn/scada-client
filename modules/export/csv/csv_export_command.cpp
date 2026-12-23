#include "export/csv/csv_export_command.h"
#include "aui/translation.h"

#include "aui/dialog_service.h"

#include "base/value_util.h"
#include <boost/algorithm/string/replace.hpp>
#ifdef _WIN32
#include "base/win/win_util2.h"
#endif
#include "export/csv/csv_export.h"
#include "export/export_model.h"
#include "main_window/opened_view/opened_view.h"
#include "net/net_executor_adapter.h"
#include "profile/profile.h"

#ifndef _WIN32
#include <cstdlib>
#include <string>
#include <tuple>
#endif

namespace {

// Message-box title. A function, not a constant: Translate() reads the
// installed catalog and so needs a running QApplication.
std::u16string ExportTitle() {
  return Translate("Export");
}

std::filesystem::path MakeFileName(std::u16string_view text) {
  auto result = boost::replace_all_copy(std::u16string{text}, u":", u"-");
  return result;
}

void OpenWithAssociatedProgram(const std::filesystem::path& path) {
#ifdef _WIN32
  win_util::OpenWithAssociatedProgram(path);
#else
#if defined(__APPLE__)
  std::string command = "open '";
#else
  // `open` is macOS's; on Linux it is openvt. xdg-open is the desktop's.
  std::string command = "xdg-open '";
#endif
  for (char ch : path.string()) {
    if (ch == '\'')
      command += "'\\''";
    else
      command += ch;
  }
  command += "'";
  // Best effort: with no handler for the file there is nothing to do.
  std::ignore = std::system(command.c_str());
#endif
}

class CsvExportCommandRun
    : private CsvExportContext,
      public std::enable_shared_from_this<CsvExportCommandRun> {
 public:
  explicit CsvExportCommandRun(CsvExportContext&& context)
      : CsvExportContext{std::move(context)} {
    if (!show_csv_export_dialog)
      show_csv_export_dialog = ShowCsvExportDialog;
  }

  Awaitable<void> Run() { return RunAsync(shared_from_this()); }

 private:
  Awaitable<void> RunAsync(std::shared_ptr<CsvExportCommandRun> /*self*/) {
    const std::string_view kCsvExt[] = {"*.csv"};
    // Named local: Filter::title is a u16string_view, and the dialog reads it
    // after this statement, so it must not view Translate()'s temporary.
    const std::u16string csv_filter_title = Translate("CSV Files");
    const DialogService::Filter kFilters[] = {
        {csv_filter_title, kCsvExt},
    };

    auto file_name = MakeFileName(window_title_);
    file_name += ".csv";

    std::filesystem::path csv_export_dir{
        GetString16(profile_.data(), "csvPath")};
    // A profile saved before backlog 931 holds the previous file itself.
    if (csv_export_dir.extension() == ".csv")
      csv_export_dir = csv_export_dir.parent_path();

    // Named local: SaveParams::title is a u16string_view, so it must not be
    // bound to a temporary that the struct outlives.
    const std::u16string export_title = ExportTitle();
    path_ = co_await dialog_service_.SelectSaveFile({
        .title = export_title,
        .default_path = csv_export_dir / file_name,
        .filters = kFilters,
    });
    // The directory, not the file: the next default is built by appending a
    // file name to it, which made it `old.csv/Title.csv` (backlog 931).
    SetKey(profile_.data(), "csvPath", path_.parent_path().u16string());

    if (IsViewGone())
      co_return;

    // Ask the data whether it can expand before offering the choice. This is a
    // best-effort question: the export itself runs later and is the thing that
    // reports failures, so a view that cannot produce its data right now must
    // not fail here — it would skip the error dialog the export path raises.
    bool can_expand = false;
    try {
      auto export_data = export_model_.GetExportData();
      if (auto* table =
              std::get_if<ExportModel::TableExportData>(&export_data)) {
        can_expand = table->can_expand();
      }
    } catch (const std::runtime_error&) {
      // Do not offer what we could not confirm; the export reports the failure.
    }

    auto params =
        co_await show_csv_export_dialog(dialog_service_, profile_, can_expand);
    if (IsViewGone())
      co_return;
    co_await ExportAsync(params);

    auto open_prompt_result = co_await dialog_service_.RunMessageBox(
        Translate("Export completed. Open the file now?"), ExportTitle(),
        MessageBoxMode::QuestionYesNo);
    if (open_prompt_result == MessageBoxResult::Yes)
      OpenWithAssociatedProgram(path_);

    co_return;
  }

  // Whether `export_model_` went away under a dialog.
  bool IsViewGone() const { return view_alive_ && view_alive_->canceled(); }

  Awaitable<void> ExportAsync(const CsvExportParams& params) {
    std::exception_ptr export_exception;
    try {
      auto export_data = export_model_.GetExportData();

      std::visit([&](auto& data) { ::ExportToCsv(data, params, path_); },
                 export_data);

    } catch (const std::runtime_error&) {
      export_exception = std::current_exception();
    }

    if (export_exception) {
      co_await dialog_service_.RunMessageBox(
          Translate("Export failed."), ExportTitle(), MessageBoxMode::Error);
      std::rethrow_exception(export_exception);
    }

    co_return;
  }

  std::filesystem::path path_;
};

}  // namespace

Awaitable<void> RunCsvExport(CsvExportContext&& context) {
  return std::make_shared<CsvExportCommandRun>(std::move(context))->Run();
}
