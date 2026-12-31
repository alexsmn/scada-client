#include "graph/graph_view.h"
#include "aui/translation.h"
#include "base/time/time_wire_codec.h"
#include "base/time_utils.h"

#include "aui/dialog_service.h"
#include "aui/qt/color_dialog.h"
#include "aui/qt/trend_pens.h"
#include "base/check.h"
#include "common/formula_util.h"
#include "controller/controller_delegate.h"
#include "controller/selection_model.h"
#include "graph/graph_empty_state.h"
#include "graph/graph_export_table.h"
#include "graph/graph_setup_dialog.h"
#include "graph/graph_view_loader.h"
#include "graph/graph_view_saver.h"
#include "modules/time_range/time_range_dialog.h"
#include "node_service/node_service.h"
#include "resources/common_resources.h"

#include <algorithm>
#include <cmath>
#include <list>
#include <optional>
#include <vector>

#if defined(UI_QT)
#include <QImage>
#include <QPainter>
#include <QScrollBar>
#endif

// GraphView

GraphView::GraphView(const ControllerContext& context)
    : ControllerContext{context} {}

GraphView::~GraphView() = default;

std::unique_ptr<UiView> GraphView::Init(const WindowDefinition& definition) {
  graph_ = new MetrixGraph(MetrixGraphContext{timed_data_service_, executor_});
  empty_state_ = new GraphEmptyState{*graph_};
  // The graph is owned by the view widget, which the shell destroys before
  // this controller, so the handler never outlives `this`.
  graph_->working_changed_handler = [this] {
    controller_delegate_.SetWorking(graph_->working());
  };

  GraphViewLoader{.definition_ = definition,
                  .profile_ = profile_,
                  .graph_ = *graph_,
                  .graph_view_ = *this}
      .Read();

  graph_->horizontal_axis().SetScrollRange(graph_->horizontal_axis().range());
  graph_->UpdateData();

  for (GraphPane* pane : graph_->panes()) {
    static_cast<MetrixGraph::MetrixPane*>(pane)->ShowLegend(true);
  }

  // Select first item.
  if (!graph_->panes().empty())
    graph_->SelectPane(graph_->panes().front());

  OnGraphSelectPane();

  // Don't set controller until graph is initialized.
  graph_->set_controller(this);

  graph_->SetContextMenuHandler([this](const scada::aui::Point& point) {
    controller_delegate_.ShowPopupMenu(nullptr, point, true);
  });

  command_registry_.AddCommand(
      Command{ID_NOW}
          .set_execute_handler([this] { ScrollToNow(); })
          .set_checked_handler(
              [this] { return graph_->horizontal_axis().time_fit(); }));

  command_registry_.AddCommand(
      Command{ID_GRAPH_ADD_PANE}.set_execute_handler([this] {
        controller_delegate_.SetModified(true);
        graph_->NewPane();
        // TODO: Recover prompt.
        //      PromptBegin(View::GetWindowHandle(),
        //          pane.rect_.left + 10, pane.rect_.top + 10);
      }));

  const Command::EnabledHandler selected_pane_enabled_handler = [this] {
    return !!graph_->selected_pane();
  };

  command_registry_.AddCommand(
      Command{ID_GRAPH_DELETE_PANE}
          .set_execute_handler([this] { DeleteSelectedPane(); })
          .set_enabled_handler(selected_pane_enabled_handler));

  command_registry_.AddCommand(
      Command{ID_VIEW_LEGEND}
          .set_execute_handler([this] { ToggleLegend(); })
          .set_enabled_handler(selected_pane_enabled_handler)
          .set_checked_handler([this] {
            return graph_->selected_pane() &&
                   graph_->selected_pane()->show_legend();
          }));

  command_registry_.AddCommand(
      Command{ID_GRAPH_ZOOM}
          .set_execute_handler([this] { ToggleZoom(); })
          .set_enabled_handler(selected_pane_enabled_handler)
          .set_checked_handler([this] {
            return graph_->selected_pane() &&
                   graph_->selected_pane()->plot().zooming();
          }));

  const Command::EnabledHandler line_enabled_handler = [this] {
    return !!graph_->selected_pane();
  };

  command_registry_.AddCommand(Command{ID_GRAPH_COLOR}
                                   .set_execute_handler([this] {
                                     CoSpawn(executor_, cancelation_, [this] {
                                       return ChooseLineColor();
                                     });
                                   })
                                   .set_enabled_handler(line_enabled_handler));

  command_registry_.AddCommand(
      Command{ID_GRAPH_SETUP}.set_execute_handler([this] {
        CoSpawn(executor_, cancelation_, [this] { return SetupLine(); });
      }));

  command_registry_.AddCommand(
      Command{ID_EXPORT_IMAGE}.set_execute_handler([this] {
        CoSpawn(executor_, cancelation_, [this] { return SaveImageAs(); });
      }));

  command_registry_.AddCommand(
      Command{ID_GRAPH_BK_COLOR}.set_execute_handler([this] {
        CoSpawn(executor_, cancelation_, [this] { return ChooseGraphColor(); });
      }));

  command_registry_.AddCommand(
      Command{ID_GRAPH_DOTS}
          .set_execute_handler([this] { ToggleLineProperty(ID_GRAPH_DOTS); })
          .set_enabled_handler(line_enabled_handler)
          .set_checked_handler([this] {
            return graph_->primary_line() &&
                   graph_->primary_line()->dots_shown();
          }));

  command_registry_.AddCommand(
      Command{ID_GRAPH_STEPS}
          .set_execute_handler([this] { ToggleLineProperty(ID_GRAPH_STEPS); })
          .set_enabled_handler(line_enabled_handler)
          .set_checked_handler([this] {
            return graph_->primary_line() && graph_->primary_line()->stepped();
          }));

  constexpr std::pair<unsigned, PeriodComparison> kCompareCommands[] = {
      {ID_COMPARE_DAY_EARLIER, PeriodComparison::kDayEarlier},
      {ID_COMPARE_WEEK_EARLIER, PeriodComparison::kWeekEarlier},
      {ID_COMPARE_PREVIOUS_PERIOD, PeriodComparison::kPreviousPeriod}};
  for (const auto& [command_id, comparison] : kCompareCommands) {
    command_registry_.AddCommand(
        Command{command_id}
            .set_execute_handler([this, comparison = comparison] {
              SetComparison(comparison_ == comparison ? PeriodComparison::kNone
                                                      : comparison);
              controller_delegate_.SetModified(true);
            })
            .set_checked_handler([this, comparison = comparison] {
              return comparison_ == comparison;
            }));
  }

  command_registry_.AddCommand(
      Command{ID_GRAPH_SCROLL_BAR}
          .set_execute_handler([this] {
            bool new_visible = !graph_->horizontal_scroll_bar_visible();
            graph_->SetHorizontalScrollBarVisible(new_visible);
            profile_.graph_view.default_scroll_bar = new_visible;
          })
          .set_checked_handler(
              [this] { return graph_->horizontal_scroll_bar_visible(); }));

  // The series' colour and display flags are the shell Inspector's to render,
  // through GetSeriesModel() — this view returns the bare chart. It carried a
  // SeriesInspector of its own down the right edge until 2026-08-30, which put
  // two inspectors on screen naming the same series where trend.html draws one.
  return std::unique_ptr<UiView>{graph_};
}

// GraphView — ExportModel

ExportModel::ExportData GraphView::GetExportData() {
  std::vector<GraphExportSeries> series;
  // A comparison line's values moved to where the line draws them, so a row
  // holds the shown period's value beside the earlier one. Kept until the
  // table has taken its snapshot. A list, so the spans stay valid.
  std::list<std::vector<scada::DataValue>> shifted_values;
  scada::Time from = scada::kNullTime;
  scada::Time to = scada::kNullTime;
  if (graph_) {
    // What is on screen: the visible range, every line of every pane.
    const GraphRange& range = graph_->horizontal_axis().range();
    from = scada::base::DecodeDoubleT(range.low());
    to = scada::base::DecodeDoubleT(range.high());
    for (GraphPane* pane : graph_->panes()) {
      for (GraphLine* graph_line : pane->plot().lines()) {
        const auto& data_source =
            static_cast<MetrixGraph::MetrixLine&>(*graph_line).data_source();
        const TimedDataSpec& timed_data = data_source.timed_data();
        std::span<const scada::DataValue> values = timed_data.values();
        if (const scada::Duration shift = data_source.time_shift();
            shift != scada::Duration::zero()) {
          auto& shifted =
              shifted_values.emplace_back(values.begin(), values.end());
          for (scada::DataValue& value : shifted) {
            value.source_timestamp += shift;
            value.server_timestamp += shift;
          }
          values = shifted;
        }
        series.push_back(GraphExportSeries{
            .title = data_source.title(),
            .values = values,
            .format = [&timed_data](const scada::DataValue& value) {
              return timed_data.GetValueString(value.value, value.qualifier,
                                               ValueFormat{0});
            }});
      }
    }
  }
  export_table_ = std::make_unique<GraphExportTable>(series, from, to);
  return TableExportData{*export_table_, export_table_->columns()};
}

// GraphView — ImageExportModel

QSize GraphView::GetImageSize() const {
  return graph_ ? graph_->size() : QSize{};
}

void GraphView::RenderImage(QPainter& painter) {
  if (!graph_)
    return;
  // The hint tells an operator how to fill the graph on screen; a printed or
  // saved picture of an empty graph should show the empty graph, not the hint.
  const bool hint_shown = empty_state_ && !empty_state_->isHidden();
  if (hint_shown)
    empty_state_->hide();
  graph_->render(&painter);
  if (hint_shown)
    empty_state_->show();
}

bool GraphView::SaveImage(const std::filesystem::path& path) {
  const QSize size = GetImageSize();
  if (size.isEmpty())
    return false;
  QImage image{size, QImage::Format_ARGB32_Premultiplied};
  image.fill(Qt::transparent);
  {
    QPainter painter{&image};
    RenderImage(painter);
  }
  return image.save(QString::fromStdU16String(path.u16string()), "PNG");
}

Awaitable<void> GraphView::SaveImageAs() {
  const CancelationRef alive = cancelation_.ref();
  static constexpr std::string_view kPngExtensions[] = {"png"};
  // A file-name suffix, not words an operator reads.
  static constexpr char kPngSuffix[] = ".png";
  // Named locals: SaveParams holds views, which must not outlive temporaries.
  const std::u16string title = Translate("Save as Image...");
  const std::u16string filter_title = Translate("PNG image");
  const DialogService::Filter filters[] = {
      {.title = filter_title, .extensions = kPngExtensions}};
  std::filesystem::path default_path{MakeTitle()};
  default_path += kPngSuffix;
  std::filesystem::path path = co_await dialog_service_.SelectSaveFile(
      {.title = title, .default_path = default_path, .filters = filters});
  // The view can be closed under the dialog.
  if (alive.canceled() || path.empty())
    co_return;
  if (!SaveImage(path)) {
    co_await dialog_service_.RunMessageBox(
        Translate("The image could not be saved."), title,
        MessageBoxMode::Error);
  }
}

// GraphView — SeriesModel

bool GraphView::HasSeries() const {
  return GetConfigurableLine() != nullptr;
}

scada::aui::Color GraphView::GetSeriesColor() const {
  MetrixGraph::MetrixLine* line = GetConfigurableLine();
  return line ? scada::aui::Color{line->color()}
              : scada::aui::Color{scada::aui::ColorCode::Transparent};
}

void GraphView::SetSeriesColor(scada::aui::Color color) {
  MetrixGraph::MetrixLine* line = GetConfigurableLine();
  if (!line)
    return;

  line->SetColor(color.qcolor());
  controller_delegate_.SetModified(true);
  NotifySeriesChanged();
}

bool GraphView::IsSeriesOnOwnPane() const {
  MetrixGraph::MetrixLine* line = GetConfigurableLine();
  // "Own pane" is true when the series is alone in its pane.
  return line && line->plot().lines().size() == 1;
}

bool GraphView::AreSeriesDotsShown() const {
  MetrixGraph::MetrixLine* line = GetConfigurableLine();
  return line && line->dots_shown();
}

bool GraphView::IsSeriesStepped() const {
  MetrixGraph::MetrixLine* line = GetConfigurableLine();
  return line && line->stepped();
}

void GraphView::NotifySeriesChanged() {
  RestyleComparisonLines();
  UpdateEmptyState();
  if (change_handler)
    change_handler();
}

bool GraphView::HasAnyLine() const {
  return std::ranges::any_of(graph_->panes(), [](const GraphPane* pane) {
    return !pane->plot().lines().empty();
  });
}

void GraphView::UpdateEmptyState() {
  if (!empty_state_)
    return;
  const bool empty = !HasAnyLine();
  empty_state_->setVisible(empty);
  // Panes created after the hint stack above it.
  if (empty)
    empty_state_->raise();
}

bool GraphView::FindColor(scada::aui::Color color) const {
  for (auto* pane : graph_->panes()) {
    for (auto* line : pane->plot().lines())
      if (scada::aui::Color{line->color()} == color)
        return true;
  }
  return false;
}

scada::aui::Color GraphView::NewColor() const {
  const QColor background_color =
      graph_->palette().color(graph_->backgroundRole());

  // White and Transparent are how the profile spells "no default pen chosen"
  // (Profile::GraphView::default_color starts at White).
  const scada::aui::Color default_color = profile_.graph_view.default_color;
  const QColor preferred = default_color == scada::aui::ColorCode::White ||
                                   scada::aui::IsTransparent(default_color)
                               ? QColor{}
                               : default_color.qcolor();

  std::vector<QColor> used;
  for (auto* pane : graph_->panes()) {
    for (auto* line : pane->plot().lines())
      used.push_back(line->color());
  }

  return scada::aui::Color{
      ChooseNewPenColor(preferred, background_color, used)};
}

void GraphView::Save(WindowDefinition& definition) {
  GraphViewSaver{
      .graph_ = *graph_, .graph_view_ = *this, .definition_ = definition}
      .Save();
}

void GraphView::DeleteSelectedPane() {
  MetrixGraph::MetrixPane* pane = graph_->selected_pane();
  // No pane selected (user selection); nothing to delete.
  if (!pane)
    return;

  // Deselect current pane.
  GraphPane* next = graph_->GetNextPane(pane);
  if (!next)
    next = graph_->GetPrevPane(pane);
  graph_->SelectPane(next);

  // Delete pane.
  ClearPane(*pane);
  graph_->DeletePane(*pane);

  // ClearPane/DeletePane frees the pane's lines, one of which the Inspector's
  // series section may still be reporting (the SelectPane above refreshed it
  // while the doomed pane still existed). Re-derive from the now-current pane —
  // the same post-mutation refresh RemoveContainedItem does — so the next read
  // of this model does not reach a freed line.
  OnGraphSelectPane();

  controller_delegate_.SetModified(true);
}

void GraphView::SetComparison(PeriodComparison comparison) {
  comparison_ = comparison;
  SyncComparisonLines();
}

void GraphView::SyncComparisonLines() {
  // "Previous period" is the span on screen now; it is fixed when the lines
  // are made, so panning does not slide the earlier period along.
  const scada::Duration shift = PeriodComparisonShift(
      comparison_,
      std::chrono::duration_cast<scada::Duration>(std::chrono::duration<double>{
          graph_->horizontal_axis().range().delta()}));
  const std::u16string suffix = PeriodComparisonSuffix(comparison_);

  for (GraphPane* graph_pane : graph_->panes()) {
    auto& pane = static_cast<MetrixGraph::MetrixPane&>(*graph_pane);
    // Copied: deleting and adding lines changes the plot's list.
    const std::vector<GraphLine*> lines{pane.plot().lines().begin(),
                                        pane.plot().lines().end()};
    std::vector<MetrixGraph::MetrixLine*> originals;
    for (GraphLine* graph_line : lines) {
      auto& line = static_cast<MetrixGraph::MetrixLine&>(*graph_line);
      if (line.compared_line)
        pane.plot().DeleteLine(line);
      else
        originals.push_back(&line);
    }

    if (comparison_ == PeriodComparison::kNone)
      continue;

    for (MetrixGraph::MetrixLine* original : originals) {
      MetrixGraph::MetrixLine& twin =
          graph_->NewLine(original->data_source().GetPath(), pane);
      twin.compared_line = original;
      twin.set_dashed(true);
      twin.data_source().SetTimeShift(shift, suffix);
      twin.UpdateTimeRange();
    }
  }

  RestyleComparisonLines();
  for (GraphPane* pane : graph_->panes())
    static_cast<MetrixGraph::MetrixPane*>(pane)->UpdateLegend();
}

void GraphView::RestyleComparisonLines() {
  for (GraphPane* pane : graph_->panes()) {
    for (GraphLine* graph_line : pane->plot().lines()) {
      auto& line = static_cast<MetrixGraph::MetrixLine&>(*graph_line);
      if (const MetrixGraph::MetrixLine* original = line.compared_line) {
        line.SetColor(original->color());
        line.SetLineWeight(original->line_weight());
        line.set_dots_shown(original->dots_shown());
        line.set_stepped(original->stepped());
      }
    }
  }
}

void GraphView::ClearPane(MetrixGraph::MetrixPane& pane) {
  const GraphPlot::Lines& lines = pane.plot().lines();
  while (!lines.empty()) {
    MetrixGraph::MetrixLine& line =
        static_cast<MetrixGraph::MetrixLine&>(*lines.front());
    // TODO: Check if there are still another lines for this item.
    NotifyContainedItemChanged(line.data_source().node_id(), false);
    pane.plot().DeleteLine(line);
  }
}

MetrixGraph::MetrixLine* GraphView::GetConfigurableLine() const {
  if (MetrixGraph::MetrixLine* line = graph_->primary_line())
    return line;

  for (auto* pane : graph_->panes()) {
    if (auto* line =
            static_cast<MetrixGraph::MetrixPane*>(pane)->primary_line())
      return line;
  }

  return nullptr;
}

void GraphView::AddContainedItem(const scada::NodeId& node_id, unsigned flags) {
  auto color = NewColor();

  MetrixGraph::MetrixPane* pane = nullptr;

  // find first empty pane
  for (auto* p : graph_->panes()) {
    if (p->plot().lines().empty()) {
      pane = static_cast<MetrixGraph::MetrixPane*>(p);
      break;
    }
  }

  if (!pane && !(flags & APPEND))
    pane = graph_->selected_pane();

  if (!pane)
    pane = &graph_->NewPane();

  const auto& lines = pane->plot().lines();
  if (!lines.empty()) {
    // empty selected pane
    color = lines.front()->color();
    ClearPane(*pane);
  }

  std::string path = MakeNodeIdFormula(node_id);

  auto& line =
      graph_->NewLine(path, *static_cast<MetrixGraph::MetrixPane*>(pane));
  line.SetColor(color.native_color());
  line.SetLineWeight(profile_.graph_view.default_width);
  line.UpdateTimeRange();
  graph_->horizontal_axis().Fit();
  SyncComparisonLines();

  NotifyContainedItemChanged(line.data_source().node_id(), true);

  pane->ShowLegend(true);
  OnGraphSelectPane();

  controller_delegate_.SetTitle(MakeTitle());
  controller_delegate_.SetModified(true);
}

std::u16string GraphView::MakeTitle() const {
  MetrixGraph::MetrixLine* line =
      !graph_->panes().empty()
          ? static_cast<MetrixGraph::MetrixLine*>(
                graph_->panes().front()->plot().primary_line())
          : nullptr;
  return line ? line->data_source().title() : Translate("No item");
}

void GraphView::OnGraphSelectPane() {
  MetrixGraph::MetrixLine* line =
      graph_->selected_pane()
          ? static_cast<MetrixGraph::MetrixPane*>(graph_->selected_pane())
                ->primary_line()
          : nullptr;
  if (line)
    selection_.SelectTimedData(line->data_source().timed_data());
  else
    selection_.Clear();

  NotifySeriesChanged();
}

scada::RelativeTimeRange GraphView::GetTimeRange() const {
  auto start =
      scada::base::DecodeDoubleT(graph_->horizontal_axis().range().low());
  scada::Time end;
  if (!graph_->horizontal_axis().time_fit())
    end = scada::base::DecodeDoubleT(graph_->horizontal_axis().range().high());
  return scada::RelativeTimeRange{start, end};
}

NodeIdSet GraphView::GetContainedItems() const {
  NodeIdSet items;
  for (auto* pane : graph_->panes()) {
    for (auto* graph_line : pane->plot().lines()) {
      auto& line = static_cast<MetrixGraph::MetrixLine&>(*graph_line);
      const auto& node_id = line.data_source().node_id();
      if (!node_id.is_null())
        items.insert(node_id);
    }
  }
  return items;
}

void GraphView::RemoveContainedItem(const scada::NodeId& node_id) {
  for (auto i = graph_->panes().begin(); i != graph_->panes().end();) {
    auto& pane = **i++;
    const auto& lines = pane.plot().lines();
    for (auto j = lines.begin(); j != lines.end();) {
      auto& line = static_cast<MetrixGraph::MetrixLine&>(**j++);

      if (line.data_source().node_id() == node_id)
        pane.plot().DeleteLine(line);
    }

    // Delete pane if empty. But don't delete last one.
    if (pane.plot().lines().empty()) {
      if (&pane == graph_->selected_pane())
        graph_->SelectPane(nullptr);
      graph_->DeletePane(pane);
    }
  }

  // All lines corresponding to |item| were removed.
  NotifyContainedItemChanged(node_id, false);
  OnGraphSelectPane();
}

CommandHandler* GraphView::GetCommandHandler(unsigned command_id) {
  return command_registry_.GetCommandHandler(command_id);
}

void GraphView::ScrollToNow() {
  if (graph_->horizontal_axis().time_fit())
    return;

  graph_->horizontal_axis().SetTimeFit(true);

#if defined(UI_QT)
  graph_->update();
#endif

  controller_delegate_.SetModified(true);
}

void GraphView::ToggleLegend() {
  MetrixGraph::MetrixPane* pane = graph_->selected_pane();
  if (!pane)
    return;

  pane->ShowLegend(!pane->show_legend());

  controller_delegate_.SetModified(true);
}

void GraphView::ToggleLineProperty(unsigned command_id) {
  MetrixGraph::MetrixLine* line = graph_->primary_line();
  if (!line)
    return;

  switch (command_id) {
    case ID_GRAPH_DOTS:
      line->set_dots_shown(!line->dots_shown());
      break;
    case ID_GRAPH_STEPS:
      line->set_stepped(!line->stepped());
      break;
    default:
      scada::base::NotReached();
  }

  controller_delegate_.SetModified(true);
  NotifySeriesChanged();
}

void GraphView::ToggleZoom() {
  if (!graph_->selected_pane())
    return;

  graph_->selected_pane()->plot().set_zooming(
      !graph_->selected_pane()->plot().zooming());

  if (graph_->selected_pane()->plot().zooming()) {
    graph_->horizontal_axis().SetTimeFit(false);
    prezoom_horizontal_range_ = graph_->horizontal_axis().range();
  } else {
    UndoZoom();
  }
}

void GraphView::SetTimeRange(const scada::RelativeTimeRange& range) {
  bool time_fit = range.follows_now();
  auto [start_time, end_time] = scada::ToTimeRange(range, /*now=*/scada::Now());
  double low = scada::base::EncodeDoubleT(start_time);
  double high = time_fit ? graph_->horizontal_axis().scroll_range().high()
                         : scada::base::EncodeDoubleT(end_time);
  graph_->horizontal_axis().SetRange(GraphRange{low, high, GraphRange::TIME});
  graph_->horizontal_axis().SetTimeFit(time_fit);

  controller_delegate_.SetModified(true);
}

void GraphView::OnLineItemChanged(GraphLine& line) {
  if (&line == graph_->primary_line())
    controller_delegate_.SetTitle(MakeTitle());

  auto& metrix_line = static_cast<MetrixGraph::MetrixLine&>(line);
  auto node_id = metrix_line.data_source().node_id();
  NotifyContainedItemChanged(node_id, true);

  NotifySeriesChanged();
}

void GraphView::UndoZoom() {
  graph_->horizontal_axis().SetRange(prezoom_horizontal_range_);
  graph_->horizontal_axis().SetTimeFit(true);

  for (auto* pane : graph_->panes()) {
    pane->vertical_axis().UpdateRange();
  }
}

void GraphView::OnGraphModified() {
  controller_delegate_.SetModified(true);

  // update defaults
  scada::Duration span =
      scada::base::DecodeDoubleT(graph_->horizontal_axis().range().high()) -
      scada::base::DecodeDoubleT(graph_->horizontal_axis().range().low());
  if (InSeconds(span) >= 1)
    profile_.graph_view.default_span = span;
}

Awaitable<void> GraphView::ChooseLineColor() {
  const CancelationRef alive = cancelation_.ref();
  MetrixGraph::MetrixLine* line = graph_->primary_line();
  if (!line)
    co_return;

  const std::optional<QColor> color =
      co_await scada::aui::ChooseColor(line->color(), graph_);
  if (alive.canceled() || !color)
    co_return;

  // The line may be gone by now, or another one be the primary line.
  if (line == graph_->primary_line())
    SetSeriesColor(*color);
}

Awaitable<void> GraphView::SetupLine() {
  const CancelationRef alive = cancelation_.ref();
  MetrixGraph::MetrixLine* line = GetConfigurableLine();

  const GraphSetupDialog current{
      .color = line ? scada::aui::Color{line->color()}
                    : profile_.graph_view.default_color,
      .line_weight_ =
          line ? line->line_weight() : profile_.graph_view.default_width};
  const std::optional<GraphSetupDialog> setup =
      co_await RunGraphSetupDialog(dialog_service_, current);
  // The view can be closed under the dialog.
  if (alive.canceled() || !setup)
    co_return;

  profile_.graph_view.default_color = setup->color;
  profile_.graph_view.default_width = setup->line_weight_;

  // The line may be gone by now, or another one be the configurable line.
  if (line && line == GetConfigurableLine()) {
    line->SetColor(setup->color.qcolor());
    line->SetLineWeight(setup->line_weight_);
    controller_delegate_.SetModified(true);
    NotifySeriesChanged();
  }
}

Awaitable<void> GraphView::ChooseGraphColor() {
  const CancelationRef alive = cancelation_.ref();
  const std::optional<QColor> color = co_await scada::aui::ChooseColor(
      graph_->palette().color(graph_->backgroundRole()), graph_);
  if (alive.canceled() || !color)
    co_return;

  SetGraphColor(*color);
  controller_delegate_.SetModified(true);
}

void GraphView::SetGraphColor(scada::aui::Color color) {
  graph_->SetCanvasColor(color.qcolor());
}

void GraphView::OnSelectedCursorChanged() {
  graph_->UpdateCurBox();
}

void GraphView::OnGraphActivated() {
  controller_delegate_.Focus();
}
