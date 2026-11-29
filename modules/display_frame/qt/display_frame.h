#pragma once

#include <QPoint>
#include <QSize>
#include <QString>
#include <QWidget>

#include <boost/signals2/connection.hpp>

namespace scada {
class SessionService;
}
class QLabel;
class QScrollArea;
class DisplayWidget;

// Pure zoom helpers (no widget state) so the frame's scaling maths can be
// unit-tested without a running QApplication.

// Clamps a zoom factor to the frame's supported range. Values outside
// [kMinZoom, kMaxZoom] would either collapse the page to nothing or blow the
// scroll area up past what QWidget sizes allow.
double ClampDisplayZoom(double zoom);

// The zoom factor that fits a page of `natural` size inside `viewport` while
// preserving aspect ratio (contain). Returns 1.0 for degenerate inputs so an
// unmeasured viewport shows the page at 100% rather than vanishing.
double DisplayFitFactor(QSize natural, QSize viewport);

// The zoom factor rendered as the toolbar's integer percent label (e.g. 1.0 ->
// 100). Rounds to the nearest percent.
int DisplayZoomPercent(double zoom);

// Live-data sources for the display frame's bay strips. All optional: when a
// pointer is null the corresponding strip is omitted, so the frame degrades to
// just the toolbar + diagram.
// The display frame's live sources. Until 2026-11-28 it also fed two bay
// strips under the drawing, a Measurements watch and Recent events; the
// selected elements now read in the Inspector, and the drawing's events in the
// Events pane's «События этого окна» scope
// (docs/client/ux/view-detail-consolidation.md, slice 3).
struct DisplayFrameContext {
  // Drives the toolbar's Live pill: "Live" while connected, "Offline"
  // otherwise. Without one the pill reads "Live" unconditionally, which is
  // what every frame did until backlog 911 — so the host should supply it.
  scada::SessionService* session_service = nullptr;
  // True when the renderer colours equipment by the single-line tokens
  // (single_line_style.h), so the equipment-state legend describes what is on
  // screen. False — every renderer today, whose drawing keeps its authored
  // colours — hides the legend: a Modus mimic's yellow, green and red phases
  // read against a key that names none of them (UX audit 2026-11-25, 5.5).
  bool single_line_palette = false;
};

// A reshelled chrome frame around a schematic (single-line) display renderer.
//
// It wraps the cross-platform VDS renderer widget with the workbench display
// toolbar — a Live indicator, a hotspot breadcrumb, and a zoom / fit / 100% /
// export control — and nothing else: the drawing has the tab's whole height.
// Matches docs/product/ui-mockups/screens/substation-display.html. The diagram
// geometry is unchanged: the frame only hosts the renderer in a scrollable
// viewport whose zoom scales the rendered page.
//
// Opt-in: construct this only under the reshell UX theme (see
// WrapDisplayInFrame).
class DisplayFrame : public QWidget {
  Q_OBJECT

 public:
  // `diagram` is reparented into the frame's scroll viewport (the frame takes
  // ownership). `breadcrumb` is the human-readable display location shown at
  // the toolbar's left (typically the display title); it may be empty.
  // `data_context` supplies the live sources (all optional).
  DisplayFrame(DisplayWidget* diagram,
               QString breadcrumb,
               DisplayFrameContext data_context,
               QWidget* parent = nullptr);
  ~DisplayFrame() override;

 protected:
  // Refits on the scroll viewport's own resize (installed as an event filter),
  // not the frame's — the viewport is sized only after the frame's layout runs,
  // so keying off the frame resize would fit against a stale viewport size.
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void BuildToolbar(const QString& breadcrumb);
  void BuildLegend();
  QSize DiagramNaturalSize() const;
  void ApplyZoom();
  void RefitToViewport();
  void SetZoom(double zoom);
  void ExportImage();

  void UpdateLiveIndicator(bool connected);

  DisplayFrameContext data_context_;

  DisplayWidget* diagram_ = nullptr;
  QScrollArea* scroll_ = nullptr;
  QLabel* zoom_label_ = nullptr;
  QLabel* live_indicator_ = nullptr;
  boost::signals2::scoped_connection session_state_connection_;

  // Floats over the diagram's viewport rather than sitting in the layout, the
  // way the mockup draws it; repositioned on every viewport resize.
  QWidget* legend_ = nullptr;

  double zoom_ = 1.0;
  // While true, the page is kept fitted to the viewport on every resize. The
  // first explicit zoom / 100% action pins the zoom and clears this.
  bool fit_ = true;
};

// Wraps `diagram` in a DisplayFrame. Ownership of the returned widget
// transfers to the caller; the returned frame owns `diagram`.
QWidget* WrapDisplayInFrame(DisplayWidget* diagram,
                            QString breadcrumb,
                            DisplayFrameContext data_context);
