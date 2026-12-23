#pragma once

#include "base/cancelation.h"
#include "controller/command_registry.h"
#include "controller/controller.h"
#include "controller/controller_context.h"
#include "controller/selection_model.h"
#include "scada/node_id.h"

#include <boost/json/value.hpp>
#include <memory>
#include <optional>

namespace scada::aui {
class Grid;
}

#if defined(UI_QT)
#include <QComboBox>
#include <QLabel>
#include <QPointer>
#endif

class ExportModel;
class ReportResultModel;
class SummaryModel;

// The operator's table of intervals: either a live Summary over chosen items
// (SummaryModel), or, when the window definition names a scheduled report, the
// results the Server stored for it (ReportResultModel). A stored result is
// finished, so the commands that change what a Summary computes — function,
// interval, period, comparison, items — are not offered on it.
class SummaryView : protected ControllerContext, public Controller {
 public:
  explicit SummaryView(const ControllerContext& context);
  ~SummaryView() override;

  // Controller
  virtual std::unique_ptr<UiView> Init(
      const WindowDefinition& definition) override;
  virtual void Save(WindowDefinition& definition) override;
  virtual CommandHandler* GetCommandHandler(unsigned command_id) override;
  virtual SelectionModel* GetSelectionModel() override { return &selection_; }
  virtual ContentsModel* GetContentsModel() override;
  virtual TimeModel* GetTimeModel() override;
  virtual ExportModel* GetExportModel() override;
  virtual std::optional<OpenContext> GetOpenContext() const override;

 private:
  // Fills the grid from the report `report_id` instead of the live model.
  std::unique_ptr<UiView> InitReport(const scada::NodeId& report_id);
  void LoadReportResults();
  void RestoreReportGridState();
  // Opens one of the selected report columns' objects to the shell.
  void SelectReportObject();
  // Offers what the live Summary shows as a new scheduled report.
  void SaveAsReport();
  void SetGridHandlers();

  SelectionModel selection_{{timed_data_service_}};

  const std::shared_ptr<SummaryModel> model_;
  // Set only while the view shows a scheduled report's results.
  std::shared_ptr<ReportResultModel> report_model_;
  scada::NodeId report_id_;
  // The saved column widths and order, until the results bring the columns they
  // belong to.
  std::optional<boost::json::value> report_grid_state_;
  scada::aui::Grid* grid_ = nullptr;

#if defined(UI_QT)
  void UpdateTruncationNotice();
  // `header` and the notice above the grid, in one widget. `header` may be
  // null.
  std::unique_ptr<UiView> MakeContents(QWidget* header);
  void UpdateReportHeader();

  // A QPointer: the widget tree is owned by the host and can go before this
  // controller, while the model can still change params in between.
  QPointer<QLabel> truncation_notice_;
  // Which of the report's stored results is shown. Report mode only.
  QPointer<QComboBox> result_box_;
#endif

  CommandRegistry command_registry_;

  // Last: drops a read still running when the view closes.
  Cancelation cancelation_;
};
