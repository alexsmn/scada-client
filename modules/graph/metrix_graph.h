#pragma once

#include "aui/graph.h"
#include "base/any_executor.h"
#include "base/lifetime.h"
#include "graph/metrix_data_source.h"

#include "timed_data/timed_data.h"
#include "timed_data/timed_data_observer.h"
#include <QTimer>

#include <memory>
#include <string>

class TimedDataService;

struct MetrixGraphContext {
  TimedDataService& timed_data_service_;
  // The GUI executor. Handed to every line's MetrixDataSource, whose history
  // continuations mutate this plot and repaint it.
  AnyExecutor executor_;
};

// Returns a new id for a line or a pane of a graph, different from every other
// one made here or on another computer.
std::string NewGraphItemId();

class MetrixGraph : private MetrixGraphContext, public Graph {
 public:
  void UpdateCurBox();

  class MetrixPane;
  class MetrixLine;

  class MetrixWidget : public GraphWidget {
   public:
    explicit MetrixWidget(MetrixPane& pane) : GraphWidget(pane) {}

    MetrixPane& pane() const { return static_cast<MetrixPane&>(pane_); }
  };

  class Legend : public MetrixWidget {
   public:
    explicit Legend(MetrixPane& pane);

    void Update();

#if defined(UI_QT)
    // QWidget
    virtual void paintEvent(QPaintEvent* e) override;
    virtual QSize sizeHint() const override;
#endif

   private:
    scada::DataValue GetCurrentValue(const MetrixDataSource& data_source) const;

#if defined(UI_QT)
    // The value-grid readout: per-series swatch + name and
    // current/min/max/average/at-cursor columns (see graph.html). `ThemedSize`
    // is the size that layout requires for it.
    void PaintThemed(QPainter& painter) const;
    QSize ThemedSize() const;
    // Formats the value at the selected time cursor for `data_source`, or the
    // empty-cell placeholder when no horizontal cursor is set.
    QString ValueAtCursorText(const MetrixDataSource& data_source) const;
#endif

    mutable int title_width_ = 0;
  };

  class MetrixPane : public GraphPane {
   public:
    MetrixGraph& graph() const {
      return static_cast<MetrixGraph&>(GraphPane::graph());
    }
    MetrixLine* primary_line() const {
      return static_cast<MetrixLine*>(plot().primary_line());
    }

    bool show_legend() const { return legend_.get() != NULL; }
    void UpdateLegend();
    void ShowLegend(bool show);

    // Names the pane in the profile for as long as it exists, while its number
    // there changes with the panes above it. Never given to another pane of the
    // graph, so that the web client can tell a closed pane from a renumbered
    // one. A copy of the whole graph, as in a duplicated page, has the same ids.
    std::string id = NewGraphItemId();

   private:
    friend class MetrixGraph;

    std::unique_ptr<Legend> legend_;
  };

  class MetrixLine : public GraphLine {
   public:
    explicit MetrixLine(AnyExecutor executor);
    virtual ~MetrixLine();

    MetrixPane& pane() const {
      return static_cast<MetrixPane&>(GraphLine::plot().pane());
    }
    MetrixGraph& graph() const { return pane().graph(); }

    MetrixDataSource& data_source() SCADA_LIFETIME_BOUND {
      return *data_source_;
    }
    const MetrixDataSource& data_source() const SCADA_LIFETIME_BOUND {
      return *data_source_;
    }

    void UpdateTimeRange();

    std::unique_ptr<MetrixDataSource> data_source_;

    // Names the line in the profile, as MetrixPane::id does a pane: one tag can
    // have several lines.
    std::string id = NewGraphItemId();

    // Set on a comparison line (GraphView::SyncComparisonLines): the line whose
    // earlier period this one draws, dashed in its colour. Never saved as an
    // item. The two are deleted together, since they share an item.
    MetrixLine* compared_line = nullptr;

    // The graph to tell when this line's history arrives. Set by
    // MetrixGraph::NewLine once the line is in a plot; history can be reported
    // before that, when graph() would dereference a null plot.
    MetrixGraph* working_observer_ = nullptr;

   protected:
    // MetrixDataSource::Observer
    virtual void OnDataSourceHistoryChanged() override;
    virtual void OnDataSourceCurrentValueChanged() override;
    virtual void OnDataSourceItemChanged() override;
    virtual void OnDataSourceDeleted() override;

   private:
    // Recomputes the per-band limit marker styles from the data source's limits
    // and the active severity theme, then pushes them to the base GraphLine.
    void UpdateLimitStyles();
  };

  explicit MetrixGraph(MetrixGraphContext&& context);

  MetrixPane* selected_pane() const {
    return static_cast<MetrixPane*>(Graph::selected_pane());
  }
  MetrixLine* primary_line() const {
    MetrixPane* pane = selected_pane();
    return pane ? pane->primary_line() : NULL;
  }

  MetrixLine& NewLine(std::string_view path, MetrixPane& pane);

  // True while any line has not yet received the history its window needs.
  bool working() const;

  // Invoked whenever working() may have changed: after each periodic window
  // update (UpdateData), which also follows lines being added or removed, and
  // whenever a line's history arrives.
  std::function<void()> working_changed_handler;
  MetrixPane& NewPane();

  void UpdateData();

#if defined(UI_QT)
  // Pins the plot canvas to an operator-chosen colour. Unlike the default
  // canvas — which is QPalette::Base and therefore follows the host OS
  // appearance — a colour set here survives both an OS light/dark switch and
  // the theme tokens, because it was asked for deliberately.
  void SetCanvasColor(const QColor& color);

  // Whether SetCanvasColor() pinned the canvas. Only an overridden canvas is
  // worth persisting into the window definition; a canvas that merely follows
  // the palette must not be written out, or it would freeze the appearance the
  // profile happened to be saved under.
  bool canvas_color_overridden() const { return canvas_color_overridden_; }

  // QWidget
  virtual void changeEvent(QEvent* event) override;
#endif

  // Graph — a neutral badge for every series' current value, never a solid
  // badge in the pen colour: a pen may be any colour an operator picked,
  // alarm red included, and a saturated badge on the axis reads as an alarm
  // (docs/client/ux/principles.md §1, backlog 1124). The series is still named
  // by the strip of pen colour graph_qt draws beside a neutral fill.
  QColor GetCurrentValueFill(const GraphLine& line) const override;

 private:
#if defined(UI_QT)
  // Applies the explicit theme's canvas colour, if a theme override is active
  // and the operator has not pinned a colour of their own. A no-op when the
  // canvas already carries the right colour, so it is safe to call from
  // changeEvent().
  void ApplyChartPalette();

  bool canvas_color_overridden_ = false;
#endif

  QTimer update_data_timer_;
};
