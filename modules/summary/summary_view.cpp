#include "modules/summary/summary_view.h"

#include "aui/dialog_service.h"
#include "aui/grid.h"
#include "base/relative_time_range.h"
#include "controller/controller_delegate.h"
#include "modules/summary/summary_model.h"
#include "profile/window_definition.h"
#include "resources/common_resources.h"
#include "ui/common/client_utils.h"

#if defined(UI_QT)
#include <QLabel>
#include <QVBoxLayout>
#endif

namespace {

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

  grid_->SetContextMenuHandler([this](const scada::aui::Point& point) {
    controller_delegate_.ShowPopupMenu(nullptr, point, true);
  });

  grid_->SetRowHeaderWidth(150);
  grid_->SetRowHeaderVisible(true);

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

#if defined(UI_QT)
  // A notice above the grid when the row cap cuts the period, which it used
  // to do silently: a month at 1-minute rows ended ~6.9 days in (backlog 871).
  // It also says when the column cap refused items (backlog 962).
  truncation_notice_ = new QLabel;
  truncation_notice_->setObjectName(QStringLiteral("summaryTruncationNotice"));
  truncation_notice_->setWordWrap(true);
  truncation_notice_->setContentsMargins(6, 4, 6, 4);

  auto* layout = new QVBoxLayout;
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(truncation_notice_);
  layout->addWidget(grid_);
  auto* contents = new QWidget;
  contents->setLayout(layout);

  model_->notice_changed_handler = [this] { UpdateTruncationNotice(); };
  UpdateTruncationNotice();

  return std::unique_ptr<UiView>{contents};
#else
  return std::unique_ptr<UiView>{grid_->CreateParentIfNecessary()};
#endif
}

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
  model_->Save(definition);

  definition.AddItem("State").attributes = grid_->SaveState();
}

CommandHandler* SummaryView::GetCommandHandler(unsigned command_id) {
  return command_registry_.GetCommandHandler(command_id);
}

ContentsModel* SummaryView::GetContentsModel() {
  return model_.get();
}

TimeModel* SummaryView::GetTimeModel() {
  return model_.get();
}

ExportModel* SummaryView::GetExportModel() {
  return model_.get();
}

std::optional<OpenContext> SummaryView::GetOpenContext() const {
  const auto& selected_columns = grid_->GetSelectedColumns();
  if (selected_columns.empty())
    return std::nullopt;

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
