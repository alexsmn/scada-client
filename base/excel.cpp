#include "base/excel.h"

#include "base/check.h"

#ifdef _WIN32

#include <vector>

#include <format>

// #import "C:\Program Files (x86)\Common Files\Microsoft
// Shared\OFFICE12\MSO.DLL" rename_namespace("A") #import "C:\Program Files
// (x86)\Microsoft Office\Office12\EXCEL.EXE" rename_namespace("A")

namespace {

HRESULT AutoWrap(WORD autoType,
                 VARIANT* pvResult,
                 IDispatch* pDisp,
                 LPCOLESTR ptName,
                 std::vector<VARIANT> args = {}) {
  if (!pDisp)
    return E_POINTER;

  // Variables used...
  DISPPARAMS dp = {NULL, NULL, 0, 0};
  DISPID dispidNamed = DISPID_PROPERTYPUT;
  DISPID dispID;
  HRESULT hr;
  char szName[256];

  // Convert down to ANSI
  WideCharToMultiByte(CP_ACP, 0, ptName, -1, szName, 256, NULL, NULL);

  // Get DISPID for name passed...
  LPOLESTR names[] = {const_cast<LPOLESTR>(ptName)};
  hr = pDisp->GetIDsOfNames(IID_NULL, names, std::size(names),
                            LOCALE_USER_DEFAULT, &dispID);
  if (FAILED(hr)) {
    // sprintf(buf, "IDispatch::GetIDsOfNames(\"%s\") failed w/err 0x%08lx",
    // szName, hr); MessageBox(NULL, buf, "AutoWrap()", 0x10010); _exit(0);
    return hr;
  }

  // Build DISPPARAMS
  dp.cArgs = args.size();
  dp.rgvarg = args.data();

  // Handle special-case for property-puts!
  if (autoType & DISPATCH_PROPERTYPUT) {
    dp.cNamedArgs = 1;
    dp.rgdispidNamedArgs = &dispidNamed;
  }

  // Make the call!
  hr = pDisp->Invoke(dispID, IID_NULL, LOCALE_SYSTEM_DEFAULT, autoType, &dp,
                     pvResult, NULL, NULL);
  if (FAILED(hr)) {
    // sprintf(buf, "IDispatch::Invoke(\"%s\"=%08lx) failed w/err 0x%08lx",
    // szName, dispID, hr); MessageBox(NULL, buf, "AutoWrap()", 0x10010);
    //_exit(0);
    return hr;
  }

  return hr;
}

Microsoft::WRL::ComPtr<IDispatch> GetProperty(IDispatch& object,
                                              const wchar_t* property_name) {
  scada::base::win::ScopedVariant variant;
  AutoWrap(DISPATCH_PROPERTYGET, variant.Receive(), &object,
           const_cast<LPOLESTR>(property_name));
  return Microsoft::WRL::ComPtr<IDispatch>(variant.AsInput()->pdispVal);
}

Microsoft::WRL::ComPtr<IDispatch> GetIndexedProperty(
    IDispatch& object,
    const wchar_t* property_name,
    const VARIANT& index) {
  scada::base::win::ScopedVariant result;
  AutoWrap(DISPATCH_PROPERTYGET, result.Receive(), &object,
           const_cast<LPOLESTR>(property_name), {index});
  return Microsoft::WRL::ComPtr<IDispatch>(result.AsInput()->pdispVal);
}

}  // namespace

// ExcelSheetModel

void ExcelSheetModel::SetDataSize(int rows, int cols) {
  scada::base::Check(rows >= 1);
  scada::base::Check(cols >= 0);

  SAFEARRAYBOUND bounds[2];
  bounds[0].lLbound = 1;
  bounds[0].cElements = rows;
  bounds[1].lLbound = 1;
  bounds[1].cElements = cols;
  data.Set(SafeArrayCreate(VT_VARIANT, 2, bounds));

  this->cols = cols;
  this->rows = rows;
}

void ExcelSheetModel::SetData(int row,
                              int col,
                              scada::base::win::ScopedVariant&& val) {
  LONG ixs[] = {row, col};
  SafeArrayPutElement(data.AsInput()->parray, ixs, val.AsInput());
}

void ExcelSheetModel::SetData(int row, int col, const VARIANT& val) {
  SetData(row, col, scada::base::win::ScopedVariant{val});
}

void ExcelSheetModel::SetData(int row, int col, const std::wstring& val) {
  SetData(row, col, scada::base::win::ScopedVariant{val.c_str()});
}

// Excel

// static
bool Excel::IsAvailable() {
  // A registry lookup, asked on every menu update; Excel being installed while
  // the Client runs is not worth paying that for.
  static const bool available = [] {
    CLSID clsid;
    return SUCCEEDED(CLSIDFromProgID(L"Excel.Application", &clsid));
  }();
  return available;
}

// static
std::optional<Excel> Excel::Create() {
  CLSID clsid;
  if (FAILED(CLSIDFromProgID(L"Excel.Application", &clsid)))
    return std::nullopt;
  Excel result;
  if (FAILED(::CoCreateInstance(clsid, nullptr, CLSCTX_LOCAL_SERVER,
                                IID_PPV_ARGS(&result.excel)))) {
    return std::nullopt;
  }
  return result;
}

void Excel::SetVisible(bool visible) {
  VARIANT x;
  x.vt = VT_I4;
  x.lVal = visible ? 1 : 0;
  AutoWrap(DISPATCH_PROPERTYPUT, NULL, excel.Get(), L"Visible", {x});
}

void Excel::NewWorkbook() {
  scada::base::win::ScopedVariant result;
  AutoWrap(DISPATCH_PROPERTYGET, result.Receive(), excel.Get(), L"Workbooks");
  Microsoft::WRL::ComPtr<IDispatch> books(result.AsInput()->pdispVal);

  result.Reset();
  AutoWrap(DISPATCH_PROPERTYGET, result.Receive(), books.Get(), L"Add");
  workbook = result.AsInput()->pdispVal;
}

Microsoft::WRL::ComPtr<IDispatch> Excel::GetRange(const wchar_t* name) {
  scada::base::win::ScopedVariant parm(name);
  return GetIndexedProperty(*sheet.Get(), L"Range", parm);
}

bool Excel::NewSheet(const ExcelSheetModel& sheet) {
  // sheet = Application.ActiveSheet
  this->sheet = GetProperty(*excel.Get(), L"ActiveSheet");

  // range = sheet.Range[A1:XY]
  auto str = std::format(L"A1:{}{}", static_cast<wchar_t>(L'A' + sheet.cols - 1), sheet.rows);
  auto range = GetRange(str.c_str());

  // range.Value = data
  auto hr =
      AutoWrap(DISPATCH_PROPERTYPUT, NULL, range.Get(), L"Value", {sheet.data});
  if (FAILED(hr))
    return false;

  // auto validation = GetProperty(*GetProperty(*GetRange(L"D2"),
  // L"Validation"), L"Add");

  /*// Set .Saved property of workbook to TRUE so we aren't prompted
  // to save when we tell Excel to quit...
  {
    VARIANT x;
    x.vt = VT_I4;
    x.lVal = 1;
    AutoWrap(DISPATCH_PROPERTYPUT, NULL, pXlBook, L"Saved", x);
  }

  // Tell Excel to quit (i.e. App.Quit)
  AutoWrap(DISPATCH_METHOD, NULL, pXlApp, L"Quit");*/
  return true;
}

#else

void ExcelSheetModel::SetDataSize(int rows, int cols) {
  this->rows = rows;
  this->cols = cols;
}

void ExcelSheetModel::SetData(int, int, scada::base::win::ScopedVariant&&) {}

void ExcelSheetModel::SetData(int, int, const VARIANT&) {}

void ExcelSheetModel::SetData(int, int, const std::wstring&) {}

// static
bool Excel::IsAvailable() {
  return false;
}

// static
std::optional<Excel> Excel::Create() {
  return std::nullopt;
}

void Excel::SetVisible(bool) {}

void Excel::NewWorkbook() {}

bool Excel::NewSheet(const ExcelSheetModel&) {
  return false;
}

Microsoft::WRL::ComPtr<IDispatch> Excel::GetRange(const wchar_t*) {
  return {};
}

#endif

bool ShowInExcel(const ExcelSheetModel& sheet) {
  std::optional<Excel> excel = Excel::Create();
  if (!excel)
    return false;
  excel->NewWorkbook();
  if (!excel->NewSheet(sheet))
    return false;
  excel->SetVisible();
  return true;
}
