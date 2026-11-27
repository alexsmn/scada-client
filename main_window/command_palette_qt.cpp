#include "main_window/command_palette_qt.h"

#include "aui/qt/key_codes.h"
#include "aui/text_fold.h"
#include "aui/translation.h"
#include "controller/command_handler.h"
#include "controller/command_manager.h"

#include <QApplication>
#include <QKeyEvent>
#include <QKeySequence>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

namespace {

// Entry ids at or above this are extra (non-command) items; the offset from the
// base is the index into extra_items_. Real command ids are small resource ids,
// so this leaves no overlap.
constexpr unsigned kExtraItemBase = 1u << 30;

// Right-aligned shortcut hint for a command, or empty if it has none. Mirrors
// the toolbar/menu key-sequence construction (key code + modifier bitmask).
std::u16string ShortcutText(const CommandDescriptor& descriptor) {
  if (!descriptor.shortcut)
    return {};
  return scada::aui::ToQKeySequence(descriptor.shortcut->modifiers(),
                                    descriptor.shortcut->key_code())
      .toString(QKeySequence::NativeText)
      .toStdU16String();
}

// Draws an entry's title on the left — the part the query matched in bold —
// and its detail (shortcut, or a signal's folder path) in the secondary text
// colour against the right edge. A group heading is drawn as a small muted
// caption. The detail used to be appended to the label after a '\t', which
// QListWidget draws as a jump to the next tab stop rather than as right
// alignment: details landed at whichever stop followed the title, ragged from
// row to row, and a title ending near a stop ran straight into its detail
// («…мощностьтег»).
class CommandEntryDelegate : public QStyledItemDelegate {
 public:
  using QStyledItemDelegate::QStyledItemDelegate;

  // QAbstractItemDelegate
  void paint(QPainter* painter,
             const QStyleOptionViewItem& option,
             const QModelIndex& index) const override {
    QStyleOptionViewItem opt{option};
    initStyleOption(&opt, index);
    const QStyle* style =
        opt.widget ? opt.widget->style() : QApplication::style();
    // The inset QCommonStyle gives an item's text inside its text rect.
    const int margin =
        style->pixelMetric(QStyle::PM_FocusFrameHMargin, nullptr, opt.widget) +
        1;
    const QPalette::ColorGroup group = opt.state & QStyle::State_Enabled
                                           ? QPalette::Normal
                                           : QPalette::Disabled;

    if (index.data(CommandPalette::kHeadingRole).toBool()) {
      QFont font = opt.font;
      font.setPointSizeF(font.pointSizeF() * 0.85);
      font.setWeight(QFont::DemiBold);
      painter->save();
      painter->setFont(font);
      painter->setPen(
          opt.palette.color(QPalette::Normal, QPalette::PlaceholderText));
      painter->drawText(opt.rect.adjusted(margin + 2, 0, -margin, 0),
                        Qt::AlignLeft | Qt::AlignBottom, opt.text);
      painter->restore();
      return;
    }

    const QString detail = index.data(CommandPalette::kDetailRole).toString();
    const int gap = opt.fontMetrics.horizontalAdvance(QLatin1Char(' ')) * 2;
    const int detail_width =
        detail.isEmpty() ? 0 : opt.fontMetrics.horizontalAdvance(detail) + gap;

    // The row background and selection, without text.
    QStyleOptionViewItem background_opt{opt};
    background_opt.text = QString{};
    style->drawControl(QStyle::CE_ItemViewItem, &background_opt, painter,
                       opt.widget);

    // The title gets what the detail leaves, so a long one is elided rather
    // than drawn under the detail.
    const QRect text_rect =
        style->subElementRect(QStyle::SE_ItemViewItemText, &opt, opt.widget)
            .adjusted(margin, 0, -margin, 0);
    QRect title_rect = text_rect;
    title_rect.setRight(text_rect.right() - detail_width);

    const bool selected = opt.state & QStyle::State_Selected;
    painter->save();
    painter->setPen(opt.palette.color(
        group, selected ? QPalette::HighlightedText : QPalette::Text));
    DrawTitle(*painter, title_rect, opt.font, opt.text,
              index.data(CommandPalette::kMatchRole));
    if (!detail.isEmpty()) {
      painter->setFont(opt.font);
      painter->setPen(
          opt.palette.color(group, selected ? QPalette::HighlightedText
                                            : QPalette::PlaceholderText));
      painter->drawText(text_rect, Qt::AlignRight | Qt::AlignVCenter, detail);
    }
    painter->restore();
  }

 private:
  // Draws `title` in `rect`, the matched span in bold. A title too long for
  // its rect is elided and drawn plain: an elided match would mark a span that
  // is no longer where it was.
  static void DrawTitle(QPainter& painter,
                        const QRect& rect,
                        const QFont& font,
                        const QString& title,
                        const QVariant& match) {
    QFont bold = font;
    bold.setWeight(QFont::Bold);
    const QFontMetrics metrics{font};
    const QFontMetrics bold_metrics{bold};
    const QPoint span = match.toPoint();
    const bool has_match =
        match.isValid() && span.y() > 0 && span.x() + span.y() <= title.size();
    const QString before = has_match ? title.left(span.x()) : title;
    const QString matched =
        has_match ? title.mid(span.x(), span.y()) : QString{};
    const QString after =
        has_match ? title.mid(span.x() + span.y()) : QString{};
    const int width = metrics.horizontalAdvance(before) +
                      bold_metrics.horizontalAdvance(matched) +
                      metrics.horizontalAdvance(after);
    painter.setFont(font);
    if (!has_match || width > rect.width()) {
      painter.drawText(rect, Qt::AlignLeft | Qt::AlignVCenter,
                       metrics.elidedText(title, Qt::ElideRight, rect.width()));
      return;
    }
    QRect part = rect;
    painter.drawText(part, Qt::AlignLeft | Qt::AlignVCenter, before);
    part.setLeft(part.left() + metrics.horizontalAdvance(before));
    painter.setFont(bold);
    painter.drawText(part, Qt::AlignLeft | Qt::AlignVCenter, matched);
    part.setLeft(part.left() + bold_metrics.horizontalAdvance(matched));
    painter.setFont(font);
    painter.drawText(part, Qt::AlignLeft | Qt::AlignVCenter, after);
  }
};

}  // namespace

CommandPalette::CommandPalette(QWidget* parent,
                               const CommandManager& command_manager,
                               HandlerResolver resolver,
                               std::vector<ExtraItem> extra_items)
    : QDialog{parent},
      resolver_{std::move(resolver)},
      extra_items_{std::move(extra_items)} {
  setWindowFlags(Qt::Dialog | Qt::FramelessWindowHint);
  setObjectName("commandPalette");
  setModal(true);

  for (const CommandDescriptor* descriptor : command_manager.commands()) {
    std::u16string title = descriptor->GetTitle();
    if (title.empty())
      continue;
    entries_.push_back(
        {descriptor->command_id, std::move(title), ShortcutText(*descriptor)});
  }

  // Non-command entries are matched by title alongside commands; their entry
  // ids are offset past any real command id so activation can tell them apart.
  for (size_t i = 0; i < extra_items_.size(); ++i) {
    if (extra_items_[i].title.empty())
      continue;
    entries_.push_back({static_cast<unsigned>(kExtraItemBase + i),
                        extra_items_[i].title, extra_items_[i].detail});
  }

  filter_ = new QLineEdit{this};
  filter_->setObjectName("commandPaletteFilter");
  filter_->setPlaceholderText(
      QString::fromStdU16String(Translate("Type a command…")));
  filter_->setClearButtonEnabled(true);
  filter_->installEventFilter(this);

  list_ = new QListWidget{this};
  list_->setObjectName("commandPaletteList");
  list_->setUniformItemSizes(true);
  list_->setFocusPolicy(Qt::NoFocus);
  list_->setItemDelegate(new CommandEntryDelegate{list_});

  auto* layout = new QVBoxLayout{this};
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(0);
  layout->addWidget(filter_);
  layout->addWidget(list_);

  connect(filter_, &QLineEdit::textChanged, this, [this] { Refilter(); });
  connect(list_, &QListWidget::itemActivated, this,
          [this](QListWidgetItem*) { ActivateCurrent(); });
  connect(list_, &QListWidget::itemClicked, this,
          [this](QListWidgetItem*) { ActivateCurrent(); });

  resize(560, 380);
  Refilter();
  filter_->setFocus();
}

CommandPalette::~CommandPalette() = default;

void CommandPalette::PresetFilter(const QString& text) {
  filter_->setText(text);
  filter_->setCursorPosition(static_cast<int>(text.length()));
}

void CommandPalette::Refilter() {
  const std::u16string query = filter_->text().toStdU16String();
  const std::u16string folded_query = FoldForSearch(query);
  std::vector<CommandEntry> matches = RankCommandMatches(entries_, query);
  // Commands first, then signals, each under its heading when both kinds
  // matched (one kind alone needs no telling apart): one ranked list
  // mixed «Таблица», «Вставить» and a signal «Частота» with nothing but a
  // faint detail to tell a command from a signal (UX audit 2026-11-25, 5.6).
  // The partition is stable, so each group keeps its ranking.
  const auto first_signal = std::stable_partition(
      matches.begin(), matches.end(), [](const CommandEntry& entry) {
        return entry.command_id < kExtraItemBase;
      });
  const bool has_commands = first_signal != matches.begin();
  const bool has_signals = first_signal != matches.end();

  list_->clear();
  for (auto it = matches.begin(); it != matches.end(); ++it) {
    if (it == matches.begin() && has_commands && has_signals)
      AddHeading(QString::fromStdU16String(Translate("Commands")));
    if (it == first_signal && has_commands && has_signals)
      AddHeading(QString::fromStdU16String(Translate("Signals")));
    const CommandEntry& entry = *it;
    auto* item =
        new QListWidgetItem{QString::fromStdU16String(entry.title), list_};
    item->setData(Qt::UserRole, entry.command_id);
    if (!entry.detail.empty())
      item->setData(kDetailRole, QString::fromStdU16String(entry.detail));
    if (!folded_query.empty()) {
      const size_t at = FoldForSearch(entry.title).find(folded_query);
      if (at != std::u16string::npos) {
        item->setData(kMatchRole,
                      QPoint{static_cast<int>(at),
                             static_cast<int>(folded_query.size())});
      }
    }
  }
  MoveSelection(0);
}

void CommandPalette::AddHeading(const QString& text) {
  auto* heading = new QListWidgetItem{text, list_};
  heading->setData(kHeadingRole, true);
  heading->setFlags(Qt::NoItemFlags);
}

void CommandPalette::MoveSelection(int delta) {
  const int count = list_->count();
  if (count == 0)
    return;
  const auto is_entry = [this](int row) {
    return !list_->item(row)->data(kHeadingRole).toBool();
  };
  int row = std::clamp(std::max(list_->currentRow(), 0) + delta, 0, count - 1);
  // Step over headings in the direction of travel, then back if that ran off
  // the end — a heading is never the current row.
  const int step = delta < 0 ? -1 : 1;
  while (row >= 0 && row < count && !is_entry(row))
    row += step;
  if (row < 0 || row >= count) {
    row = std::clamp(row, 0, count - 1);
    while (row >= 0 && row < count && !is_entry(row))
      row -= step;
  }
  if (row >= 0 && row < count)
    list_->setCurrentRow(row);
}

void CommandPalette::ActivateCurrent() {
  QListWidgetItem* item = list_->currentItem();
  if (!item || item->data(kHeadingRole).toBool())
    return;
  const unsigned command_id = item->data(Qt::UserRole).toUInt();

  // Close before running: the action may open its own dialog/view, which should
  // be parented to the main window rather than sit behind the modal palette.
  close();

  if (command_id >= kExtraItemBase) {
    const size_t index = command_id - kExtraItemBase;
    if (index < extra_items_.size() && extra_items_[index].activate)
      extra_items_[index].activate();
    return;
  }

  if (resolver_) {
    if (CommandHandler* handler = resolver_(command_id);
        handler && handler->IsCommandEnabled(command_id)) {
      handler->ExecuteCommand(command_id);
    }
  }
}

bool CommandPalette::eventFilter(QObject* watched, QEvent* event) {
  if (watched == filter_ && event->type() == QEvent::KeyPress) {
    auto* key_event = static_cast<QKeyEvent*>(event);
    switch (key_event->key()) {
      case Qt::Key_Down:
        MoveSelection(1);
        return true;
      case Qt::Key_Up:
        MoveSelection(-1);
        return true;
      case Qt::Key_PageDown:
        MoveSelection(list_->count());
        return true;
      case Qt::Key_PageUp:
        MoveSelection(-list_->count());
        return true;
      case Qt::Key_Return:
      case Qt::Key_Enter:
        ActivateCurrent();
        return true;
      default:
        break;
    }
  }
  return QDialog::eventFilter(watched, event);
}
