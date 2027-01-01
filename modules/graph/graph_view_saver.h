#pragma once

#include "base/time/time_wire_codec.h"

#include <chrono>

#include "base/time_utils.h"

struct GraphViewSaver {
  void Save() {
    scada::Time time =
        scada::base::DecodeDoubleT(graph_.horizontal_axis().range().high());
    scada::Duration span = std::chrono::round<std::chrono::microseconds>(
        std::chrono::duration<double>{
            graph_.horizontal_axis().range().delta()});

    // time scale
    {
      WindowItem& item = definition_.AddItem("TimeScale");
      item.SetString("time", graph_.horizontal_axis().time_fit()
                                 ? std::string("Now")
                                 : SerializeToString(time));
      item.SetString("span", SerializeToString(span));
      item.SetBool("scrollBar", graph_.horizontal_scroll_bar_visible());
    }

    // value scale
    // WindowItem& item = def.AddItem(_T("ValueScale"));
    // panes
    for (auto* pane : graph_.panes()) {
      SavePane(*pane);
    }

    SaveTimeRange(definition_, graph_view_.GetTimeRange());

    if (graph_view_.comparison() != PeriodComparison::kNone) {
      definition_.AddItem("Comparison")
          .SetString("period", PeriodComparisonName(graph_view_.comparison()));
    }

    // Only an operator-pinned canvas colour is persisted. A canvas that simply
    // follows QPalette::Base must not be written out: the stored value would be
    // whatever appearance the profile happened to be saved under, and the
    // loader would then pin the chart to it forever — the view would stop
    // following the OS the first time it was saved.
    if (graph_.canvas_color_overridden()) {
      definition_.AddItem("Graph").SetString(
          "bk_color", scada::aui::ColorToString(
                          graph_.palette().color(graph_.backgroundRole())));
    }
  }

  void SavePane(const GraphPane& pane) {
    {
      WindowItem& item = definition_.AddItem("GraphPane");
      item.SetInt("ix", pane_ix);
      item.SetString("id",
                     static_cast<const MetrixGraph::MetrixPane&>(pane).id);
      item.SetInt("size", pane.size_percent_);
    }

    for (auto* line : pane.plot().lines()) {
      SaveLine(*static_cast<const MetrixGraph::MetrixLine*>(line));
    }

    pane_ix++;
  }

  void SaveLine(const MetrixGraph::MetrixLine& line) {
    // Made again from the comparison on load, so not an item of its own.
    if (line.compared_line)
      return;
    WindowItem& item = definition_.AddItem("Item");
    item.SetString("id", line.id);
    item.SetInt("pane", pane_ix);
    item.SetString("path", line.data_source().GetPath());
    item.SetString("clr", scada::aui::ColorToString(line.color()));
    item.SetInt("width", line.line_weight());
    item.SetInt("dots", line.dots_shown() ? 1 : 0);
    item.SetInt("stepped", line.stepped() ? 1 : 0);
  }

  const MetrixGraph& graph_;
  const GraphView& graph_view_;
  WindowDefinition& definition_;

  int pane_ix = 1;
};
