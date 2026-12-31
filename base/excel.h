#pragma once

#include <optional>
#include <string>

#ifdef _WIN32
#include "base/win/scoped_variant.h"
#include <wrl/client.h>
#else
using HRESULT = int;
using DATE = double;
struct VARIANT {};
struct IDispatch {};
namespace scada::base::win {
class ScopedVariant {
 public:
  void Reset() {}
  template <class T>
  void Set(const T&) {}
};
}  // namespace scada::base::win
namespace Microsoft::WRL {
template <class T>
class ComPtr {
 public:
  T* Get() const { return nullptr; }
};
}  // namespace Microsoft::WRL
#endif

class ExcelSheetModel {
 public:
  ExcelSheetModel() {}
  ExcelSheetModel(int rows, int cols) { SetDataSize(rows, cols); }

  void SetDataSize(int rows, int cols);

  void SetData(int row, int col, scada::base::win::ScopedVariant&& val);
  void SetData(int row, int col, const VARIANT& val);
  void SetData(int row, int col, const std::wstring& val);

  scada::base::win::ScopedVariant data;
  int rows = 0;
  int cols = 0;
};

// A Microsoft Excel started through automation, to export a table to.
class Excel {
 public:
  // True when Excel's automation server is registered on this computer, i.e.
  // `Excel.Application` resolves to a CLSID. Always false off Windows.
  static bool IsAvailable();

  // Starts Excel. Empty when it does not start, and always off Windows.
  static std::optional<Excel> Create();

  void SetVisible(bool visible = true);

  void NewWorkbook();

  // Fills the active sheet. False when Excel does not take the values.
  [[nodiscard]] bool NewSheet(const ExcelSheetModel& sheet);

  Microsoft::WRL::ComPtr<IDispatch> GetRange(const wchar_t* name);

  Microsoft::WRL::ComPtr<IDispatch> excel;
  Microsoft::WRL::ComPtr<IDispatch> workbook;
  Microsoft::WRL::ComPtr<IDispatch> sheet;

 private:
  Excel() = default;
};

// Opens Excel with `sheet` in a new workbook. False when that fails.
[[nodiscard]] bool ShowInExcel(const ExcelSheetModel& sheet);
