#include "modules/summary/summary_view.h"

#include "aui/dialog_service.h"
#include "aui/grid.h"
#include "aui/translation.h"
#include "base/awaitable.h"
#include "base/relative_time_range.h"
#include "base/u16format.h"
#include "controller/controller_delegate.h"
#include "model/node_id_util.h"
#include "modules/node_table/node_table_component.h"
#include "modules/summary/report_result_model.h"
#include "modules/summary/summary_model.h"
#include "modules/summary/summary_report.h"
#include "node_service/node_awaitable.h"
#include "node_service/node_format.h"
#include "node_service/node_service.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "scada/session_service.h"
#include "services/task_manager.h"
#include "ui/common/client_utils.h"

#if defined(UI_QT)
#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QTimeZone>
#include <QVBoxLayout>
#endif

namespace {

// Loads what FormatValue reads of `node`: its properties' values, and the type
// that says which property is which.
Awaitable<void> FetchValueFormat(NodeRef node) {
  co_await node.Fetch(NodeFetchStatus::NodeAndChildren);
  std::ignore = co_await FetchTypeChainStatus(node.type_definition());
  for (const NodeRef& property : node.targets(scada::id::HasProperty))
    co_await property.Fetch(NodeFetchStatus::NodeOnly);
}

constexpr std::pair<unsigned, scada::NumericId> kAggregateCommands[] = {
    {ID_AGGREGATION_COUNT, scada::id::AggregateFunction_Count},
    {ID_AGGREGATION_START, scada::id::AggregateFunction_Start},
    {ID_AGGREGATION_END, scada::id::AggregateFunction_End},
    {ID_AGGREGATION_MIN, scada::id::AggregateFunction_Minimum},
    {ID_AGGREGATION_MAX, scada::id::AggregateFunction_Maximum},
    {ID_AGGREGATION_SUM, scada::id::AggregateFunction_Total},
    {ID_AGGREGATION_AVG, scada::id::AggregateFunction_Average},
    {ID_AGGREGATION_TIME_AVG, scada::id::AggregateFunction_TimeAverage2},
};

constexpr std::pair<unsigned, scada::Duration> kIntervalCommands[] = {
    {ID_INTERVAL_1M, std::chrono::minutes(1)},
    {ID_INTERVAL_5M, std::chrono::minutes(5)},
    {ID_INTERVAL_15M, std::chrono::minutes(15)},
    {ID_INTERVAL_30M, std::chrono::minutes(30)},
    {ID_INTERVAL_1H, std::chrono::hours(1)},
    {ID_INTERVAL_12H, std::chrono::hours(12)},
    {ID_INTERVAL_1D, std::chrono::days(1)},
};

}  // namespace

SummaryView::SummaryView(const ControllerContext& context)
    : ControllerContext{context},
      model_{std::make_shared<SummaryModel>(SummaryModelContext{
          executor_, node_service_, timed_data_service_})} {}

SummaryView::~SummaryView() {
  // The model is shared with the grid and may outlive this controller.
  model_->notice_changed_handler = nullptr;
}

std::unique_ptr<UiView> SummaryView::Init(const WindowDefinition& definition) {
  if (const WindowItem* report = definition.FindItem("Report")) {
    if (const WindowItem* state = definition.FindItem("State"))
      report_grid_state_ = state->attributes;
    return InitReport(NodeIdFromScadaString(report->GetString("path")));
  }

  model_->Load(definition);

  grid_ = new scada::aui::Grid{
      model_,
      std::shared_ptr<scada::aui::HeaderModel>{model_, &model_->row_model()},
      std::shared_ptr<scada::aui::HeaderModel>{model_,
                                               &model_->column_model()}};

  grid_->SetSelectionChangeHandler([this] {
    auto columns = grid_->GetSelectedColumns();
    if (columns.empty())
      selection_.Clear();
    else if (columns.size() == 1)
      selection_.SelectTimedData(model_->timed_data(columns[0]));
    else
      selection_.SelectMultiple();
  });

  selection_.multiple_handler = [this] {
    NodeIdSet node_ids;
    for (int column : grid_->GetSelectedColumns()) {
      if (auto node_id = model_->timed_data(column).node_id();
          !node_id.is_null()) {
        node_ids.emplace(std::move(node_id));
      }
    }
    return node_ids;
  };

  SetGridHandlers();

  if (auto* state = definition.FindItem("State"))
    grid_->RestoreState(state->attributes);

  for (const auto& [command_id, interval] : kIntervalCommands) {
    command_registry_.AddCommand(Command{command_id}
                                     .set_execute_handler([this, interval] {
                                       model_->SetInterval(interval);
                                     })
                                     .set_checked_handler([this, interval] {
                                       return model_->interval() == interval;
                                     }));
  }

  for (const auto& [command_id, aggregate_type] : kAggregateCommands) {
    command_registry_.AddCommand(
        Command{command_id}
            .set_execute_handler([this, aggregate_type = aggregate_type] {
              model_->SetAggregateType(aggregate_type);
            })
            .set_checked_handler([this, aggregate_type = aggregate_type] {
              return !model_->consumption() &&
                     model_->aggregate_type() == aggregate_type;
            }));
  }
  constexpr std::pair<unsigned, PeriodComparison> kCompareCommands[] = {
      {ID_COMPARE_DAY_EARLIER, PeriodComparison::kDayEarlier},
      {ID_COMPARE_WEEK_EARLIER, PeriodComparison::kWeekEarlier},
      {ID_COMPARE_PREVIOUS_PERIOD, PeriodComparison::kPreviousPeriod}};
  for (const auto& [command_id, comparison] : kCompareCommands) {
    command_registry_.AddCommand(
        Command{command_id}
            .set_execute_handler([this, comparison = comparison] {
              model_->SetComparison(model_->comparison() == comparison
                                        ? PeriodComparison::kNone
                                        : comparison);
            })
            .set_checked_handler([this, comparison = comparison] {
              return model_->comparison() == comparison;
            }));
  }
  command_registry_.AddCommand(
      Command{ID_AGGREGATION_CONSUMPTION}
          .set_execute_handler([this] { model_->SetConsumption(); })
          .set_checked_handler([this] { return model_->consumption(); }));

  command_registry_.AddCommand(
      Command{ID_SAVE_AS_REPORT}
          .set_execute_handler([this] { SaveAsReport(); })
          .set_available_handler([this] {
            return session_service_.HasAccessRight(
                scada::AccessRight::kConfigure);
          }));

#if defined(UI_QT)
  // A notice above the grid when the row cap cuts the period, which it used
  // to do silently: a month at 1-minute rows ended ~6.9 days in (backlog 871).
  // It also says when the column cap refused items (backlog 962).
  std::unique_ptr<UiView> contents = MakeContents(/*header=*/nullptr);

  model_->notice_changed_handler = [this] { UpdateTruncationNotice(); };
  UpdateTruncationNotice();

  return contents;
#else
  return std::unique_ptr<UiView>{grid_->CreateParentIfNecessary()};
#endif
}

void SummaryView::SetGridHandlers() {
  grid_->SetContextMenuHandler([this](const scada::aui::Point& point) {
    controller_delegate_.ShowPopupMenu(nullptr, point, true);
  });

  grid_->SetRowHeaderWidth(150);
  grid_->SetRowHeaderVisible(true);
}

std::unique_ptr<UiView> SummaryView::InitReport(
    const scada::NodeId& report_id) {
  report_id_ = report_id;
  // Unit and decimals come from the object as it is configured now; one no
  // longer configured shows the bare number.
  report_model_ = std::make_shared<ReportResultModel>(
      [&node_service = node_service_](const scada::NodeId& node_id,
                                      double value) {
        return FormatValue(node_service.GetNode(node_id), value,
                           scada::Qualifier{});
      });

  grid_ =
      new scada::aui::Grid{report_model_,
                           std::shared_ptr<scada::aui::HeaderModel>{
                               report_model_, &report_model_->row_model()},
                           std::shared_ptr<scada::aui::HeaderModel>{
                               report_model_, &report_model_->column_model()}};
  SetGridHandlers();
  grid_->SetSelectionChangeHandler([this] { SelectReportObject(); });
  selection_.multiple_handler = [this] {
    const OpenContext context =
        report_model_->GetOpenContext(grid_->GetSelectedColumns(), {});
    return NodeIdSet{context.node_ids.begin(), context.node_ids.end()};
  };

#if defined(UI_QT)
  auto* header = new QWidget;
  auto* header_layout = new QHBoxLayout{header};
  auto* label = new QLabel{QString::fromStdU16String(Translate("Period:"))};
  result_box_ = new QComboBox;
  result_box_->setObjectName(QStringLiteral("reportResultBox"));
  result_box_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
  label->setBuddy(result_box_);
  header_layout->addWidget(label);
  header_layout->addWidget(result_box_);
  header_layout->addStretch();
  QObject::connect(result_box_, &QComboBox::activated, grid_,
                   [this](int index) {
                     report_model_->Select(index);
                     UpdateReportHeader();
                   });
  std::unique_ptr<UiView> contents = MakeContents(header);
  UpdateReportHeader();
#else
  std::unique_ptr<UiView> contents{grid_->CreateParentIfNecessary()};
#endif

  LoadReportResults();
  return contents;
}

void SummaryView::LoadReportResults() {
  controller_delegate_.SetWorking(true);
  CoSpawn(executor_, cancelation_,
          [this, cancelation = cancelation_.ref(),
           &history_service = history_service_,
           report_id = report_id_]() mutable -> Awaitable<void> {
            const scada::StatusOr<ReportResults> results =
                co_await ReadReportResults(history_service, report_id);
            if (cancelation.canceled())
              co_return;
            controller_delegate_.SetWorking(false);
            report_model_->SetResults(results);
            RestoreReportGridState();
#if defined(UI_QT)
            UpdateReportHeader();
#endif
            // The numbers are readable without their objects' decimals, so
            // those are fetched after the results are on screen.
            for (const scada::NodeId& node_id : report_model_->GetObjects()) {
              co_await FetchValueFormat(node_service_.GetNode(node_id));
              if (cancelation.canceled())
                co_return;
            }
            report_model_->OnFormatsChanged();
          });
}

void SummaryView::RestoreReportGridState() {
  const int column_count = report_model_->column_model().GetCount();
  if (!report_grid_state_ || column_count == 0)
    return;
  // The grid hides the columns a state does not mention, so one saved for
  // other objects would take a new object's numbers off the screen.
  const boost::json::object* state = report_grid_state_->if_object();
  const boost::json::value* columns =
      state ? state->if_contains("columns") : nullptr;
  if (columns && columns->is_array() &&
      columns->as_array().size() == static_cast<size_t>(column_count)) {
    grid_->RestoreState(*report_grid_state_);
  }
  report_grid_state_.reset();
}

void SummaryView::SelectReportObject() {
  const std::vector<scada::NodeId> node_ids =
      report_model_->GetOpenContext(grid_->GetSelectedColumns(), {}).node_ids;
  if (node_ids.empty())
    selection_.Clear();
  else if (node_ids.size() == 1)
    selection_.SelectNode(node_service_.GetNode(node_ids.front()));
  else
    selection_.SelectMultiple();
}

void SummaryView::SaveAsReport() {
  std::string time_zone;
#if defined(UI_QT)
  // An IANA name on every platform
  // (https://doc.qt.io/qt-6/qtimezone.html#systemTimeZoneId).
  time_zone = QTimeZone::systemTimeZoneId().toStdString();
#endif
  std::optional<SummaryReport> report = MakeSummaryReport(
      *model_, model_->GetExportDescription(), std::move(time_zone));

  CoSpawn(
      executor_, cancelation_,
      [this, cancelation = cancelation_.ref(),
       report = std::move(report)]() mutable -> Awaitable<void> {
        if (!report) {
          co_await dialog_service_.RunMessageBox(
              Translate("The summary has no object to report on. A report "
                        "reads the history of configured objects, not of "
                        "formulas."),
              Translate("Save as Report"), MessageBoxMode::Info);
          co_return;
        }
        if (report->skipped_column_count != 0) {
          co_await dialog_service_.RunMessageBox(
              u16format(Translate("Columns with formulas cannot be reported "
                                  "and are left out: {}"),
                        report->skipped_column_count),
              Translate("Save as Report"), MessageBoxMode::Info);
          if (cancelation.canceled())
            co_return;
        }
        // A failure is reported by the task manager.
        const scada::StatusOr<scada::NodeId> created =
            co_await task_manager_.PostInsertTask(report->node_state);
        // The list, where the report is named and its schedule set.
        if (!cancelation.canceled() && created.ok())
          controller_delegate_.OpenView(WindowDefinition{kReportsWindowInfo});
      });
}

#if defined(UI_QT)
std::unique_ptr<UiView> SummaryView::MakeContents(QWidget* header) {
  truncation_notice_ = new QLabel;
  truncation_notice_->setObjectName(QStringLiteral("summaryTruncationNotice"));
  truncation_notice_->setWordWrap(true);
  truncation_notice_->setContentsMargins(6, 4, 6, 4);

  auto* layout = new QVBoxLayout;
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  if (header)
    layout->addWidget(header);
  layout->addWidget(truncation_notice_);
  layout->addWidget(grid_);
  auto* contents = new QWidget;
  contents->setLayout(layout);
  return std::unique_ptr<UiView>{contents};
}

void SummaryView::UpdateReportHeader() {
  if (!truncation_notice_ || !result_box_)
    return;
  if (result_box_->count() != report_model_->result_count()) {
    result_box_->clear();
    for (int i = 0; i < report_model_->result_count(); ++i) {
      result_box_->addItem(
          QString::fromStdU16String(report_model_->GetResultTitle(i)));
    }
  }
  result_box_->setCurrentIndex(
      report_model_->result_count() == 0 ? -1 : report_model_->selected());
  result_box_->setEnabled(report_model_->result_count() != 0);
  grid_->SetCornerTitle(report_model_->GetFunctionCaption());
  const std::u16string notice = report_model_->GetNotice();
  truncation_notice_->setVisible(!notice.empty());
  truncation_notice_->setText(QString::fromStdU16String(notice));
}
#endif

#if defined(UI_QT)
void SummaryView::UpdateTruncationNotice() {
  if (!truncation_notice_)
    return;
  // The corner names the aggregate; it changes with the same parameters the
  // notice does.
  grid_->SetCornerTitle(model_->GetAggregateCaption());
  const std::u16string notice = model_->GetNotice();
  truncation_notice_->setVisible(!notice.empty());
  if (!notice.empty())
    truncation_notice_->setText(QString::fromStdU16String(notice));
}
#endif

void SummaryView::Save(WindowDefinition& definition) {
  if (report_model_) {
    definition.AddItem("Report").SetString("path",
                                           NodeIdToScadaString(report_id_));
  } else {
    model_->Save(definition);
  }

  // Before the results are here the grid has no columns to save.
  definition.AddItem("State").attributes =
      report_grid_state_ ? *report_grid_state_ : grid_->SaveState();
}

CommandHandler* SummaryView::GetCommandHandler(unsigned command_id) {
  return command_registry_.GetCommandHandler(command_id);
}

ContentsModel* SummaryView::GetContentsModel() {
  return report_model_ ? nullptr : model_.get();
}

TimeModel* SummaryView::GetTimeModel() {
  return report_model_ ? nullptr : model_.get();
}

ExportModel* SummaryView::GetExportModel() {
  if (report_model_)
    return report_model_.get();
  return model_.get();
}

std::optional<OpenContext> SummaryView::GetOpenContext() const {
  const auto& selected_columns = grid_->GetSelectedColumns();
  if (selected_columns.empty())
    return std::nullopt;

  if (report_model_) {
    return report_model_->GetOpenContext(selected_columns,
                                         grid_->GetSelectedRows());
  }

  OpenContext context;

  for (auto i : selected_columns) {
    const auto& timed_data = model_->timed_data(i);
    if (auto node_id = timed_data.node_id(); !node_id.is_null()) {
      context.node_ids.emplace_back(std::move(node_id));
    }
  }

  if (const auto& rows = grid_->GetSelectedRows(); !rows.empty()) {
    auto [min_row, max_row] = std::minmax_element(rows.begin(), rows.end());
    auto start_time = model_->GetRowTime(*min_row);
    auto end_time = model_->GetRowTime(*max_row) + model_->interval();
    context.time_range = scada::RelativeTimeRange{start_time, end_time};
  }

  return context;
}
