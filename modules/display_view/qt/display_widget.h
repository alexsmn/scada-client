#pragma once

#include "base/lifetime.h"
#include "display_view/display_live_data.h"
#include "display_view/display_runtime.h"

#include <QImage>
#include <QPoint>
#include <QRectF>
#include <QSize>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Shows a VDS or Modus SDE/XSDE display, with live equipment state on it.
//
// The renderer arrives as a LOADED shared library, not as linked source
// (ADR 0013): `display`'s SOURCE is never published, and the public Qt client
// has to build. Its binary is published separately, which is what makes a
// loaded library the answer rather than a missing feature. So the document is
// rendered into a BGRA buffer this widget owns and then drawn into the widget's
// painter, rather than painted into that painter directly.
//
// That costs what ADR 0012 phase 3 had bought and ADR 0013 states outright: a
// zoomed schematic scales a bitmap where the linked facade re-rendered as
// vector. What is kept is device-pixel-ratio correctness -- the buffer is
// allocated at the widget's own DPR and tagged with it, so the drawing is
// sharp on a retina screen even though it is a bitmap.
//
// Pure geometry and naming helpers (no widget state) so the selection maths
// can be unit-tested without a running QApplication.

// Maps a page-coordinate rectangle into the widget's own coordinates.
//
// Page Y grows upward and widget Y downward, so the rectangle is flipped about
// the page height; this is the exact inverse of the widget->page mapping the
// hit test uses, and the two must stay that way or the halo lands somewhere
// the click did not. Returns a null rect for a degenerate page or widget,
// which callers treat as "nothing to draw".
QRectF DisplayPageRectToWidget(const DisplayRect& page_rect,
                               const DisplayRect& page_bounds,
                               QSize widget_size);

// What to call a selected shape in operator-facing chrome.
//
// The authored name first -- it is the tag the operator knows the device by,
// and it is also the data-source binding -- then the drawn text, which is what
// a shape with no name shows on the diagram. Empty when the shape offers
// neither, in which case the chrome says nothing rather than inventing an id.
QString DisplayShapeLabel(const DisplayShapeHit& hit);

// What a double click asks for, in turn: what it names itself, then `click`,
// what the click it began with named. Of that, a command stays only on an
// object the double click names too: one that finds no alarm on a breaker must
// not command the breaker beside it.
std::vector<DisplayAction> DoubleClickActions(
    std::vector<DisplayAction> double_click,
    std::vector<DisplayAction> click);

// A document that will not open is not an error the operator can act on
// through a dialog, so the failure is painted where the display would have
// been — the same treatment the plugin-era widget gave a missing library.
class DisplayWidget : public QWidget {
  Q_OBJECT

 public:
  explicit DisplayWidget(QWidget* parent = nullptr);
  ~DisplayWidget() override;

  // Opens `path`, choosing the parser with `kind`. Returns false and paints
  // the reason on failure.
  bool Open(const std::filesystem::path& path,
            DisplayDocumentKind kind = DisplayDocumentKind::kAuto);

  const QString& error_message() const SCADA_LIFETIME_BOUND {
    return error_message_;
  }
  const std::filesystem::path& path() const SCADA_LIFETIME_BOUND {
    return path_;
  }
  QString title() const { return title_; }

  // Called when the operator's selection changes: with the shape under the
  // click, or nullopt when the click landed on bare page and cleared it.
  //
  // It carried only the data source until ADR 0012 phase 5. The whole hit
  // travels now because the host needs more than the binding -- the status
  // strip names the shape -- and because a *cleared* selection has no data
  // source to report at all, which is why the old signature could not express
  // one.
  using SelectionCallback =
      std::function<void(const std::optional<DisplayShapeHit>& hit)>;
  void set_selection_callback(SelectionCallback callback) {
    selection_callback_ = std::move(callback);
  }

  // The shape the operator last clicked, or nullopt when the selection is
  // clear. Painted as the accent halo over the authored drawing.
  const std::optional<DisplayShapeHit>& selection() const SCADA_LIFETIME_BOUND {
    return selection_;
  }

  // Makes `data_source` the object the selected shape stands for, one of those
  // its menu names. Does nothing without a selection.
  void SelectObjectOfShape(const std::string& data_source);

  using DoubleClickCallback = std::function<void()>;
  void set_double_click_callback(DoubleClickCallback callback) {
    double_click_callback_ = std::move(callback);
  }

  // Called when the operator asks for a menu, by the right button or the
  // keyboard's menu key: with the screen position, and the items the display
  // itself has there (none for a Modus display). Without it the request goes to
  // the parent widget.
  using MenuCallback =
      std::function<void(const QPoint& global_pos,
                         const std::vector<DisplayAction>& actions)>;
  void set_menu_callback(MenuCallback callback) {
    menu_callback_ = std::move(callback);
  }

  // Called with what the display may do when the operator clicks a shape of it,
  // or double-clicks: never empty, and the first there is anything to do for is
  // the one to do. Where a shape answers to a double click too, its click waits
  // to see whether it becomes one; a double click then names the click's
  // actions after its own. A click is a press and a release at one place
  // without a modifier key: a click with one only picks shapes.
  using ActionCallback =
      std::function<void(const std::vector<DisplayAction>& actions)>;
  void set_action_callback(ActionCallback callback) {
    action_callback_ = std::move(callback);
  }

  // The data sources the open document's bindings name, once each — a Modus
  // document's binding keys, a VDS document's tag addresses — and empty while
  // nothing is open.
  std::vector<std::string> DataSources() const;

  // Sets custom property `label` to `value` on every shape the open
  // document's data sources are bound to, the first shape per source, that
  // has it -- what re-points a faceplate at another object (backlog 1205).
  // Returns how many shapes took it: zero when none has the property, nothing
  // is open, or the runtime is older than display ABI 5. The readings shown
  // so far are dropped, and the data sources may have changed: read
  // DataSources() again. Repaints.
  int SetFaceplateParameter(std::string_view label, std::string_view value);

  // Shows one data source's latest reading: `state` drives the elements bound
  // to a position, `text` (when not empty) the ones bound to a value, and
  // `quality` marks a reading that is not good. Repaints.
  void SetDataSourceReading(std::string_view data_source,
                            std::string_view state,
                            std::string_view text,
                            int32_t quality);

  // Shows one data source's latest reading: the number for a Vidicon shape's
  // formulas, and the position and text for a Modus element, with its
  // quality. Repaints.
  void ShowReading(const DisplayDataSourceReading& reading);

  // The latest reading `ShowReading` handed the open document for
  // `data_source`, or nullopt when none has. The runtime draws a reading but
  // cannot report one back, so this is how a check outside the widget (the
  // client's E2E display-menu hook) learns what the schematic was given.
  std::optional<DisplayDataSourceReading> LastReading(
      std::string_view data_source) const;

  // Frames the elements bound to `data_source` in the theme's
  // critical-severity colour while `marked`, for an unacknowledged alarm; the
  // host toggles it with its blinker. Repaints.
  void SetAlarmMarked(std::string_view data_source, bool marked);

  // The hyperlink of the selected element (a Modus `гиперссылка`, as
  // authored), or empty when nothing with one is selected.
  std::string SelectionHyperlink() const;

  // Selects the first element bound to `data_source`, exactly as clicking it
  // would — the selection callback runs — and returns false when no element
  // is bound to it.
  bool SelectDataSourceElement(std::string_view data_source);

  // Makes a layout give the widget the open page's aspect ratio
  // (heightForWidth) rather than stretch the drawing to the space it has --
  // for a faceplate in a narrow column. Off by default: a schematic window
  // sizes the widget itself, by its zoom.
  void set_keep_aspect(bool keep_aspect);

  // Draws the document without its white page, over the widget's parent --
  // for a faceplate in a panel. Applies to the open document and every one
  // opened after. Needs a display runtime at ABI 5; an older one keeps the
  // page white.
  void set_transparent_page(bool transparent_page);

  QSize sizeHint() const override;
  bool hasHeightForWidth() const override;
  int heightForWidth(int width) const override;

 protected:
  void paintEvent(QPaintEvent* event) override;
  void mousePressEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void focusOutEvent(QFocusEvent* event) override;
  void mouseDoubleClickEvent(QMouseEvent* event) override;
  void contextMenuEvent(QContextMenuEvent* event) override;
  void showEvent(QShowEvent* event) override;
  void hideEvent(QHideEvent* event) override;

 private:
  void PaintMessage(QPainter& painter, const QString& message) const;
  void PaintSelection(QPainter& painter) const;
  QPointF WidgetToPage(const QPoint& point) const;
  // What the display offers at widget position `point`.
  std::vector<DisplayAction> ActionsAt(const QPoint& point,
                                       DisplayTrigger trigger);
  // Reports what the display does on a click at `point`, when it does, or holds
  // it while it may still become a double click.
  void TriggerClick(const QPoint& point);
  // Forgets the held click: the operator has gone on to something else. Returns
  // what it asked for.
  std::vector<DisplayAction> TakeHeldClick();
  void ReportActions(const std::vector<DisplayAction>& actions);
  void SetSelection(std::optional<DisplayShapeHit> selection);

  // Has the whole drawing rendered again and painted.
  void Redraw();
  // Has one part of the page rendered again and painted.
  void RedrawRegion(const DisplayRect& region);
  // Brings `frame_` up to date, rendering all of it when `whole`.
  bool RenderFrame(bool whole, DisplayError* error);
  // Draws the blinking shapes of the open document as they are at this moment
  // and waits for the next turn, while the widget is on screen.
  void Blink();

  std::unique_ptr<DisplayRuntimeDocument> document_;
  std::filesystem::path path_;
  QString title_;
  QString error_message_;

  // The buffer the runtime paints into, reused across paints so a repaint does
  // not reallocate. Its size is the widget's size in DEVICE pixels.
  QImage frame_;
  // Nothing in `frame_` can be kept: a reading or the document changed.
  bool frame_stale_ = true;
  // The part of the page that changed since `frame_` was rendered.
  std::optional<DisplayRect> stale_region_;
  // Fires at the next turn of the document's blinking.
  QTimer blink_timer_;

  std::optional<DisplayShapeHit> selection_;
  // The page point of the press that made it.
  QPointF picked_at_;

  // What `ShowReading` last handed `document_`, per data source; cleared when
  // a document opens.
  std::map<std::string, DisplayDataSourceReading, std::less<>> readings_;

  bool keep_aspect_ = false;
  bool transparent_page_ = false;

  SelectionCallback selection_callback_;
  DoubleClickCallback double_click_callback_;
  MenuCallback menu_callback_;
  ActionCallback action_callback_;

  // What a click asked for, until it is known not to be a double click.
  std::vector<DisplayAction> held_click_;
  QTimer held_click_timer_;
  // When the last double click was, by the events' own clock, and where.
  std::optional<quint64> double_clicked_at_;
  QPoint double_click_pos_;

  // Where a click that may act was pressed, until it is released.
  std::optional<QPoint> press_pos_;
  // Where the right button went down, until its menu is asked for: on Windows
  // that is as it goes up, when the pointer may be over another shape.
  std::optional<QPoint> menu_pos_;
};
