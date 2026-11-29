#include "display_frame/qt/display_frame.h"

#include "aui/qt/theme_qt.h"
#include "aui/severity_colors.h"
#include "aui/translation.h"
#include "display_view/qt/display_widget.h"
#include "scada/node_id.h"
#include "scada/session_service.h"

#include <QFileDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QResizeEvent>
#include <QScrollArea>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

constexpr double kMinZoom = 0.05;
constexpr double kMaxZoom = 8.0;
constexpr double kZoomStep = 1.25;

// Most recent events kept in the Recent-events strip.
constexpr int kMaxRecentEvents = 50;

// One legend swatch, from the mockup's `.legend .sw`.
constexpr int kLegendSwatchSize = 12;

// The design tokens for the active theme. The frame is only built under
// a token theme (WrapDisplayInFrame gates on it), so the legacy fallback here
// is harmless. Mirrors the BarTokens() helper in the event filter bar.
const scada::aui::ThemeTokens& FrameTokens() {
  return scada::aui::ActiveThemeTokens();
}

// A translucent "soft" tint of `color` for pill / chip fills, matching the
// mockup's `--good-soft` style (the token set exposes only the solid colours).
QString SoftRgba(const QColor& color, double alpha) {
  return QStringLiteral("rgba(%1,%2,%3,%4)")
      .arg(color.red())
      .arg(color.green())
      .arg(color.blue())
      .arg(alpha, 0, 'f', 2);
}

QString Tr(std::string_view text) {
  return QString::fromStdU16String(Translate(text));
}

// How one legend swatch is drawn. Shape as well as colour, because
// design-language.md §2 requires a single-line state to stay legible without
// relying on hue: `kFilled` is a closed device, `kHollow` an open one or a
// conductor, and `kSelection` is a miniature of the halo the diagram paints.
enum class LegendSwatchKind { kFilled, kHollow, kSelection };

// The legend's colour chip, painted rather than styled.
//
// A QSS `border: 1.5px dashed` with a `border-radius` renders SOLID at this
// size -- measured on the generated capture, where the Selected swatch came
// out an unbroken outline and was left distinguishable from Open and
// Energized by hue alone. Painting it is also what lets the selection chip
// carry the same inner-plus-dashed-outer pair the halo does, so the legend
// reads as a key to the drawing rather than as a separate vocabulary.
class LegendSwatch final : public QWidget {
 public:
  LegendSwatch(const QColor& color, LegendSwatchKind kind, QWidget* parent)
      : QWidget{parent}, color_{color}, kind_{kind} {
    setFixedSize(kLegendSwatchSize, kLegendSwatchSize);
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing, true);

    if (kind_ == LegendSwatchKind::kSelection) {
      // The halo, in miniature: a solid rect on the symbol and a dashed one
      // outside it. Same order and same relative weights as PaintSelection.
      const QRectF inner = QRectF{rect()}.adjusted(3.5, 3.5, -3.5, -3.5);
      painter.setBrush(Qt::NoBrush);
      painter.setPen(QPen{color_, 1.5});
      painter.drawRect(inner);

      QPen outer{color_, 1.0, Qt::DashLine};
      outer.setDashPattern({2, 2});
      painter.setPen(outer);
      painter.setOpacity(0.8);
      painter.drawRect(QRectF{rect()}.adjusted(0.5, 0.5, -0.5, -0.5));
      return;
    }

    const QRectF box = QRectF{rect()}.adjusted(0.75, 0.75, -0.75, -0.75);
    painter.setBrush(kind_ == LegendSwatchKind::kFilled ? QBrush{color_}
                                                        : Qt::NoBrush);
    painter.setPen(QPen{color_, 1.5});
    painter.drawRoundedRect(box, 3, 3);
  }

 private:
  QColor color_;
  LegendSwatchKind kind_;
};

// One legend entry: a swatch in `color` followed by `label`.
QWidget* MakeLegendEntry(const QString& label,
                         const QColor& color,
                         LegendSwatchKind kind,
                         const scada::aui::ThemeTokens& tokens,
                         QWidget* parent) {
  auto* entry = new QWidget{parent};
  auto* layout = new QHBoxLayout{entry};
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);

  layout->addWidget(new LegendSwatch{color, kind, entry});

  auto* text = new QLabel{label, entry};
  text->setStyleSheet(QStringLiteral("color:%1;").arg(tokens.fg_muted.name()));
  layout->addWidget(text);

  return entry;
}

}  // namespace

double ClampDisplayZoom(double zoom) {
  if (!std::isfinite(zoom))
    return 1.0;
  return std::clamp(zoom, kMinZoom, kMaxZoom);
}

double DisplayFitFactor(QSize natural, QSize viewport) {
  if (natural.width() <= 0 || natural.height() <= 0 || viewport.width() <= 0 ||
      viewport.height() <= 0) {
    return 1.0;
  }
  const double fx = static_cast<double>(viewport.width()) / natural.width();
  const double fy = static_cast<double>(viewport.height()) / natural.height();
  return ClampDisplayZoom(std::min(fx, fy));
}

int DisplayZoomPercent(double zoom) {
  return static_cast<int>(std::lround(ClampDisplayZoom(zoom) * 100.0));
}

DisplayFrame::DisplayFrame(DisplayWidget* diagram,
                           QString breadcrumb,
                           DisplayFrameContext data_context,
                           QWidget* parent)
    : QWidget{parent}, data_context_{data_context}, diagram_{diagram} {
  auto* root = new QVBoxLayout{this};
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  BuildToolbar(breadcrumb);

  scroll_ = new QScrollArea{this};
  scroll_->setWidgetResizable(false);
  scroll_->setAlignment(Qt::AlignCenter);
  scroll_->setFrameShape(QFrame::NoFrame);
  if (diagram_)
    scroll_->setWidget(diagram_);
  root->addWidget(scroll_, /*stretch=*/1);

  const scada::aui::ThemeTokens& tokens = FrameTokens();
  scroll_->viewport()->setStyleSheet(
      QStringLiteral("background:%1;").arg(tokens.bg.name()));

  BuildLegend();

  // Refit when the viewport is (re)sized — it gets its real size only after the
  // frame's layout runs, which is after the frame's own resizeEvent.
  scroll_->viewport()->installEventFilter(this);

  ApplyZoom();
}

DisplayFrame::~DisplayFrame() = default;

void DisplayFrame::UpdateLiveIndicator(bool connected) {
  const scada::aui::ThemeTokens& tokens = FrameTokens();
  const QColor& color = connected ? tokens.good : tokens.bad;
  live_indicator_->setText(connected ? Tr("Live") : Tr("Offline"));
  live_indicator_->setStyleSheet(
      QStringLiteral("#liveIndicator{background:%1;color:%2;border-radius:9px;"
                     "padding:1px 10px;font-weight:600;}")
          .arg(SoftRgba(color, 0.16), color.name()));
}

void DisplayFrame::BuildToolbar(const QString& breadcrumb) {
  const scada::aui::ThemeTokens& tokens = FrameTokens();

  auto* bar = new QWidget{this};
  bar->setObjectName(QStringLiteral("displayToolbar"));
  bar->setStyleSheet(
      QStringLiteral(
          "#displayToolbar{background:%1;border-bottom:1px solid %2;}"
          "#displayToolbar QToolButton{color:%3;border:none;padding:2px 8px;}"
          "#displayToolbar QToolButton:hover{color:%4;}"
          "#displayToolbar QLabel{color:%3;}")
          .arg(tokens.bg_elevated.name(), tokens.border.name(),
               tokens.fg_muted.name(), tokens.fg.name()));

  auto* layout = new QHBoxLayout{bar};
  layout->setContentsMargins(12, 4, 12, 4);
  layout->setSpacing(10);

  // Hotspot breadcrumb — the display's location / title.
  if (!breadcrumb.isEmpty()) {
    auto* crumb = new QLabel{breadcrumb, bar};
    crumb->setStyleSheet(
        QStringLiteral("color:%1;font-weight:600;").arg(tokens.fg.name()));
    layout->addWidget(crumb);
  }

  // Live indicator pill. It follows the session: a fixed "Live" label stayed
  // green while the client was disconnected (backlog 911).
  live_indicator_ = new QLabel{bar};
  live_indicator_->setObjectName(QStringLiteral("liveIndicator"));
  layout->addWidget(live_indicator_);
  if (auto* session = data_context_.session_service) {
    session_state_connection_ = session->SubscribeSessionStateChanged(
        [this](bool connected, const scada::Status&) {
          UpdateLiveIndicator(connected);
        });
    UpdateLiveIndicator(session->IsConnected());
  } else {
    UpdateLiveIndicator(/*connected=*/true);
  }

  layout->addStretch(1);

  // Zoom / fit / 100% controls.
  auto* zoom_out = new QToolButton{bar};
  zoom_out->setText(QStringLiteral("-"));
  zoom_out->setToolTip(Tr("Zoom out"));
  connect(zoom_out, &QToolButton::clicked, this,
          [this] { SetZoom(zoom_ / kZoomStep); });
  layout->addWidget(zoom_out);

  zoom_label_ = new QLabel{QStringLiteral("100%"), bar};
  zoom_label_->setMinimumWidth(40);
  zoom_label_->setAlignment(Qt::AlignCenter);
  layout->addWidget(zoom_label_);

  auto* zoom_in = new QToolButton{bar};
  zoom_in->setText(QStringLiteral("+"));
  zoom_in->setToolTip(Tr("Zoom in"));
  connect(zoom_in, &QToolButton::clicked, this,
          [this] { SetZoom(zoom_ * kZoomStep); });
  layout->addWidget(zoom_in);

  auto* fit = new QToolButton{bar};
  fit->setText(Tr("Fit"));
  fit->setToolTip(Tr("Fit to window"));
  connect(fit, &QToolButton::clicked, this, [this] {
    fit_ = true;
    RefitToViewport();
  });
  layout->addWidget(fit);

  auto* reset = new QToolButton{bar};
  reset->setText(QStringLiteral("100%"));
  reset->setToolTip(Tr("Actual size"));
  connect(reset, &QToolButton::clicked, this, [this] { SetZoom(1.0); });
  layout->addWidget(reset);

  auto* export_button = new QToolButton{bar};
  export_button->setText(Tr("Export"));
  export_button->setToolTip(Tr("Export image"));
  connect(export_button, &QToolButton::clicked, this,
          [this] { ExportImage(); });
  layout->addWidget(export_button);

  qobject_cast<QVBoxLayout*>(this->layout())->insertWidget(0, bar);
}

void DisplayFrame::BuildLegend() {
  if (!scroll_)
    return;

  const scada::aui::ThemeTokens& tokens = FrameTokens();

  // A strip under the viewport, not a card floating over it: floating, it
  // covered the bottom-left of every drawing it sat on (UX audit 2026-11-25,
  // item 5.5). Outside the scroll area it stays put through zoom and scroll,
  // which is what pinning it to the viewport was for.
  legend_ = new QWidget{this};
  legend_->setObjectName(QStringLiteral("displayLegend"));
  legend_->setStyleSheet(
      QStringLiteral("#displayLegend{background:%1;border-top:1px solid %2;}")
          .arg(tokens.surface.name(), tokens.border.name()));

  auto* layout = new QHBoxLayout{legend_};
  layout->setContentsMargins(10, 6, 10, 6);
  layout->setSpacing(14);

  // The four states the mockup legends, in its order. The colours are the
  // single-line tokens the renderer itself colours with, so the legend cannot
  // drift from the diagram; `accent` is the selection halo's own colour.
  //
  // The mockup labels the second entry "Open" and this says "Open / not in
  // service" instead -- deliberately, not as a wording preference.
  // `Translate()` has no context to disambiguate with, and the empty context
  // already maps "Open" to «Открыть», the FILE action; «Открыть» beside a
  // breaker symbol is worse than an untranslated label, and no check would
  // have reported it, because the string HAS a translation -- just not this
  // meaning. "Closed" is spelled out for the same reason (it is already
  // «Закрыт»). See client/CLAUDE.md, Localization.
  layout->addWidget(MakeLegendEntry(Tr("Closed / in service"), tokens.sl_closed,
                                    LegendSwatchKind::kFilled, tokens,
                                    legend_));
  layout->addWidget(MakeLegendEntry(Tr("Open / not in service"), tokens.sl_open,
                                    LegendSwatchKind::kHollow, tokens,
                                    legend_));
  layout->addWidget(MakeLegendEntry(Tr("Energized"), tokens.sl_live,
                                    LegendSwatchKind::kHollow, tokens,
                                    legend_));
  layout->addWidget(MakeLegendEntry(Tr("Selected"), tokens.accent,
                                    LegendSwatchKind::kSelection, tokens,
                                    legend_));

  layout->addStretch(1);
  legend_->setVisible(data_context_.single_line_palette);
  qobject_cast<QVBoxLayout*>(this->layout())->addWidget(legend_);
}

QSize DisplayFrame::DiagramNaturalSize() const {
  if (!diagram_)
    return {640, 480};
  QSize hint = diagram_->sizeHint();
  return {std::max(hint.width(), 1), std::max(hint.height(), 1)};
}

void DisplayFrame::ApplyZoom() {
  if (!diagram_)
    return;
  const QSize natural = DiagramNaturalSize();
  diagram_->setFixedSize(
      QSize{static_cast<int>(std::lround(natural.width() * zoom_)),
            static_cast<int>(std::lround(natural.height() * zoom_))});
  if (zoom_label_)
    zoom_label_->setText(QStringLiteral("%1%").arg(DisplayZoomPercent(zoom_)));
}

void DisplayFrame::RefitToViewport() {
  if (!scroll_)
    return;
  zoom_ = DisplayFitFactor(DiagramNaturalSize(), scroll_->viewport()->size());
  ApplyZoom();
}

void DisplayFrame::SetZoom(double zoom) {
  fit_ = false;
  zoom_ = ClampDisplayZoom(zoom);
  ApplyZoom();
}

bool DisplayFrame::eventFilter(QObject* watched, QEvent* event) {
  if (scroll_ && watched == scroll_->viewport() &&
      event->type() == QEvent::Resize) {
    if (fit_)
      RefitToViewport();
  }
  return QWidget::eventFilter(watched, event);
}

void DisplayFrame::ExportImage() {
  if (!diagram_)
    return;
  const QString path = QFileDialog::getSaveFileName(
      this, Tr("Export image"), QString{}, QStringLiteral("PNG (*.png)"));
  if (path.isEmpty())
    return;
  diagram_->grab().save(path);
}

QWidget* WrapDisplayInFrame(DisplayWidget* diagram,
                            QString breadcrumb,
                            DisplayFrameContext data_context) {
  return new DisplayFrame{diagram, std::move(breadcrumb), data_context};
}
