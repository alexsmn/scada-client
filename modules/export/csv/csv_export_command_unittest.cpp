#include "export/csv/csv_export_command.h"

#include "aui/dialog_service_mock.h"
#include "aui/models/table_model.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "base/value_util.h"
#include "common/test/scoped_temp_dir.h"
#include "export/export_model.h"
#include "profile/profile.h"

#include <filesystem>
#include <fstream>
#include <gmock/gmock.h>

#include "base/debug_util.h"

using namespace testing;

namespace {

class TestTableModel : public scada::aui::TableModel {
 public:
  int GetRowCount() override { return 1; }

  void GetCell(scada::aui::TableCell& cell) override {
    if (cell.row == 0 && cell.column_id == 1)
      cell.text = u"value";
  }
};

// Completes with `value`, which it owns.
template <class T>
Awaitable<T> Completed(T value) {
  co_return value;
}

template <class T>
auto ReturnAwaitable(T value) {
  return [value = std::move(value)](auto&&...) mutable -> Awaitable<T> {
    co_return std::move(value);
  };
}

template <class T>
Awaitable<T> ThrowAwaitable(std::exception_ptr error) {
  std::rethrow_exception(std::move(error));
  co_return T{};
}

class TestExportModel : public ExportModel {
 public:
  ExportData GetExportData() override {
    ++get_export_data_calls;
    return TableExportData{.model = table_model, .columns = columns};
  }

  TestTableModel table_model;
  std::vector<scada::aui::TableColumn> columns{{.id = 1, .title = u"Name"}};
  int get_export_data_calls = 0;
};

class CsvExportCommandTest : public Test {
 protected:
  Awaitable<void> Run() {
    return RunCsvExport({.executor_ = executor_,
                         .dialog_service_ = dialog_service_,
                         .profile_ = profile_,
                         .export_model_ = export_model_,
                         .window_title_ = u"Test: Window",
                         .show_csv_export_dialog = show_csv_export_dialog_,
                         .view_alive_ = view_.ref()});
  }

  std::string ReadFile(const std::filesystem::path& path) {
    std::ifstream stream{path, std::ios::binary};
    return {std::istreambuf_iterator<char>{stream},
            std::istreambuf_iterator<char>{}};
  }

  // First member: the exported files live under it, and members are destroyed
  // in reverse declaration order.
  scada::ScopedTempDir temp_dir_{"scada_csv_export_test"};

  TestExecutor executor_;
  StrictMock<MockDialogService> dialog_service_;
  Profile profile_;
  TestExportModel export_model_;
  // Stands for the view that owns `export_model_`.
  Cancelation view_;
  CsvExportDialogRunner show_csv_export_dialog_ =
      [](DialogService&, Profile&, bool) -> Awaitable<CsvExportParams> {
    co_return CsvExportParams{};
  };
};

}  // namespace

TEST_F(CsvExportCommandTest, WritesCsvAndPromptsToOpen) {
  const auto export_file_path = temp_dir_.path() / "export.csv";

  EXPECT_CALL(dialog_service_, SelectSaveFile(_))
      .WillOnce([&](const DialogService::SaveParams& params)
                    -> Awaitable<std::filesystem::path> {
        EXPECT_EQ(params.title, u"Export");
        EXPECT_EQ(params.default_path.filename().u16string(),
                  u"Test- Window.csv");
        co_return export_file_path;
      });

  EXPECT_CALL(
      dialog_service_,
      RunMessageBox(
          std::u16string_view{u"Export completed. Open the file now?"},
          std::u16string_view{u"Export"}, MessageBoxMode::QuestionYesNo))
      .WillOnce(ReturnAwaitable(MessageBoxResult::No));

  WaitAwaitable(executor_, Run());

  // The folder is remembered, not the file, so the next default is
  // `<folder>/<title>.csv` rather than `old.csv/<title>.csv` (backlog 931).
  EXPECT_EQ(GetString16(profile_.data(), "csvPath"),
            export_file_path.parent_path().u16string());
  // The default is the system encoding: the bare ANSI text on Windows, UTF-8
  // with a byte-order mark elsewhere (backlog 925). Either way rows end CRLF.
  EXPECT_EQ(ReadFile(export_file_path),
            SystemCsvEncoding().bom + "Name\r\nvalue");
}

TEST_F(CsvExportCommandTest, FileThatCannotBeWrittenIsReported) {
  const auto export_file_path = temp_dir_.path() / "no folder" / "export.csv";

  EXPECT_CALL(dialog_service_, SelectSaveFile(_))
      .WillOnce(ReturnAwaitable(export_file_path));

  EXPECT_CALL(
      dialog_service_,
      RunMessageBox(std::u16string_view{u"Export failed."},
                    std::u16string_view{u"Export"}, MessageBoxMode::Error))
      .WillOnce(ReturnAwaitable(MessageBoxResult::Ok));

  // The strict mock also fails on an offer to open the file.
  WaitAwaitable(executor_, Run());
  EXPECT_FALSE(std::filesystem::exists(export_file_path));
}

TEST_F(CsvExportCommandTest, RejectedSaveDialogStopsExportFlow) {
  bool export_dialog_shown = false;
  show_csv_export_dialog_ = [&](DialogService&, Profile&,
                                bool) -> Awaitable<CsvExportParams> {
    export_dialog_shown = true;
    co_return CsvExportParams{};
  };

  EXPECT_CALL(dialog_service_, SelectSaveFile(_))
      .WillOnce([](const DialogService::SaveParams&)
                    -> Awaitable<std::filesystem::path> {
        return ThrowAwaitable<std::filesystem::path>(
            std::make_exception_ptr(std::exception{}));
      });

  EXPECT_THROW(WaitAwaitable(executor_, Run()), std::exception);
  EXPECT_FALSE(export_dialog_shown);
}

// A dismissed dialog may answer an empty path instead.
TEST_F(CsvExportCommandTest, EmptyPathStopsExportAndKeepsTheFolder) {
  const std::u16string folder = temp_dir_.path().u16string();
  SetKey(profile_.data(), "csvPath", folder);
  bool export_dialog_shown = false;
  show_csv_export_dialog_ = [&](DialogService&, Profile&,
                                bool) -> Awaitable<CsvExportParams> {
    export_dialog_shown = true;
    co_return CsvExportParams{};
  };

  EXPECT_CALL(dialog_service_, SelectSaveFile(_))
      .WillOnce(ReturnAwaitable(std::filesystem::path{}));

  WaitAwaitable(executor_, Run());

  EXPECT_FALSE(export_dialog_shown);
  EXPECT_EQ(GetString16(profile_.data(), "csvPath"), folder);
}

TEST_F(CsvExportCommandTest, RejectedExportDialogStopsBeforeWritingFile) {
  const auto export_file_path = temp_dir_.path() / "export.csv";
  show_csv_export_dialog_ = [](DialogService&, Profile&,
                               bool) -> Awaitable<CsvExportParams> {
    return ThrowAwaitable<CsvExportParams>(
        std::make_exception_ptr(std::exception{}));
  };

  EXPECT_CALL(dialog_service_, SelectSaveFile(_))
      .WillOnce(ReturnAwaitable(export_file_path));

  EXPECT_THROW(WaitAwaitable(executor_, Run()), std::exception);
  EXPECT_FALSE(std::filesystem::exists(export_file_path));
}

// Backlog 727: the model belongs to the view, so nothing may read it once the
// view has closed under one of the export's dialogs.
TEST_F(CsvExportCommandTest, ViewClosedUnderSaveDialogStopsExport) {
  const auto export_file_path = temp_dir_.path() / "export.csv";

  EXPECT_CALL(dialog_service_, SelectSaveFile(_))
      .WillOnce([&](const DialogService::SaveParams&) {
        view_.Cancel();
        return Completed(export_file_path);
      });

  WaitAwaitable(executor_, Run());

  EXPECT_EQ(export_model_.get_export_data_calls, 0);
  EXPECT_FALSE(std::filesystem::exists(export_file_path));
}

TEST_F(CsvExportCommandTest, ViewClosedUnderOptionsDialogStopsExport) {
  const auto export_file_path = temp_dir_.path() / "export.csv";
  show_csv_export_dialog_ = [&](DialogService&, Profile&, bool) {
    view_.Cancel();
    return Completed(CsvExportParams{});
  };

  EXPECT_CALL(dialog_service_, SelectSaveFile(_))
      .WillOnce(ReturnAwaitable(export_file_path));

  WaitAwaitable(executor_, Run());

  // Once, to decide what the options dialog offers.
  EXPECT_EQ(export_model_.get_export_data_calls, 1);
  EXPECT_FALSE(std::filesystem::exists(export_file_path));
}
