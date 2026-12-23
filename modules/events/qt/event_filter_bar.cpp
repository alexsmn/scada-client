#include "events/qt/event_filter_bar.h"

#include "aui/qt/theme_qt.h"
#include "aui/severity_colors.h"
#include "aui/translation.h"
#include "base/awaitable.h"
#include "model/data_items_node_ids.h"
#include "node_service/node_service.h"
#include "node_service/node_util.h"
#include "scada/standard_node_ids.h"

#include <QAbstractItemView>
#include <QCheckBox>
#include <QComboBox>
#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QTimer>
#include <QWidget>

#include <algorithm>
#include <utility>

namespace {

// The design tokens for the active theme (the bar is only built under a token
// theme, so the legacy fallback is harmless).
const scada::aui::ThemeTokens& BarTokens() {
  return scada::aui::ActiveThemeTokens();
}

// Labels for the period presets, one per entry in `EventPeriodRanges()`. Kept
// in lock-step with that table. Reuses the existing period-action translations.
std::vector<std::u16string> PeriodLabels() {
  return {Translate("15 min"),        Translate("Hour"),
          Translate("Day"),           Translate("Week"),
          Translate("Month"),         Translate("Previous day"),
          Translate("Previous week"), Translate("Previous month")};
}

// A combo box as wide as its current item needs, not as its longest one. The
// long labels, "Previous week" and the like, otherwise take their room from the
// search box in a journal that shows a short one. The popup keeps the full
// width.
class CurrentItemComboBox final : public QComboBox {
 public:
  explicit CurrentItemComboBox(QWidget* parent) : QComboBox{parent} {
    QObject::connect(this, &QComboBox::currentIndexChanged, this,
                     [this] { FitToCurrentItem(); });
  }

  // Call after filling the list; later changes are followed.
  void FitToCurrentItem() {
    const QFontMetrics metrics = fontMetrics();
    int widest = 0;
    for (int i = 0; i < count(); ++i)
      widest = std::max(widest, metrics.horizontalAdvance(itemText(i)));
    // With no item current, any item's width will do.
    const int current =
        metrics.horizontalAdvance(itemText(std::max(currentIndex(), 0)));
    const int full_width = sizeHint().width();
    setMaximumWidth(full_width - widest + current);
    view()->setMinimumWidth(full_width);
  }

 protected:
  void changeEvent(QEvent* event) override {
    QComboBox::changeEvent(event);
    if (event->type() == QEvent::FontChange ||
        event->type() == QEvent::StyleChange) {
      FitToCurrentItem();
    }
  }
};

}  // namespace

Awaitable<std::vector<EventAreaEntry>> BrowseEventAreas(
    NodeService& node_service) {
  std::vector<EventAreaEntry> areas;

  // Browse the same root the object tree uses (`DataItems`, "Все объекты"): its
  // immediate `Organizes` children are the operator-facing top-level groupings.
  // ObjectsFolder is one level too high — it holds the standard OPC folders and
  // the "Все объекты"/"Все оборудование" containers, not the areas themselves.
  co_await node_service.Fetch(scada::data_items::id::DataItems,
                              NodeFetchStatus::NodeAndChildren);

  for (NodeRef& child : node_service.GetTargets(
           scada::data_items::id::DataItems, scada::id::Organizes,
           /*forward=*/true)) {
    co_await child.Fetch(NodeFetchStatus::NodeOnly);
    // Areas are the object groupings above the data items; a top-level leaf
    // data item (e.g. a loose tag) is not an area, so skip it.
    if (IsInstanceOf(child, scada::data_items::id::DataItemType))
      continue;
    areas.push_back({child.node_id(), GetFullDisplayName(child)});
  }

  co_return areas;
}

const std::vector<scada::RelativeTimeRange>& EventPeriodRanges() {
  // Mirrors the toolbar's ID_TIME_RANGE_* quick-picks so a range set there
  // reflects onto the matching preset here.
  static const std::vector<scada::RelativeTimeRange> ranges = {
      scada::RelativeTimeRange{std::chrono::minutes(15)},
      scada::RelativeTimeRange{std::chrono::hours(1)},
      scada::RelativeTimeRange{scada::RelativeTimeRange::Type::Day},
      scada::RelativeTimeRange{scada::RelativeTimeRange::Type::Week},
      scada::RelativeTimeRange{scada::RelativeTimeRange::Type::Month},
      scada::RelativeTimeRange{scada::RelativeTimeRange::Type::PreviousDay},
      scada::RelativeTimeRange{scada::RelativeTimeRange::Type::PreviousWeek},
      scada::RelativeTimeRange{scada::RelativeTimeRange::Type::PreviousMonth},
  };
  return ranges;
}

int EventPeriodPresetIndex(const scada::RelativeTimeRange& range) {
  const auto& ranges = EventPeriodRanges();
  for (size_t i = 0; i < ranges.size(); ++i) {
    if (ranges[i] == range)
      return static_cast<int>(i);
  }
  // No quick-pick matches this range (e.g. an arbitrary custom window).
  return -1;
}

QWidget* MakeEventFilterBar(EventFilterBarContext context) {
  auto* bar = new QWidget;
  bar->setObjectName(QStringLiteral("eventFilterBar"));
  // The bar's controls must not set the minimum width of the journal, and
  // through it the main window's: the screenshot fixture, which opens the
  // window below its minimum, measured 1176 px with the old controls and 1406
  // once «Зона» joined them (2026-11-28), wider than a 1366 px laptop screen.
  // Horizontally Ignored, a narrow journal clips the bar's right end instead.
  bar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);

  const scada::aui::ThemeTokens& tokens = BarTokens();
  bar->setStyleSheet(
      QStringLiteral(
          "#eventFilterBar{background:%1;border-bottom:1px solid %2;}")
          .arg(tokens.bg_elevated.name(), tokens.border.name()));

  auto* layout = new QHBoxLayout{bar};
  layout->setContentsMargins(10, 5, 10, 5);
  layout->setSpacing(12);

  if (context.show_unacknowledged_only) {
    auto* unacknowledged = new QCheckBox{
        QString::fromStdU16String(Translate("Unacknowledged only")), bar};
    unacknowledged->setObjectName(QStringLiteral("unacknowledgedOnly"));
    unacknowledged->setChecked(context.unacknowledged_only);
    QObject::connect(unacknowledged, &QCheckBox::toggled, bar,
                     [callback = context.on_unacknowledged_only](bool checked) {
                       if (callback)
                         callback(checked);
                     });
    layout->addWidget(unacknowledged);
  }

  layout->addWidget(
      new QLabel{QString::fromStdU16String(Translate("Min. severity")), bar});
  auto* severity = new QSpinBox{bar};
  severity->setRange(0, static_cast<int>(context.severity_max));
  severity->setValue(static_cast<int>(context.severity_min));
  // 0 reads as "All" — no minimum-severity filter.
  severity->setSpecialValueText(QString::fromStdU16String(Translate("All")));
  QObject::connect(severity, QOverload<int>::of(&QSpinBox::valueChanged), bar,
                   [callback = context.on_severity_min](int value) {
                     if (callback)
                       callback(static_cast<unsigned>(value));
                   });
  layout->addWidget(severity);

  // Period selector: the fixed quick-pick ranges. Reflects the current range
  // when it matches a preset, otherwise stays unselected.
  layout->addWidget(
      new QLabel{QString::fromStdU16String(Translate("Period")), bar});
  auto* period = new CurrentItemComboBox{bar};
  for (const std::u16string& label : PeriodLabels())
    period->addItem(QString::fromStdU16String(label));
  period->setObjectName(QStringLiteral("eventPeriod"));
  period->setCurrentIndex(EventPeriodPresetIndex(context.time_range));
  period->FitToCurrentItem();
  QObject::connect(
      period, QOverload<int>::of(&QComboBox::activated), bar,
      [callback = context.on_time_range](int index) {
        const auto& ranges = EventPeriodRanges();
        if (index < 0 || static_cast<size_t>(index) >= ranges.size())
          return;
        if (callback)
          callback(ranges[index]);
      });
  layout->addWidget(period);

  // The area scope, a filter like the others, so it sits in their row. It was
  // a 190 px sidebar beside the table until 2026-11-28
  // (docs/client/ux/view-detail-consolidation.md, slice 4).
  if (context.area_filter) {
    layout->addWidget(
        new QLabel{QString::fromStdU16String(Translate("Area")), bar});
    layout->addWidget(context.area_filter);
  }

  layout->addStretch(1);

  // Message search, at the trailing end where a filter field conventionally
  // sits. The clear button is the platform's own.
  auto* search = new QLineEdit{bar};
  search->setObjectName(QStringLiteral("eventSearch"));
  search->setClearButtonEnabled(true);
  // Short, so it is not clipped where the workbench gives the journal little
  // room; the tooltip says what is searched.
  search->setPlaceholderText(QString::fromStdU16String(Translate("Search…")));
  search->setToolTip(QString::fromStdU16String(Translate("Search messages")));
  search->setText(QString::fromStdU16String(context.text_filter));
  // No minimum width of its own: the bar's minimum is every window's that
  // hosts the journal, and a forced one here widened them all.
  auto* search_timer = new QTimer{search};
  search_timer->setSingleShot(true);
  search_timer->setInterval(kEventSearchDelayMs);
  auto apply_search = [search, callback = context.on_text_filter] {
    if (callback)
      callback(search->text().toStdU16String());
  };
  QObject::connect(search_timer, &QTimer::timeout, search, apply_search);
  QObject::connect(search, &QLineEdit::textChanged, search,
                   [search_timer, apply_search](const QString& text) {
                     if (text.isEmpty()) {
                       search_timer->stop();
                       apply_search();
                     } else {
                       search_timer->start();
                     }
                   });
  // Enter applies at once rather than waiting out the delay.
  QObject::connect(search, &QLineEdit::returnPressed, search,
                   [search_timer, apply_search] {
                     search_timer->stop();
                     apply_search();
                   });
  layout->addWidget(search);

  if (context.on_statistics) {
    auto* statistics = new QPushButton{
        QString::fromStdU16String(Translate("Statistics…")), bar};
    statistics->setObjectName(QStringLiteral("eventStatistics"));
    QObject::connect(statistics, &QPushButton::clicked, bar,
                     [callback = context.on_statistics] { callback(); });
    layout->addWidget(statistics);
  }
  return bar;
}
