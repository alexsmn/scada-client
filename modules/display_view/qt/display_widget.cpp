#include "display_view/qt/display_widget.h"

#include "aui/qt/theme_qt.h"
#include "aui/translation.h"
#include "display_view/display_live_data.h"
#include "scada/date_time.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iterator>
#include <utility>

namespace {

// The selection halo, in widget pixels, from the mockup's SVG: a solid rect on
// the symbol bounds and a dashed one 6px outside it.
// docs/product/ui-mockups/screens/substation-display.html draws exactly this
// pair around the selected breaker (a 30x30 rect at 2.5px, a 42x42 at 1.5px
// with a 4-3 dash and .8 opacity).
//
// Widget pixels rather than page units on purpose: the halo is chrome, so it
// keeps its weight as the operator zooms, the way a focus ring does. A page-
// unit halo would thin out to nothing at Fit on a large schematic.
constexpr double kSelectionInnerWidth = 2.5;
constexpr double kSelectionOuterWidth = 1.5;
constexpr double kSelectionOuterMargin = 6.0;
constexpr double kSelectionOuterOpacity = 0.8;

QString Tr(std::string_view text) {
  return QString::fromStdU16String(Translate(text));
}

uint32_t PackRgb(const QColor& colour) {
  return static_cast<uint32_t>(colour.rgb()) & 0x00FFFFFFu;
}

// The equipment-state palette, from the active theme's tokens. Installed on
// every document: a VDS display recolours bound shapes with it, and a Modus
// display uses only its quality colours, to mark a reading that is not good
// (backlog 915). These are ISA-101 process colours with fixed values, so they
// do not follow the OS accent.
DisplayStatePalette ThemeStatePalette() {
  const scada::aui::ThemeTokens& tokens = scada::aui::ActiveThemeTokens();
  return {
      .sl_live = PackRgb(tokens.sl_live),
      .sl_energized = PackRgb(tokens.sl_energized),
      .sl_closed = PackRgb(tokens.sl_closed),
      .sl_open = PackRgb(tokens.sl_open),
      .bad = PackRgb(tokens.bad),
      .uncertain = PackRgb(tokens.uncertain),
  };
}

int SizeHintDimension(double value, int fallback) {
  if (!std::isfinite(value) || value <= 0)
    return fallback;
  return static_cast<int>(std::clamp(std::ceil(value), 1.0, 8192.0));
}

// The object `action` is on: of an alarm tag, the one it watches.
std::string ActionObject(const DisplayAction& action) {
  return DisplayAlarmTagObject(action.target).value_or(action.target);
}

}  // namespace

std::vector<DisplayAction> DoubleClickActions(
    std::vector<DisplayAction> double_click,
    std::vector<DisplayAction> click) {
  const auto is_other = [&double_click](const DisplayAction& action) {
    return action.kind != DisplayActionKind::kOpenDisplay &&
           std::ranges::none_of(
               double_click, [&action](const DisplayAction& own) {
                 return own.kind != DisplayActionKind::kOpenDisplay &&
                        ActionObject(own) == ActionObject(action);
               });
  };
  std::erase_if(click, is_other);
  std::ranges::move(click, std::back_inserter(double_click));
  return double_click;
}

QRectF DisplayPageRectToWidget(const DisplayRect& page_rect,
                               const DisplayRect& page_bounds,
                               QSize widget_size) {
  if (!std::isfinite(page_bounds.w) || !std::isfinite(page_bounds.h) ||
      page_bounds.w <= 0 || page_bounds.h <= 0 || widget_size.width() <= 0 ||
      widget_size.height() <= 0) {
    return {};
  }
  if (!std::isfinite(page_rect.x) || !std::isfinite(page_rect.y) ||
      !std::isfinite(page_rect.w) || !std::isfinite(page_rect.h)) {
    return {};
  }

  const double scale_x = widget_size.width() / page_bounds.w;
  const double scale_y = widget_size.height() / page_bounds.h;

  // The page rect's own top edge is the one with the LARGER page y, because
  // page y grows upward. Mapping both edges and taking the span keeps that
  // straight whatever sign the height has.
  const double top = (page_bounds.h - (page_rect.y + page_rect.h)) * scale_y;
  const double bottom = (page_bounds.h - page_rect.y) * scale_y;

  return QRectF{QPointF{page_rect.x * scale_x, std::min(top, bottom)},
                QSizeF{page_rect.w * scale_x, std::abs(bottom - top)}};
}

QString DisplayShapeLabel(const DisplayShapeHit& hit) {
  if (!hit.name.empty())
    return QString::fromStdString(hit.name);
  return QString::fromStdString(hit.text);
}

DisplayWidget::DisplayWidget(QWidget* parent) : QWidget{parent} {
  setFocusPolicy(Qt::ClickFocus);
  blink_timer_.setSingleShot(true);
  // A coarse timer may be 5% late, which shows beside another drawing.
  blink_timer_.setTimerType(Qt::PreciseTimer);
  connect(&blink_timer_, &QTimer::timeout, this, [this] { Blink(); });
  held_click_timer_.setSingleShot(true);
  connect(&held_click_timer_, &QTimer::timeout, this,
          [this] { ReportActions(TakeHeldClick()); });
}

DisplayWidget::~DisplayWidget() = default;

bool DisplayWidget::Open(const std::filesystem::path& path,
                         DisplayDocumentKind kind) {
  path_ = path;
  title_.clear();
  error_message_.clear();
  document_.reset();
  readings_.clear();
  blink_timer_.stop();
  TakeHeldClick();
  stale_region_.reset();
  // A selection is a position in the OLD document and means nothing in the
  // new one, so it goes before the load rather than being left to paint over
  // whatever lands at those coordinates.
  SetSelection(std::nullopt);

  // A window definition that names no document resolves to the displays folder
  // itself. Handing that to the parser produced developer text about an
  // unsupported empty file extension, naming a directory — nothing an operator
  // can act on. Diagnose it here instead, before the parser ever sees it.
  std::error_code ec;
  if (path.empty() || std::filesystem::is_directory(path, ec)) {
    error_message_ = Tr("No display document is assigned to this window.");
    update();
    return false;
  }

  // A missing runtime is its own condition, not a bad document: the operator
  // has a client that works and one capability it cannot serve, and telling
  // them the document failed would send them looking at the file. ADR 0013
  // design point 3 makes this a supported state rather than a build error.
  if (!DisplayRuntime::Get()) {
    error_message_ = QStringLiteral("%1\n%2").arg(
        Tr("No display runtime is installed."),
        QString::fromStdString(
            std::string{DisplayRuntime::unavailable_reason()}));
    update();
    return false;
  }

  DisplayError error;
  document_ = DisplayRuntimeDocument::Open(path, kind, &error);
  if (!document_) {
    error_message_ = QStringLiteral("%1: %2").arg(
        Tr("Cannot open document"), QString::fromStdString(error.message));
    update();
    return false;
  }

  title_ = QString::fromStdString(document_->Title());
  if (transparent_page_)
    document_->SetTransparentPage(true);
  const DisplayStatePalette palette = ThemeStatePalette();
  document_->SetStatePalette(&palette);
  updateGeometry();
  Redraw();
  if (isVisible())
    Blink();
  return true;
}

std::vector<std::string> DisplayWidget::DataSources() const {
  return document_ ? document_->DataSources() : std::vector<std::string>{};
}

int DisplayWidget::SetFaceplateParameter(std::string_view label,
                                         std::string_view value) {
  if (!document_ || !document_->CanSetShapeProperty())
    return 0;
  // The runtime enumerates no shapes; the ones a faceplate's templates drive
  // are the ones bound to its data sources, so those are the candidates.
  std::vector<int32_t> shape_ids;
  for (const std::string& source : document_->DataSources()) {
    if (std::optional<DisplayShapeHit> hit =
            document_->FindDataSourceShape(source);
        hit && std::ranges::find(shape_ids, hit->id) == shape_ids.end()) {
      shape_ids.push_back(hit->id);
    }
  }
  int set = 0;
  for (int32_t id : shape_ids) {
    if (document_->SetShapeProperty(id, label, value))
      ++set;
  }
  if (set > 0) {
    readings_.clear();
    SetSelection(std::nullopt);
    Redraw();
  }
  return set;
}

void DisplayWidget::SetDataSourceReading(std::string_view data_source,
                                         std::string_view state,
                                         std::string_view text,
                                         int32_t quality) {
  if (!document_)
    return;
  document_->SetDataSourceState(data_source, state, quality);
  // An empty text is "no value yet", which leaves the authored text showing
  // rather than blanking the element.
  if (!text.empty())
    document_->SetDataSourceText(data_source, text);
  // The runtime reports the whole page; one redraw covers it.
  Redraw();
}

void DisplayWidget::ShowReading(const DisplayDataSourceReading& reading) {
  if (!document_)
    return;
  document_->SetDataSourceDetails(reading.data_source, reading.timestamp,
                                  reading.description, reading.units);
  document_->SetDataSourceValue(reading.data_source, reading.value,
                                reading.text, reading.quality);
  readings_.insert_or_assign(reading.data_source, reading);
  Redraw();
}

std::optional<DisplayDataSourceReading> DisplayWidget::LastReading(
    std::string_view data_source) const {
  if (auto i = readings_.find(data_source); i != readings_.end())
    return i->second;
  return std::nullopt;
}

void DisplayWidget::SetAlarmMarked(std::string_view data_source, bool marked) {
  if (!document_)
    return;
  // An unacknowledged alarm is a process signal with a fixed meaning
  // (ISA-18.2), so it takes the critical-severity token rather than the
  // document's colours or the OS accent.
  std::optional<uint32_t> colour;
  if (marked)
    colour = PackRgb(scada::aui::ActiveThemeTokens().severity_critical);
  RedrawRegion(document_->SetDataSourceAlarm(data_source, colour));
}

std::string DisplayWidget::SelectionHyperlink() const {
  if (!document_ || !selection_)
    return {};
  return document_->ShapeHyperlink(selection_->id);
}

bool DisplayWidget::SelectDataSourceElement(std::string_view data_source) {
  if (!document_)
    return false;
  std::optional<DisplayShapeHit> hit =
      document_->FindDataSourceShape(data_source);
  if (!hit)
    return false;
  SetSelection(std::move(hit));
  return true;
}

void DisplayWidget::set_keep_aspect(bool keep_aspect) {
  keep_aspect_ = keep_aspect;
  QSizePolicy policy = sizePolicy();
  policy.setHeightForWidth(keep_aspect);
  setSizePolicy(policy);
  updateGeometry();
}

void DisplayWidget::set_transparent_page(bool transparent_page) {
  transparent_page_ = transparent_page;
  if (document_)
    document_->SetTransparentPage(transparent_page);
  Redraw();
}

bool DisplayWidget::hasHeightForWidth() const {
  return keep_aspect_ && document_;
}

int DisplayWidget::heightForWidth(int width) const {
  if (!hasHeightForWidth())
    return QWidget::heightForWidth(width);
  const DisplayRect page = document_->PageBounds();
  return static_cast<int>(std::lround(width * page.h / page.w));
}

QSize DisplayWidget::sizeHint() const {
  if (!document_)
    return {640, 480};

  const DisplayRect bounds = document_->PageBounds();
  return {SizeHintDimension(bounds.w, 640), SizeHintDimension(bounds.h, 480)};
}

void DisplayWidget::paintEvent(QPaintEvent*) {
  QPainter painter{this};

  if (!document_) {
    PaintMessage(painter, error_message_.isEmpty() ? Tr("No display is loaded.")
                                                   : error_message_);
    return;
  }

  if (width() <= 0 || height() <= 0)
    return;

  // Into a buffer and then onto the painter, because the ABI carries pixels
  // (ADR 0013). Allocated in DEVICE pixels and tagged with the ratio, so the
  // bitmap is the screen's own resolution rather than a scaled-up logical one:
  // that is the half of ADR 0012 phase 3 this seam can still keep.
  const qreal ratio = devicePixelRatioF();
  const QSize device_size{
      std::max(1, static_cast<int>(std::lround(width() * ratio))),
      std::max(1, static_cast<int>(std::lround(height() * ratio)))};
  bool whole = frame_stale_;
  if (frame_.size() != device_size) {
    whole = true;
    frame_ = QImage{device_size, QImage::Format_ARGB32_Premultiplied};
    if (frame_.isNull()) {
      PaintMessage(painter, Tr("Not enough memory to draw this display."));
      return;
    }
  }

  DisplayError error;
  if (!RenderFrame(whole, &error)) {
    PaintMessage(painter, QStringLiteral("%1: %2").arg(
                              Tr("Cannot render document"),
                              QString::fromStdString(error.message)));
    return;
  }
  frame_.setDevicePixelRatio(ratio);
  painter.drawImage(rect(), frame_);

  // After the document, never before: the halo says which of the drawn shapes
  // is selected, so the drawing has to be underneath it.
  PaintSelection(painter);
}

void DisplayWidget::Redraw() {
  frame_stale_ = true;
  update();
}

void DisplayWidget::RedrawRegion(const DisplayRect& region) {
  if (region.w <= 0 || region.h <= 0)
    return;
  if (stale_region_) {
    // Changes nobody painted yet, as while the window is covered, add up.
    const DisplayRect& old = *stale_region_;
    const double x = std::min(old.x, region.x);
    const double y = std::min(old.y, region.y);
    stale_region_ = {.x = x,
                     .y = y,
                     .w = std::max(old.x + old.w, region.x + region.w) - x,
                     .h = std::max(old.y + old.h, region.y + region.h) - y};
  } else {
    stale_region_ = region;
  }
  constexpr double kMargin = 1.0;
  update(DisplayPageRectToWidget(region, document_->PageBounds(), size())
             .adjusted(-kMargin, -kMargin, kMargin, kMargin)
             .toAlignedRect());
}

bool DisplayWidget::RenderFrame(bool whole, DisplayError* error) {
  const auto stride = static_cast<int32_t>(frame_.bytesPerLine());
  if (!whole &&
      (!stale_region_ ||
       document_->RenderRegionBgra(frame_.bits(), frame_.width(),
                                   frame_.height(), stride, *stale_region_))) {
    stale_region_.reset();
    return true;
  }
  // Kept stale on failure, so the next paint tries again.
  frame_stale_ = !document_->RenderBgra(frame_.bits(), frame_.width(),
                                        frame_.height(), stride, error);
  stale_region_.reset();
  return !frame_stale_;
}

void DisplayWidget::Blink() {
  const std::optional<std::chrono::milliseconds> period =
      document_ ? document_->BlinkPeriod() : std::nullopt;
  if (!period)
    return;
  // The clock itself, not a count of ticks, so every drawing on the screen
  // blinks together (BlinkPhaseAt in base/blinker.h).
  const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
      scada::Now().time_since_epoch());
  if (const DisplayRect changed = document_->AdvanceTime(now); changed.w > 0) {
    RedrawRegion(changed);
  }
  blink_timer_.start(*period - now % *period);
}

void DisplayWidget::showEvent(QShowEvent* event) {
  QWidget::showEvent(event);
  Blink();
}

void DisplayWidget::hideEvent(QHideEvent* event) {
  TakeHeldClick();
  QWidget::hideEvent(event);
  blink_timer_.stop();
}

void DisplayWidget::mousePressEvent(QMouseEvent* event) {
  setFocus(Qt::MouseFocusReason);
  // The second press of a double click does not come here.
  TakeHeldClick();
  press_pos_.reset();
  menu_pos_.reset();
  if (event->button() == Qt::RightButton)
    menu_pos_ = event->pos();
  if (!document_)
    return;
  // A third quick press belongs to the double click before it.
  const bool after_double_click =
      double_clicked_at_ &&
      event->timestamp() - *double_clicked_at_ <
          static_cast<quint64>(QApplication::doubleClickInterval()) &&
      (event->pos() - double_click_pos_).manhattanLength() <
          QApplication::startDragDistance();
  if (event->button() == Qt::LeftButton &&
      event->modifiers() == Qt::NoModifier && !after_double_click) {
    press_pos_ = event->pos();
  }

  const QPointF page = WidgetToPage(event->pos());
  if (!std::isfinite(page.x()) || !std::isfinite(page.y()))
    return;

  const std::optional<DisplayShapeHit> hit =
      document_->HitTest(page.x(), page.y());

  // A click on bare page clears the selection. That is the half the old code
  // had no way to express: it reported hits only, so the halo and the status
  // cell would have had no way back to "nothing selected" short of closing
  // the display.
  SetSelection(hit);
  picked_at_ = page;

  if (hit)
    event->accept();
}

void DisplayWidget::mouseReleaseEvent(QMouseEvent* event) {
  if (event->button() != Qt::LeftButton)
    return;
  const std::optional<QPoint> pressed = std::exchange(press_pos_, std::nullopt);
  if (pressed && (event->pos() - *pressed).manhattanLength() <
                     QApplication::startDragDistance()) {
    TriggerClick(*pressed);
  }
}

std::vector<DisplayAction> DisplayWidget::ActionsAt(const QPoint& point,
                                                    DisplayTrigger trigger) {
  const QPointF page = WidgetToPage(point);
  return document_ ? document_->ActionsAt(page.x(), page.y(), trigger)
                   : std::vector<DisplayAction>{};
}

void DisplayWidget::TriggerClick(const QPoint& point) {
  if (!action_callback_)
    return;
  std::vector<DisplayAction> actions = ActionsAt(point, DisplayTrigger::kClick);
  // A window opened at once would take the second click.
  if (!actions.empty() &&
      !ActionsAt(point, DisplayTrigger::kDoubleClick).empty()) {
    held_click_ = std::move(actions);
    held_click_timer_.start(QApplication::doubleClickInterval());
    return;
  }
  ReportActions(actions);
}

std::vector<DisplayAction> DisplayWidget::TakeHeldClick() {
  held_click_timer_.stop();
  return std::exchange(held_click_, {});
}

void DisplayWidget::focusOutEvent(QFocusEvent* event) {
  TakeHeldClick();
  QWidget::focusOutEvent(event);
}

void DisplayWidget::ReportActions(const std::vector<DisplayAction>& actions) {
  // Last: opening another display may close this one.
  if (action_callback_ && !actions.empty())
    action_callback_(actions);
}

void DisplayWidget::contextMenuEvent(QContextMenuEvent* event) {
  TakeHeldClick();
  if (!menu_callback_ || !document_) {
    event->ignore();
    return;
  }
  // The menu key is pressed for what is selected, wherever the pointer is. It
  // is asked for where it was picked: elsewhere another shape may be over it.
  const std::optional<QPoint> pressed = std::exchange(menu_pos_, std::nullopt);
  QPoint point = pressed.value_or(event->pos());
  if (event->reason() == QContextMenuEvent::Keyboard) {
    if (!selection_)
      return;
    point = DisplayPageRectToWidget({.x = picked_at_.x(), .y = picked_at_.y()},
                                    document_->PageBounds(), size())
                .topLeft()
                .toPoint();
  }
  menu_callback_(mapToGlobal(point), ActionsAt(point, DisplayTrigger::kMenu));
}

void DisplayWidget::mouseDoubleClickEvent(QMouseEvent* event) {
  if (event->button() == Qt::LeftButton && action_callback_) {
    std::vector<DisplayAction> held = TakeHeldClick();
    // With a modifier it is two picks for a multiple selection.
    if (event->modifiers() == Qt::NoModifier) {
      double_clicked_at_ = event->timestamp();
      double_click_pos_ = event->pos();
      ReportActions(DoubleClickActions(
          ActionsAt(event->pos(), DisplayTrigger::kDoubleClick),
          std::move(held)));
    }
    return;
  }
  if (double_click_callback_) {
    double_click_callback_();
    event->accept();
  }
}

void DisplayWidget::PaintMessage(QPainter& painter,
                                 const QString& message) const {
  painter.fillRect(rect(), QColor{255, 255, 255});
  painter.setPen(QColor{160, 0, 0});
  painter.drawText(rect().adjusted(24, 24, -24, -24),
                   Qt::AlignCenter | Qt::TextWordWrap, message);
}

void DisplayWidget::PaintSelection(QPainter& painter) const {
  if (!selection_ || !document_)
    return;

  const QRectF inner = DisplayPageRectToWidget(selection_->bounds,
                                               document_->PageBounds(), size());
  if (inner.isEmpty())
    return;

  // The accent token, the same one the rest of the workbench uses for "this is
  // the thing you have chosen". The mockup is explicit that selection belongs
  // to the design system rather than to the authored drawing, so it is read
  // from the theme here and never taken from the document.
  const QColor accent = scada::aui::ActiveThemeTokens().accent;

  painter.save();
  painter.setRenderHint(QPainter::Antialiasing, true);
  painter.setBrush(Qt::NoBrush);

  painter.setPen(QPen{accent, kSelectionInnerWidth});
  painter.drawRect(inner);

  QPen outer{accent, kSelectionOuterWidth, Qt::DashLine};
  outer.setDashPattern({4, 3});
  painter.setPen(outer);
  painter.setOpacity(kSelectionOuterOpacity);
  painter.drawRect(inner.adjusted(-kSelectionOuterMargin,
                                  -kSelectionOuterMargin, kSelectionOuterMargin,
                                  kSelectionOuterMargin));

  painter.restore();
}

void DisplayWidget::SelectObjectOfShape(const std::string& data_source) {
  if (!selection_)
    return;
  DisplayShapeHit hit = *selection_;
  hit.data_source = data_source;
  SetSelection(std::move(hit));
}

void DisplayWidget::SetSelection(std::optional<DisplayShapeHit> selection) {
  const bool had_selection = selection_.has_value();
  if (!had_selection && !selection)
    return;
  // One shape may have several objects, and manual input picks among them.
  if (had_selection && selection && selection_->id == selection->id &&
      selection_->data_source == selection->data_source) {
    return;
  }

  selection_ = std::move(selection);
  update();

  if (selection_callback_)
    selection_callback_(selection_);
}

QPointF DisplayWidget::WidgetToPage(const QPoint& point) const {
  if (!document_ || width() == 0 || height() == 0)
    return {};

  const DisplayRect bounds = document_->PageBounds();
  if (!std::isfinite(bounds.w) || !std::isfinite(bounds.h) || bounds.w <= 0 ||
      bounds.h <= 0) {
    return {};
  }

  // Page Y grows upward, widget Y downward.
  const double scale_x = bounds.w / width();
  const double scale_y = bounds.h / height();
  return {point.x() * scale_x, bounds.h - point.y() * scale_y};
}
