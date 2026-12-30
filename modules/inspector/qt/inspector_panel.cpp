#include "inspector/qt/inspector_panel.h"

#include "aui/color.h"
#include "aui/qt/theme_qt.h"
#include "aui/qt/trend_pens.h"
#include "aui/severity_colors.h"
#include "aui/translation.h"
#include "base/format_time.h"
#include "common/value_format.h"
#include "controller/selection_model.h"
#include "model/data_items_node_ids.h"
#include "model/node_id_util.h"
#include "modules/events/event_severity.h"
#include "modules/events/event_timeline.h"
#include "node_service/node_format.h"
#include "node_service/node_ref.h"
#include "scada/data_value.h"
#include "scada/node_id.h"
#include "scada/qualifier.h"
#include "services/data_quality.h"
#include "services/limit_band.h"
#include "services/sparkline.h"
#include "timed_data/timed_data_spec.h"

#include <QEvent>
#include <QFont>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPalette>
#include <QPointer>
#include <QPolygonF>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <span>
#include <utility>

namespace {

// The design tokens for the active theme.
const scada::aui::ThemeTokens& InspectorTokens() {
  return scada::aui::ActiveThemeTokens();
}

QString Tr(std::string_view text) {
  return QString::fromStdU16String(Translate(text));
}

// A small uppercase section header, matching the mockup's `.insec .h`.
QLabel* SectionHeader(const QString& text,
                      const scada::aui::ThemeTokens& tokens) {
  auto* label = new QLabel{text};
  label->setStyleSheet(
      QStringLiteral("color:%1;font-size:10px;font-weight:600;"
                     "text-transform:uppercase;letter-spacing:.5px;")
          .arg(tokens.fg_subtle.name()));
  return label;
}

// A "Key    Value" row, matching the mockup's `.kv`.
QWidget* KeyValueRow(const QString& key,
                     QLabel** value_out,
                     const scada::aui::ThemeTokens& tokens) {
  auto* row = new QWidget;
  auto* layout = new QHBoxLayout{row};
  layout->setContentsMargins(0, 3, 0, 3);
  auto* key_label = new QLabel{key};
  key_label->setStyleSheet(
      QStringLiteral("color:%1;").arg(tokens.fg_subtle.name()));
  // Weight through the font and colour through the inherited palette, not a
  // stylesheet: a stylesheet colour would override the palette, and the
  // breached limit row recolours this label through its palette.
  auto* value_label = new QLabel;
  QFont value_font = value_label->font();
  value_font.setWeight(QFont::DemiBold);
  value_label->setFont(value_font);
  value_label->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
  layout->addWidget(key_label);
  layout->addStretch(1);
  layout->addWidget(value_label);
  *value_out = value_label;
  return row;
}

// Reads the node's configured limit bands into Measurements rows, most severe
// first, marking the band the current value sits in. Bands the node does not
// configure are omitted, and a node carrying none renders no limits block at
// all. Limits are formatted through the node's own value format so they read
// like the value above them.
std::vector<InspectorLimitRow> MakeLimitRows(const NodeRef& node,
                                             const scada::DataValue& current) {
  if (!node)
    return {};

  namespace di = scada::data_items::id;
  const scada::Variant hihi = node[di::AnalogItemType_LimitHiHi].value();
  const scada::Variant hi = node[di::AnalogItemType_LimitHi].value();
  const scada::Variant lo = node[di::AnalogItemType_LimitLo].value();
  const scada::Variant lolo = node[di::AnalogItemType_LimitLoLo].value();

  const auto as_limit =
      [](const scada::Variant& value) -> std::optional<double> {
    if (value.is_null())
      return std::nullopt;
    return value.get_or(0.0);
  };
  const LimitValues limits{.lolo = as_limit(lolo),
                           .lo = as_limit(lo),
                           .hi = as_limit(hi),
                           .hihi = as_limit(hihi)};
  if (limits.empty())
    return {};

  const LimitBand band = current.value.is_null()
                             ? LimitBand::kNormal
                             : LimitBandFor(current.value.get_or(0.0), limits);

  std::vector<InspectorLimitRow> rows;
  const auto add = [&](std::string_view label, const scada::Variant& value,
                       LimitBand limit_band) {
    if (value.is_null())
      return;
    rows.push_back(
        {.label = Tr(label),
         .value = QString::fromStdU16String(FormatValue(node, value, {}, 0)),
         .band = limit_band,
         .breached = band == limit_band});
  };
  add("HiHi", hihi, LimitBand::kHiHi);
  add("Hi", hi, LimitBand::kHi);
  add("Lo", lo, LimitBand::kLo);
  add("LoLo", lolo, LimitBand::kLoLo);
  return rows;
}

// Paints `widget`'s text in `color` through its palette, or with no colour
// returns it to the palette it inherits. Through QPalette rather than a
// stylesheet (client/CLAUDE.md "UX design system").
void SetTextColor(QWidget& widget, const std::optional<QColor>& color) {
  if (!color) {
    // A palette with nothing resolved: the widget inherits every role again.
    widget.setPalette(QPalette{});
    return;
  }
  QPalette palette = widget.palette();
  palette.setColor(QPalette::WindowText, *color);
  palette.setColor(QPalette::Text, *color);
  widget.setPalette(palette);
}

// The severity text colour for a value sitting in `band`, or nullopt inside
// the normal band. The text form, not the solid: the readout, the badge and
// the breached limit are text on the window (backlog 1144).
std::optional<QColor> LimitBreachColor(LimitBand band) {
  const std::optional<scada::aui::Color> color =
      scada::aui::SeverityTextColor(LimitBreachSeverity(band));
  if (!color)
    return std::nullopt;
  return color->qcolor();
}

// The readout's font: the widget's own font, half again as large and bold,
// rather than a hard-coded pixel size.
QFont ReadoutFont(QFont font) {
  constexpr double kReadoutScale = 1.5;
  if (font.pointSizeF() > 0)
    font.setPointSizeF(font.pointSizeF() * kReadoutScale);
  else if (font.pixelSize() > 0)
    font.setPixelSize(static_cast<int>(font.pixelSize() * kReadoutScale));
  font.setWeight(QFont::Bold);
  return font;
}

}  // namespace

scada::aui::SeverityLevel LimitBreachSeverity(LimitBand band) {
  switch (band) {
    case LimitBand::kHi:
    case LimitBand::kLo:
      return scada::aui::SeverityLevel::kWarning;
    case LimitBand::kHiHi:
    case LimitBand::kLoLo:
      return scada::aui::SeverityLevel::kCritical;
    case LimitBand::kNormal:
      break;
  }
  return scada::aui::SeverityLevel::kNone;
}

QString LimitBreachText(LimitBand band) {
  switch (band) {
    case LimitBand::kHi:
      return Tr("Above limit");
    case LimitBand::kLo:
      return Tr("Below limit");
    case LimitBand::kHiHi:
      return Tr("Above alarm limit");
    case LimitBand::kLoLo:
      return Tr("Below alarm limit");
    case LimitBand::kNormal:
      break;
  }
  return {};
}

LimitBand BreachedLimitBand(const std::vector<InspectorLimitRow>& limits) {
  for (const InspectorLimitRow& limit : limits) {
    if (limit.breached)
      return limit.band;
  }
  return LimitBand::kNormal;
}

QString LimitBreachBadgeText(const std::vector<InspectorLimitRow>& limits) {
  for (const InspectorLimitRow& limit : limits) {
    if (!limit.breached)
      continue;
    const QString arrow = IsHighBand(limit.band) ? QStringLiteral("\u25B2 ")
                                                 : QStringLiteral("\u25BC ");
    QString text = arrow + LimitBreachText(limit.band);
    if (!limit.value.isEmpty())
      text += QChar{u' '} + limit.value;
    return text;
  }
  return {};
}

QString FormatUpdatedAge(std::chrono::seconds age) {
  using namespace std::chrono;
  if (age < seconds::zero())
    return {};
  if (age < minutes{1})
    return Tr("just now");
  if (age < hours{1})
    return Tr("%1 min ago").arg(duration_cast<minutes>(age).count());
  if (age < hours{24})
    return Tr("%1 h ago").arg(duration_cast<hours>(age).count());
  return Tr("%1 d ago").arg(duration_cast<hours>(age).count() / 24);
}

// The readout card's mini-trend: the last hour of the value, normalised to its
// own range like the Table's Trend column (services/sparkline.h).
class InspectorPanel::Sparkline final : public QWidget {
 public:
  Sparkline() {
    setObjectName(QStringLiteral("inspectorSparkline"));
    setFixedHeight(28);
    setToolTip(Tr("Trend, last hour"));
  }

  void SetSeries(std::vector<double> series) {
    series_ = std::move(series);
    setVisible(series_.size() >= 2);
    update();
  }

 protected:
  void paintEvent(QPaintEvent*) override {
    const std::vector<SparklinePoint> points = ComputeSparklinePoints(
        series_, static_cast<float>(width()), static_cast<float>(height()),
        /*padding=*/3.0f);
    if (points.size() < 2)
      return;
    QPolygonF polyline;
    polyline.reserve(static_cast<int>(points.size()));
    for (const SparklinePoint& point : points)
      polyline << QPointF{point.x, point.y};
    QPainter painter{this};
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen{scada::aui::ActiveThemeTokens().accent, 1.2,
                        Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin});
    painter.drawPolyline(polyline);
  }

 private:
  std::vector<double> series_;
};

InspectorPanel::InspectorPanel(InspectorPanelContext context, QWidget* parent)
    : QWidget{parent}, context_{std::move(context)} {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();
  setObjectName(QStringLiteral("inspectorPanel"));
  setStyleSheet(QStringLiteral("#inspectorPanel{background:%1;}")
                    .arg(tokens.bg_elevated.name()));

  auto* root = new QVBoxLayout{this};
  root->setContentsMargins(0, 0, 0, 0);

  stack_ = new QStackedWidget;
  stack_->setObjectName(QStringLiteral("inspectorStack"));
  stack_->addWidget(BuildEmptyState());   // index 0
  stack_->addWidget(BuildElementView());  // index 1
  stack_->addWidget(BuildEventView());    // index 2

  // Scroll rather than clip. A QStackedLayout's minimum height is the maximum
  // over all pages — including the hidden ones — and the element/event cards
  // are tall. Sharing the right dock column with the other panels drives this
  // widget below that minimum, and the content then spilled under the next
  // dock's title bar (the Control section disappearing behind "Device
  // diagnostics"). Inside a resizable scroll area the panel can be squeezed to
  // any height and the operator can still reach every row.
  auto* scroll = new QScrollArea{this};
  scroll->setObjectName(QStringLiteral("inspectorScroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  // The card, then the specialist sections a module adds below it
  // (AddSection). They sit outside the card's page, so a section's own
  // margins are not indented a second time by the card's.
  auto* content = new QWidget;
  auto* content_layout = new QVBoxLayout{content};
  content_layout->setContentsMargins(0, 0, 0, 0);
  content_layout->setSpacing(0);
  content_layout->addWidget(stack_);
  sections_ = new QWidget;
  sections_->setObjectName(QStringLiteral("inspectorSections"));
  sections_layout_ = new QVBoxLayout{sections_};
  sections_layout_->setContentsMargins(0, 0, 0, 0);
  sections_layout_->setSpacing(0);
  content_layout->addWidget(sections_);
  content_layout->addStretch(1);
  scroll->setWidget(content);
  content->installEventFilter(this);
  root->addWidget(scroll);
  scroll_ = scroll;

  Clear();
}

InspectorPanel::~InspectorPanel() = default;

int InspectorPanel::AddSection(const QString& title, QWidget* content) {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();
  auto* section = new QWidget;
  section->setObjectName(QStringLiteral("inspectorSection"));
  auto* layout = new QVBoxLayout{section};
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);
  // A rule and a heading in the card's own style, so the section reads as part
  // of the card rather than as a second panel stacked under it.
  auto* rule = new QFrame;
  rule->setFrameShape(QFrame::HLine);
  rule->setStyleSheet(
      QStringLiteral("color:%1;").arg(tokens.border.name(QColor::HexArgb)));
  layout->addWidget(rule);
  QLabel* heading = SectionHeader(title, tokens);
  heading->setContentsMargins(14, 8, 14, 0);
  layout->addWidget(heading);
  layout->addWidget(content);
  section->setVisible(false);
  sections_layout_->addWidget(section);
  sections_list_.push_back(Section{.widget = section, .applies = false});
  return static_cast<int>(sections_list_.size()) - 1;
}

void InspectorPanel::SetSectionApplies(int index, bool applies) {
  if (index < 0 || index >= static_cast<int>(sections_list_.size()))
    return;
  sections_list_[index].applies = applies;
  UpdateSectionVisibility();
}

void InspectorPanel::UpdateSectionVisibility() {
  // Sections describe an element, so an event card hides them whatever their
  // panels say. A device is an element with no value and so no card: its
  // section stands alone, in place of the empty state.
  const bool event_shown = stack_->currentIndex() == 2;
  for (const Section& section : sections_list_)
    section.widget->setVisible(!event_shown && section.applies);
  stack_->setVisible(stack_->currentIndex() != 0 || !HasContent());
  updateGeometry();
}

bool InspectorPanel::HasContent() const {
  return stack_->currentIndex() != 0 ||
         std::ranges::any_of(sections_list_, &Section::applies);
}

bool InspectorPanel::eventFilter(QObject* watched, QEvent* event) {
  // The card needs another width: new text, or the fonts it gets when it first
  // shows. The scroll area keeps that to itself, so without this the dock stays
  // at the last card's width and cuts this one off.
  if (event->type() == QEvent::LayoutRequest && scroll_ &&
      watched == scroll_->widget()) {
    updateGeometry();
  }
  return QWidget::eventFilter(watched, event);
}

QSize InspectorPanel::minimumSizeHint() const {
  // The scroll area clips sideways rather than scrolling, and its own minimum
  // says nothing of its content's. So the panel claims its widest card's
  // minimum: a dock narrowed to the bare floor cut off the quality pill and the
  // Open grid's third column. The floor keeps the cards their ~320 px layout
  // when the content is narrower — the empty state is — without holding the
  // dock wide while nothing is selected (UX audit 2026-11-25, item 5.4).
  constexpr int kMinimumWidth = 300;
  const QSize base = QWidget::minimumSizeHint();
  if (!scroll_ || !stack_)
    return base;
  const QWidget* page = stack_->currentWidget();
  int widest = page ? page->minimumSizeHint().width() : 0;
  for (const Section& section : sections_list_) {
    if (!section.widget->isHidden())
      widest = std::max(widest, section.widget->minimumSizeHint().width());
  }
  const int content = widest +
                      scroll_->verticalScrollBar()->sizeHint().width() +
                      2 * scroll_->frameWidth();
  return {std::max({base.width(), content, kMinimumWidth}), base.height()};
}

QWidget* InspectorPanel::BuildEmptyState() {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();
  auto* empty = new QWidget;
  auto* layout = new QVBoxLayout{empty};
  layout->setAlignment(Qt::AlignCenter);
  auto* label = new QLabel{Tr("Select an element to inspect it")};
  label->setWordWrap(true);
  label->setAlignment(Qt::AlignCenter);
  label->setStyleSheet(
      QStringLiteral("color:%1;padding:24px;").arg(tokens.fg_subtle.name()));
  layout->addWidget(label);
  return empty;
}

QWidget* InspectorPanel::BuildElementView() {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();
  auto* view = new QWidget;
  auto* layout = new QVBoxLayout{view};
  layout->setContentsMargins(14, 14, 14, 14);
  layout->setSpacing(14);

  // Header: title + node-id subtitle.
  title_ = new QLabel;
  title_->setWordWrap(true);
  title_->setStyleSheet(
      QStringLiteral("color:%1;font-size:14px;font-weight:600;")
          .arg(tokens.fg.name()));
  subtitle_ = new QLabel;
  subtitle_->setObjectName(QStringLiteral("inspectorSubtitle"));
  subtitle_->setWordWrap(true);
  subtitle_->setStyleSheet(
      QStringLiteral("color:%1;font-size:11px;").arg(tokens.fg_subtle.name()));
  layout->addWidget(title_);
  layout->addWidget(subtitle_);

  // A multiple selection's objects, one row each (ShowMultiple). Hidden for a
  // single element.
  multi_list_ = new QWidget;
  multi_list_->setObjectName(QStringLiteral("inspectorMultiList"));
  multi_list_layout_ = new QVBoxLayout{multi_list_};
  multi_list_layout_->setContentsMargins(0, 0, 0, 0);
  multi_list_layout_->setSpacing(4);
  multi_list_->setVisible(false);
  layout->addWidget(multi_list_);

  // State hero: big value + quality pill.
  auto* hero = new QFrame;
  hero->setObjectName(QStringLiteral("inspectorElementHero"));
  // Scoped to the frame itself, as the event hero's is: unscoped, the border
  // rule cascaded onto the child labels and boxed the readout on its own.
  hero->setStyleSheet(
      QStringLiteral("#inspectorElementHero{background:%1;border:1px solid %2;"
                     "border-radius:6px;}")
          .arg(tokens.surface_muted.name(),
               // HexArgb: the border token is translucent, and name()'s
               // default HexRgb drops the alpha and draws it opaque black.
               tokens.border.name(QColor::HexArgb)));
  auto* hero_column = new QVBoxLayout{hero};
  hero_column->setContentsMargins(14, 12, 14, 12);
  hero_column->setSpacing(6);
  auto* hero_layout = new QHBoxLayout;
  hero_layout->setContentsMargins(0, 0, 0, 0);
  hero_column->addLayout(hero_layout);
  // The readout and, under it, the out-of-limit badge. Both take the breached
  // band's severity colour through their palettes (principles §2: an
  // out-of-limit value recolours), and the badge says the breach in words and
  // an arrow, so colour is never the only signal (§5).
  auto* readout = new QVBoxLayout;
  readout->setContentsMargins(0, 0, 0, 0);
  readout->setSpacing(2);
  value_ = new QLabel;
  value_->setObjectName(QStringLiteral("inspectorValue"));
  value_->setFont(ReadoutFont(value_->font()));
  readout->addWidget(value_);
  limit_badge_ = new QLabel;
  limit_badge_->setObjectName(QStringLiteral("inspectorLimitBadge"));
  QFont badge_font = limit_badge_->font();
  badge_font.setWeight(QFont::DemiBold);
  limit_badge_->setFont(badge_font);
  limit_badge_->setVisible(false);
  readout->addWidget(limit_badge_);
  quality_ = new QLabel;
  quality_->setObjectName(QStringLiteral("qualityPill"));
  hero_layout->addLayout(readout);
  hero_layout->addStretch(1);
  hero_layout->addWidget(quality_);
  // The last hour beside the live value, so a reading that is drifting
  // towards a limit looks different from one that has sat there for an hour
  // (UX audit 2026-11-25, item 5.3).
  sparkline_ = new Sparkline;
  sparkline_->setVisible(false);
  hero_column->addWidget(sparkline_);
  hero_ = hero;
  layout->addWidget(hero);

  // Measurements section: the update time, then the node's configured limit
  // bands so the operator can see which threshold a coloured value crossed
  // (and how far the normal band reaches) without opening the limits editor.
  measurements_header_ = SectionHeader(Tr("Measurements"), tokens);
  layout->addWidget(measurements_header_);
  updated_row_ = KeyValueRow(Tr("Updated"), &updated_, tokens);
  layout->addWidget(updated_row_);

  limits_ = new QWidget;
  limits_->setObjectName(QStringLiteral("inspectorLimits"));
  limits_layout_ = new QVBoxLayout{limits_};
  limits_layout_->setContentsMargins(0, 0, 0, 0);
  limits_layout_->setSpacing(0);
  limits_header_ = SectionHeader(Tr("Limits"), tokens);
  limits_layout_->addWidget(limits_header_);
  layout->addWidget(limits_);

  series_ = BuildSeriesSection();
  layout->addWidget(series_);

  // Open section: the views this subject can be opened in, above the actions
  // that act on it. That order is the screens' -- readings, then Open, then
  // Actions (docs/product/ui-mockups/screens/summary.html).
  open_ = BuildOpenSection();
  layout->addWidget(open_);

  // Control section.
  control_header_ = SectionHeader(Tr("Control"), tokens);
  layout->addWidget(control_header_);
  control_ = new QPushButton{Tr("Control…")};
  control_->setObjectName(QStringLiteral("inspectorControl"));
  control_->setStyleSheet(
      QStringLiteral("QPushButton{background:%1;color:%2;border:none;"
                     "border-radius:6px;padding:8px;font-weight:600;}"
                     // A muted fill, not just muted text: a disabled control
                     // must not keep the accent's "actionable" colour.
                     "QPushButton:disabled{background:%4;color:%3;}")
          .arg(tokens.accent.name(), tokens.accent_fg.name(),
               tokens.fg_subtle.name(), tokens.surface_muted.name()));
  connect(control_, &QPushButton::clicked, this, [this] {
    if (context_.on_control)
      context_.on_control();
  });
  layout->addWidget(control_);
  control_hint_ = new QLabel;
  control_hint_->setObjectName(QStringLiteral("inspectorControlHint"));
  control_hint_->setWordWrap(true);
  control_hint_->setStyleSheet(
      QStringLiteral("color:%1;font-size:11px;").arg(tokens.fg_subtle.name()));
  layout->addWidget(control_hint_);

  // Why control is unavailable. A greyed button with no explanation leaves the
  // operator guessing whether the system is broken or they lack the right.
  control_reason_ = new QLabel;
  control_reason_->setObjectName(QStringLiteral("inspectorControlReason"));
  control_reason_->setWordWrap(true);
  control_reason_->setStyleSheet(
      QStringLiteral("color:%1;font-size:11px;").arg(tokens.fg_muted.name()));
  layout->addWidget(control_reason_);

  layout->addStretch(1);
  return view;
}

QWidget* InspectorPanel::BuildEventView() {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();
  auto* view = new QWidget;
  auto* layout = new QVBoxLayout{view};
  layout->setContentsMargins(14, 14, 14, 14);
  layout->setSpacing(14);

  // Header: source identity.
  event_title_ = new QLabel;
  event_title_->setObjectName(QStringLiteral("inspectorEventTitle"));
  event_title_->setWordWrap(true);
  event_title_->setStyleSheet(
      QStringLiteral("color:%1;font-size:14px;font-weight:600;")
          .arg(tokens.fg.name()));
  event_subtitle_ = new QLabel;
  event_subtitle_->setWordWrap(true);
  event_subtitle_->setStyleSheet(
      QStringLiteral("color:%1;font-size:11px;").arg(tokens.fg_subtle.name()));
  layout->addWidget(event_title_);
  layout->addWidget(event_subtitle_);

  // Alarm hero: the severity band pill (colour + name + number — colour is
  // never the only signal) over the message.
  auto* hero = new QFrame;
  hero->setObjectName(QStringLiteral("inspectorEventHero"));
  // Scoped to the frame itself: an unscoped border rule would cascade onto
  // the child labels.
  hero->setStyleSheet(
      QStringLiteral("#inspectorEventHero{background:%1;border:1px solid %2;"
                     "border-radius:6px;}")
          .arg(tokens.surface_muted.name(),
               // HexArgb: the border token is translucent, and name()'s
               // default HexRgb drops the alpha and draws it opaque black.
               tokens.border.name(QColor::HexArgb)));
  auto* hero_layout = new QVBoxLayout{hero};
  hero_layout->setContentsMargins(14, 12, 14, 12);
  hero_layout->setSpacing(8);
  event_severity_ = new QLabel;
  event_severity_->setObjectName(QStringLiteral("inspectorEventSeverity"));
  hero_layout->addWidget(event_severity_, 0, Qt::AlignLeft);
  event_message_ = new QLabel;
  event_message_->setObjectName(QStringLiteral("inspectorEventMessage"));
  event_message_->setWordWrap(true);
  event_message_->setStyleSheet(
      QStringLiteral("color:%1;font-size:13px;font-weight:600;")
          .arg(tokens.fg.name()));
  hero_layout->addWidget(event_message_);
  layout->addWidget(hero);

  // Event details.
  layout->addWidget(SectionHeader(Tr("Event"), tokens));
  layout->addWidget(KeyValueRow(Tr("Time"), &event_time_, tokens));
  layout->addWidget(
      KeyValueRow(Tr("Acknowledged"), &event_acknowledged_, tokens));
  event_time_->setObjectName(QStringLiteral("inspectorEventTime"));
  event_acknowledged_->setObjectName(
      QStringLiteral("inspectorEventAcknowledged"));

  // Acknowledge action, through the journal's own command.
  acknowledge_ = new QPushButton{Tr("Acknowledge")};
  acknowledge_->setObjectName(QStringLiteral("inspectorAcknowledge"));
  acknowledge_->setStyleSheet(
      QStringLiteral("QPushButton{background:%1;color:%2;border:none;"
                     "border-radius:6px;padding:8px;font-weight:600;}"
                     "QPushButton:disabled{background:%3;color:%4;}")
          .arg(tokens.accent.name(), tokens.accent_fg.name(),
               tokens.surface_muted.name(), tokens.fg_subtle.name()));
  connect(acknowledge_, &QPushButton::clicked, this, [this] {
    if (context_.on_acknowledge)
      context_.on_acknowledge();
  });
  layout->addWidget(acknowledge_);

  // Go to source: opens the alarm's source element in a graph. Secondary
  // styling — Acknowledge keeps the accent as the card's primary action.
  go_to_source_ = new QPushButton{Tr("To graph")};
  go_to_source_->setObjectName(QStringLiteral("inspectorGoToSource"));
  go_to_source_->setStyleSheet(
      QStringLiteral("QPushButton{background:%1;color:%2;border:1px solid %3;"
                     "border-radius:6px;padding:8px;font-weight:600;}"
                     "QPushButton:disabled{color:%4;}")
          .arg(tokens.surface_muted.name(), tokens.fg.name(),
               tokens.border.name(QColor::HexArgb), tokens.fg_subtle.name()));
  connect(go_to_source_, &QPushButton::clicked, this, [this] {
    if (context_.on_go_to_source)
      context_.on_go_to_source();
  });
  layout->addWidget(go_to_source_);

  // History: the event's own lifecycle, so "when did this happen and has
  // anyone responded" is answered in the card rather than by reading the
  // journal's columns.
  timeline_ = new QWidget;
  timeline_->setObjectName(QStringLiteral("inspectorTimeline"));
  timeline_layout_ = new QVBoxLayout{timeline_};
  timeline_layout_->setContentsMargins(0, 0, 0, 0);
  timeline_layout_->setSpacing(0);
  timeline_layout_->addWidget(SectionHeader(Tr("History"), tokens));
  layout->addWidget(timeline_);

  layout->addStretch(1);
  return view;
}

void InspectorPanel::ShowTimeline(
    const std::vector<InspectorTimelineRow>& timeline) {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();

  // Rebuild: the steps belong to the selected event, so they change with the
  // selection rather than with the value.
  QVBoxLayout* layout = timeline_layout_;
  while (layout->count() > 1) {
    QLayoutItem* item = layout->takeAt(1);
    delete item->widget();
    delete item;
  }

  timeline_->setVisible(!timeline.empty());
  if (timeline.empty())
    return;

  for (const InspectorTimelineRow& step : timeline) {
    auto* row = new QWidget;
    row->setObjectName(QStringLiteral("inspectorTimelineRow"));
    auto* row_layout = new QHBoxLayout{row};
    row_layout->setContentsMargins(0, 3, 0, 3);
    row_layout->setSpacing(9);

    // A step that has not happened yet shows an em dash where its time would
    // be, so the column stays aligned and the gap reads as "not yet".
    auto* time =
        new QLabel{step.time.isEmpty() ? QStringLiteral("—") : step.time};
    time->setObjectName(QStringLiteral("inspectorTimelineTime"));
    // Mono so the times form a readable column.
    time->setFont(scada::aui::MonoValueFont());
    time->setStyleSheet(QStringLiteral("color:%1;font-size:11px;")
                            .arg(tokens.fg_subtle.name()));
    auto* text = new QLabel{step.text};
    text->setWordWrap(true);
    text->setStyleSheet(
        QStringLiteral("color:%1;font-size:11px;").arg(tokens.fg_muted.name()));

    row_layout->addWidget(time);
    row_layout->addWidget(text, 1);
    layout->addWidget(row);
  }
}

void InspectorPanel::Clear() {
  spec_.reset();
  multi_specs_.clear();
  stack_->setCurrentIndex(0);
  for (Section& section : sections_list_)
    section.applies = false;
  UpdateSectionVisibility();
  // The series section belongs to a selection, not to the panel: leaving it
  // filled would let the next element card open reporting the previous view's
  // series until the host got round to saying otherwise.
  ShowSeries(std::nullopt);
}

void InspectorPanel::ShowSelection(const SelectionModel& selection) {
  if (selection.empty()) {
    Clear();
    return;
  }
  if (selection.multiple()) {
    ShowMultiple(selection);
    return;
  }

  // A journal-event selection shows the alarm card.
  if (const std::optional<scada::Event>& event = selection.event()) {
    spec_.reset();
    const NodeRef& source_node = selection.node();
    const QString source =
        source_node
            ? QString::fromStdU16String(ToString16(source_node.display_name()))
            : QString::fromStdString(
                  NodeIdToScadaString(event->source_node_id));
    // The lifecycle steps carry the time only: the card's Event section
    // already states the date, so repeating it on every row would crowd them.
    std::vector<InspectorTimelineRow> timeline;
    for (const events::EventTimelineEntry& entry :
         events::BuildEventTimeline(*event)) {
      timeline.push_back(
          {.time = scada::IsNull(entry.time)
                       ? QString{}
                       : QString::fromStdString(
                             FormatTime(entry.time, TIME_FORMAT_TIME)),
           .text = Tr(events::EventTimelineStepText(entry.step))});
    }

    ShowEvent(InspectorEventView{
        .source = source,
        .node_id_text =
            QString::fromStdString(NodeIdToScadaString(event->source_node_id)),
        .message = QString::fromStdU16String(event->message.text),
        .severity = event->severity,
        .time_text = QString::fromStdString(
            FormatTime(event->time, TIME_FORMAT_DATE | TIME_FORMAT_TIME)),
        .acknowledged_text =
            event->acked ? QString::fromStdString(
                               FormatTime(event->acknowledged_time,
                                          TIME_FORMAT_DATE | TIME_FORMAT_TIME))
                         : QString::fromStdU16String(Translate("— pending —")),
        .acknowledgeable = !event->acked && context_.is_acknowledge_enabled &&
                           context_.is_acknowledge_enabled(),
        .source_available = context_.is_go_to_source_enabled &&
                            context_.is_go_to_source_enabled(),
        .timeline = std::move(timeline)});
    return;
  }

  const TimedDataSpec& source = selection.timed_data();
  if (source.node_id().is_null() && source.formula().empty()) {
    // A non-Variable node selection (a folder/object) carries no live value and
    // no data spec, so its title/value would render blank. Show the empty state
    // rather than an empty element card. A node-less spec with a formula (a
    // Table expression row) does carry a live value and is shown.
    Clear();
    return;
  }

  title_->setText(QString::fromStdU16String(selection.GetTitle()));

  // Copy the selection's connected spec (which shares the underlying live
  // TimedData) and own its update handler, so the readout keeps ticking
  // while this element stays selected.
  spec_ = std::make_unique<TimedDataSpec>(source);
  // The live value plus the trailing hour the readout's sparkline draws, the
  // window the Table's Trend column reads.
  spec_->SetFrom(scada::Now() - kSparklineWindow);
  // Refresh on either delivery path. The live current value — the only thing a
  // SetCurrentOnly spec delivers — arrives as a PROPERTY_CURRENT change through
  // property_change_handler, not as a buffer update; wiring only update_handler
  // left the readout frozen at whatever it showed when the element was
  // selected, since a current-only spec produces no buffer updates.
  spec_->update_handler = [this](std::span<const scada::DataValue>) {
    RefreshValue();
  };
  spec_->property_change_handler = [this](const PropertySet&) {
    RefreshValue();
  };
  // The age beside the update time grows with no delivery to repaint it.
  if (!age_timer_) {
    age_timer_ = new QTimer{this};
    age_timer_->setInterval(std::chrono::seconds{15});
    connect(age_timer_, &QTimer::timeout, this, [this] {
      if (spec_)
        RefreshValue();
    });
  }
  age_timer_->start();
  subtitle_->setText(QString::fromStdString(spec_->formula()));

  // Ask the host for the node's limit bands. RefreshValue below reads whatever
  // is resident *now*, which for a node the operator just clicked is nothing —
  // the bands are property children and the selection fetched only the node —
  // so without this the Measurements block renders the update time and stops
  // there.
  if (context_.load_limits) {
    if (const NodeRef node = spec_->node()) {
      // Guarded twice, because the fetch outlives the call: by the panel still
      // existing, and by the selection still being the one that asked. A reply
      // for a node the operator has since moved off would repaint the card with
      // another signal's bands.
      const QPointer<InspectorPanel> alive{this};
      const scada::NodeId requested = node.node_id();
      context_.load_limits(node, [this, alive, requested] {
        if (!alive || !spec_ || spec_->node().node_id() != requested)
          return;
        RefreshValue();
      });
    }
  }

  RefreshValue();
  stack_->setCurrentIndex(1);
  UpdateSectionVisibility();
}

void InspectorPanel::SetMultipleMode(bool multiple) {
  // A multiple selection has no one readout, limits or command to offer, so
  // those sections give way to the list; the Open section serves both.
  multi_list_->setVisible(multiple);
  for (QWidget* widget : {hero_, measurements_header_, updated_row_,
                          control_header_, static_cast<QWidget*>(control_)}) {
    widget->setVisible(!multiple);
  }
  if (multiple) {
    limits_->setVisible(false);
    control_hint_->setVisible(false);
    control_reason_->setVisible(false);
  } else {
    multi_specs_.clear();
  }
}

void InspectorPanel::ShowMultiple(const SelectionModel& selection) {
  // The selected objects, each with its live value: what the mimic's
  // Measurements strip showed until 2026-11-28, now for any view's multiple
  // selection (docs/client/ux/view-detail-consolidation.md, slice 3).
  spec_.reset();
  multi_specs_.clear();
  SetMultipleMode(true);
  const NodeIdSet node_ids = selection.GetMultipleNodeIds();
  title_->setText(Tr("%1 objects selected").arg(node_ids.size()));
  subtitle_->clear();

  while (QLayoutItem* item = multi_list_layout_->takeAt(0)) {
    delete item->widget();
    delete item;
  }
  // A dozen rows fit the column; beyond that the Open section's Table is the
  // place to read them.
  constexpr std::size_t kMaxRows = 12;
  const scada::aui::ThemeTokens& tokens = InspectorTokens();
  std::size_t shown = 0;
  for (const scada::NodeId& node_id : node_ids) {
    if (shown == kMaxRows)
      break;
    ++shown;
    auto spec = std::make_unique<TimedDataSpec>(selection.timed_data_service(),
                                                node_id);
    auto* row = new QWidget;
    row->setObjectName(QStringLiteral("inspectorMultiRow"));
    auto* row_layout = new QHBoxLayout{row};
    row_layout->setContentsMargins(0, 0, 0, 0);
    auto* name = new QLabel;
    name->setStyleSheet(
        QStringLiteral("color:%1;").arg(tokens.fg_muted.name()));
    auto* value = new QLabel;
    value->setFont(ReadoutFont(value->font()));
    row_layout->addWidget(name, 1);
    row_layout->addWidget(value);
    multi_list_layout_->addWidget(row);
    TimedDataSpec* spec_ptr = spec.get();
    const auto update = [spec_ptr, name, value] {
      name->setText(QString::fromStdU16String(spec_ptr->GetTitle().text));
      value->setText(QString::fromStdU16String(spec_ptr->GetCurrentString(
          ValueFormat{FORMAT_QUALITY | FORMAT_UNITS})));
    };
    spec->property_change_handler = [update](const PropertySet&) { update(); };
    update();
    multi_specs_.push_back(std::move(spec));
  }
  if (node_ids.size() > shown) {
    auto* more = new QLabel{Tr("…and %1 more").arg(node_ids.size() - shown)};
    more->setStyleSheet(
        QStringLiteral("color:%1;").arg(tokens.fg_subtle.name()));
    multi_list_layout_->addWidget(more);
  }

  ShowOpenActions(context_.open_actions ? context_.open_actions()
                                        : std::vector<InspectorOpenAction>{});
  stack_->setCurrentIndex(1);
  UpdateSectionVisibility();
}

void InspectorPanel::RefreshValue() {
  InspectorElementView element{.title = title_->text(),
                               .node_id_text = subtitle_->text()};
  if (spec_) {
    element.value_text = QString::fromStdU16String(spec_->GetCurrentString(
        ValueFormat{FORMAT_QUALITY | FORMAT_UNITS | FORMAT_STATUS}));
    element.quality = DataQualityFor(spec_->current());
    element.updated_text = QString::fromStdString(
        FormatTime(spec_->change_time(), TIME_FORMAT_TIME));
    if (!scada::IsNull(spec_->change_time())) {
      element.updated_age_text =
          FormatUpdatedAge(std::chrono::duration_cast<std::chrono::seconds>(
              scada::Now() - spec_->change_time()));
    }
    element.trend =
        NumericSeries(spec_->values(), scada::Now() - kSparklineWindow);
    element.limits = MakeLimitRows(spec_->node(), spec_->current());
  }

  // Which views accept this subject is the host's to judge -- it owns the
  // command resolution -- so the section is filled from the hook rather than
  // derived here. Unwired, the block stays hidden.
  if (context_.open_actions)
    element.open_actions = context_.open_actions();

  element.controllable =
      context_.is_control_enabled && context_.is_control_enabled();
  // The host explains an unavailable control: it owns the command resolution
  // and the session, which the panel cannot see.
  if (!element.controllable && context_.control_reason)
    element.control_reason = context_.control_reason();
  if (element.controllable && spec_ && context_.control_hint)
    element.control_hint = context_.control_hint(spec_->node());

  ShowElement(element);
}

QWidget* InspectorPanel::BuildSeriesSection() {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();

  auto* series = new QWidget;
  series->setObjectName(QStringLiteral("inspectorSeries"));
  auto* layout = new QVBoxLayout{series};
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(SectionHeader(Tr("Series"), tokens));

  // The trend pens, one clickable swatch each: the colours a new series is
  // given (aui/qt/trend_pens.h), so the series' own colour is on offer and
  // ringed. The colour-name palette this used to offer led with black, white
  // and pure red, yellow and green — the alarm and quality hues a pen must not
  // borrow (docs/client/ux/principles.md §1; UX audit 2026-11-25, item 5.7) —
  // and held none of the pens, so no swatch was ever marked current.
  series_swatches_ = new QWidget;
  series_swatches_->setObjectName(QStringLiteral("inspectorSeriesSwatches"));
  auto* swatches = new QGridLayout{series_swatches_};
  swatches->setContentsMargins(0, 6, 0, 6);
  swatches->setSpacing(6);
  constexpr int kSwatchesPerRow = 8;
  const std::span<const QColor> pens = TrendPenSequence();
  for (std::size_t i = 0; i < pens.size(); ++i) {
    const QColor color = pens[i];
    auto* swatch = new QPushButton;
    swatch->setObjectName(QStringLiteral("inspectorSeriesSwatch"));
    swatch->setFixedSize(22, 22);
    swatch->setCursor(Qt::PointingHandCursor);
    // The colour is the button's meaning, so it is also its accessible name --
    // a grid of identical unlabelled squares is unusable by keyboard or reader.
    swatch->setAccessibleName(Tr(TrendPenNameKey(i)));
    swatch->setToolTip(swatch->accessibleName());
    // Kept for the fill below, which has to find the swatch matching the
    // series' current colour without re-deriving this layout.
    swatch->setProperty("seriesColor", color);
    connect(swatch, &QPushButton::clicked, this, [this, color] {
      if (context_.on_series_color_chosen)
        context_.on_series_color_chosen(color);
    });
    const int index = static_cast<int>(i);
    swatches->addWidget(swatch, index / kSwatchesPerRow,
                        index % kSwatchesPerRow);
  }
  // A series an operator coloured outside the pens — a window saved before
  // they existed — still has its colour shown and ringed, in a swatch of its
  // own after the pens. ShowSeries fills and shows it only then.
  series_own_swatch_ = new QPushButton;
  series_own_swatch_->setObjectName(QStringLiteral("inspectorSeriesSwatch"));
  series_own_swatch_->setFixedSize(22, 22);
  series_own_swatch_->setVisible(false);
  connect(series_own_swatch_, &QPushButton::clicked, this, [this] {
    if (context_.on_series_color_chosen)
      context_.on_series_color_chosen(
          series_own_swatch_->property("seriesColor").value<QColor>());
  });
  {
    const int index = static_cast<int>(pens.size());
    swatches->addWidget(series_own_swatch_, index / kSwatchesPerRow,
                        index % kSwatchesPerRow);
  }
  layout->addWidget(series_swatches_);

  // Display flags. Read-outs rather than switches: they are toggled by the
  // chart's own commands, and a control here would be a second way to write
  // something the view already owns.
  layout->addWidget(KeyValueRow(Tr("Own pane"), &series_own_pane_, tokens));
  layout->addWidget(KeyValueRow(Tr("Show dots"), &series_dots_, tokens));
  layout->addWidget(KeyValueRow(Tr("Stepped"), &series_stepped_, tokens));

  series->setVisible(false);
  return series;
}

void InspectorPanel::ShowSeries(
    const std::optional<InspectorSeriesView>& series) {
  if (!series_)
    return;

  if (!series) {
    series_->setVisible(false);
    return;
  }

  // Ring the swatch the series is currently drawn in. Comparing rgb() rather
  // than the QColor keeps a colour that arrived through a QPalette or a saved
  // profile -- same channels, possibly a different spec -- matching the
  // palette entry it came from.
  const auto* tokens = &InspectorTokens();
  // Compared with alpha (`rgba()`, not `rgb()`): the palette's Transparent and
  // Black differ in nothing else, so dropping alpha makes a black series match
  // both. The first match wins in any case, so exactly one swatch is ever
  // marked.
  const std::span<const QColor> pens = TrendPenSequence();
  const bool is_pen = std::ranges::any_of(pens, [&](const QColor& pen) {
    return pen.rgba() == series->color.rgba();
  });
  series_own_swatch_->setProperty("seriesColor", series->color);
  series_own_swatch_->setAccessibleName(series->color.name());
  series_own_swatch_->setToolTip(series->color.name());
  series_own_swatch_->setVisible(!is_pen);

  bool marked = false;
  for (QPushButton* swatch : series_swatches_->findChildren<QPushButton*>(
           QStringLiteral("inspectorSeriesSwatch"))) {
    const QColor color = swatch->property("seriesColor").value<QColor>();
    const bool active = !marked && color.rgba() == series->color.rgba();
    marked = marked || active;
    swatch->setStyleSheet(
        QStringLiteral(
            "QPushButton{background:%1;border:%2;border-radius:4px;}")
            .arg(color.name(),
                 active ? QStringLiteral("2px solid %1").arg(tokens->fg.name())
                        : QStringLiteral("none")));
    // Colour is never the only signal, and a ring is not one a screen reader
    // can see: the active swatch says so in words as well.
    swatch->setAccessibleDescription(active ? Tr("Current colour") : QString{});
  }

  const QString yes = Tr("Yes");
  const QString no = Tr("No");
  series_own_pane_->setText(series->own_pane ? yes : no);
  series_dots_->setText(series->dots ? yes : no);
  series_stepped_->setText(series->stepped ? yes : no);
  series_->setVisible(true);
}

void InspectorPanel::ShowEvent(const InspectorEventView& event) {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();

  event_title_->setText(event.source);
  event_subtitle_->setText(event.node_id_text);
  event_message_->setText(event.message.isEmpty() ? QStringLiteral("—")
                                                  : event.message);

  // The severity band pill: named + numbered, coloured from the shared ramp
  // (a routine severity reads as a neutral pill; colour is never the only
  // signal — the name and number carry the state).
  QString severity_text =
      QString::fromStdU16String(events::EventSeverityLabel(event.severity));
  if (!severity_text.isEmpty())
    severity_text += QLatin1Char(' ');
  severity_text += QString::number(event.severity);
  const std::optional<scada::aui::Color> band_color =
      scada::aui::SeverityColor(events::SeverityLevelForEvent(event.severity));
  const QColor pill = band_color ? band_color->qcolor() : tokens.fg_muted;
  event_severity_->setText(severity_text);
  event_severity_->setStyleSheet(
      QStringLiteral("#inspectorEventSeverity{color:%1;border:1px solid %1;"
                     "border-radius:9px;padding:1px 10px;font-weight:600;}")
          .arg(pill.name()));

  event_time_->setText(event.time_text.isEmpty() ? QStringLiteral("—")
                                                 : event.time_text);
  event_acknowledged_->setText(event.acknowledged_text.isEmpty()
                                   ? QStringLiteral("—")
                                   : event.acknowledged_text);
  acknowledge_->setEnabled(event.acknowledgeable);
  go_to_source_->setEnabled(event.source_available);

  ShowTimeline(event.timeline);

  stack_->setCurrentIndex(2);
  UpdateSectionVisibility();
}

void InspectorPanel::ShowElement(const InspectorElementView& element) {
  SetMultipleMode(false);
  const scada::aui::ThemeTokens& tokens = InspectorTokens();

  title_->setText(element.title);
  subtitle_->setText(element.node_id_text);
  value_->setText(element.value_text.isEmpty() ? QStringLiteral("—")
                                               : element.value_text);

  // An out-of-limit readout recolours in the breached band's own severity --
  // amber for Hi/Lo, red for HiHi/LoLo -- and the badge names the breach. The
  // quality pill is independent: an out-of-limit value can be perfectly good
  // data, and quality says only that.
  const LimitBand breach = BreachedLimitBand(element.limits);
  const std::optional<QColor> breach_color = LimitBreachColor(breach);
  SetTextColor(*value_, breach_color);
  SetTextColor(*limit_badge_, breach_color);
  if (breach_color) {
    limit_badge_->setText(LimitBreachBadgeText(element.limits));
  } else {
    limit_badge_->clear();
  }
  limit_badge_->setVisible(breach_color.has_value());

  // The shared band and its label, so the pill says what the table's Quality
  // column says for the same value (backlog 1120). No data is deliberately
  // neutral rather than alarming: nothing is wrong with the process, the
  // client simply has no reading -- but it must not borrow the good band's
  // colour or wording.
  const QString quality_text =
      QString::fromStdU16String(DataQualityLabel(element.quality));
  QColor pill = tokens.fg_muted;
  if (element.quality) {
    switch (*element.quality) {
      case scada::aui::Quality::kGood:
        // Good is the normal case: worded, but not coloured. A green pill was
        // the most saturated thing in the value card and competed with the
        // limit-breach badge beside it (UX audit 2026-11-25, item 2.2;
        // principles.md §1).
        break;
      case scada::aui::Quality::kUncertain:
        pill = tokens.uncertain;
        break;
      case scada::aui::Quality::kBad:
        pill = tokens.bad;
        break;
    }
  }
  quality_->setText(quality_text);
  quality_->setStyleSheet(
      QStringLiteral("#qualityPill{color:%1;border:1px solid %1;"
                     "border-radius:9px;padding:1px 10px;font-weight:600;}")
          .arg(pill.name()));

  if (element.updated_text.isEmpty()) {
    updated_->setText(QStringLiteral("—"));
  } else if (element.updated_age_text.isEmpty()) {
    updated_->setText(element.updated_text);
  } else {
    // A middle dot between the time and its age; built from characters, as a
    // separator is not words to translate.
    const QString separator =
        QString{QChar{u' '}} + QChar{u'\u00B7'} + QChar{u' '};
    updated_->setText(element.updated_text + separator +
                      element.updated_age_text);
  }
  sparkline_->SetSeries(element.trend);

  ShowLimits(element.limits);
  ShowOpenActions(element.open_actions);

  control_->setEnabled(element.controllable);
  // Whether the command goes in one stage or two, and whether it is
  // confirmed, depends on the object and the profile; a hint that always said
  // "two-stage confirm" was false for most of them (backlog 1074).
  control_hint_->setText(element.control_hint.isEmpty()
                             ? Tr("Opens the Control dialog.")
                             : element.control_hint);
  control_hint_->setVisible(element.controllable);
  control_reason_->setText(element.control_reason);
  control_reason_->setVisible(!element.controllable &&
                              !element.control_reason.isEmpty());

  stack_->setCurrentIndex(1);
  UpdateSectionVisibility();
}

void InspectorPanel::ShowLimits(const std::vector<InspectorLimitRow>& limits) {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();

  // Rebuild the rows: the set of configured bands belongs to the node, so it
  // changes with the selection rather than with the value.
  QVBoxLayout* layout = limits_layout_;
  while (layout->count() > 1) {
    QLayoutItem* item = layout->takeAt(1);
    delete item->widget();
    delete item;
  }

  limits_->setVisible(!limits.empty());
  if (limits.empty())
    return;

  for (const InspectorLimitRow& limit : limits) {
    QLabel* value_label = nullptr;
    QWidget* row = KeyValueRow(limit.label, &value_label, tokens);
    // The breached band explains the value's colour, so it takes the same
    // severity colour as the readout -- the band's own, not a blanket red --
    // and the badge above says the breach in words.
    value_label->setObjectName(limit.breached
                                   ? QStringLiteral("inspectorLimitBreached")
                                   : QStringLiteral("inspectorLimitValue"));
    value_label->setText(limit.value);
    if (limit.breached) {
      SetTextColor(*value_label, LimitBreachColor(limit.band));
      QFont font = value_label->font();
      font.setWeight(QFont::Bold);
      value_label->setFont(font);
    }
    layout->addWidget(row);
  }
}

QWidget* InspectorPanel::BuildOpenSection() {
  const scada::aui::ThemeTokens& tokens = InspectorTokens();

  auto* open = new QWidget;
  open->setObjectName(QStringLiteral("inspectorOpen"));
  auto* layout = new QVBoxLayout{open};
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(SectionHeader(Tr("Open"), tokens));

  auto* grid_host = new QWidget;
  grid_host->setObjectName(QStringLiteral("inspectorOpenGrid"));
  open_grid_ = new QGridLayout{grid_host};
  open_grid_->setContentsMargins(0, 6, 0, 0);
  open_grid_->setSpacing(6);
  layout->addWidget(grid_host);

  open->setVisible(false);
  return open;
}

void InspectorPanel::ShowOpenActions(
    const std::vector<InspectorOpenAction>& actions) {
  if (!open_ || !open_grid_)
    return;

  const scada::aui::ThemeTokens& tokens = InspectorTokens();

  // Rebuild rather than reuse: which views accept the subject changes with the
  // selection, so a kept button would offer a view this subject cannot open.
  while (QLayoutItem* item = open_grid_->takeAt(0)) {
    delete item->widget();
    delete item;
  }

  // Nothing to open is a state, not an error -- an unwired host, or a subject
  // no view accepts. Hide the whole block rather than leave a bare header.
  open_->setVisible(!actions.empty());
  if (actions.empty())
    return;

  // Three across, as `.opengrid`'s `repeat(3, minmax(0, 1fr))` draws it.
  constexpr int kButtonsPerRow = 3;
  int index = 0;
  for (const InspectorOpenAction& action : actions) {
    auto* button = new QPushButton{action.title};
    button->setObjectName(QStringLiteral("inspectorOpenButton"));
    if (!action.icon.isNull())
      button->setIcon(action.icon);
    // The command id is the button's identity for anything that has to find
    // the button for a given view -- the title is translated, so it cannot
    // serve.
    button->setProperty("openCommandId", action.command_id);
    button->setCursor(Qt::PointingHandCursor);
    button->setStyleSheet(
        QStringLiteral("QPushButton{background:%1;color:%2;"
                       "border:1px solid %3;border-radius:6px;"
                       "padding:4px 6px;font-weight:600;}")
            .arg(tokens.surface_muted.name(), tokens.fg.name(),
                 tokens.border_strong.name()));
    const unsigned command_id = action.command_id;
    connect(button, &QPushButton::clicked, this, [this, command_id] {
      if (context_.on_open)
        context_.on_open(command_id);
    });
    open_grid_->addWidget(button, index / kButtonsPerRow,
                          index % kButtonsPerRow);
    ++index;
  }
}
