#include "main_window/command_palette_qt.h"

#include "aui/test/app_environment.h"
#include "controller/command_handler.h"
#include "controller/command_manager.h"

#include <QApplication>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>

#include <gtest/gtest.h>

#include <map>
#include <vector>

namespace {

// Records which commands were executed and lets a test mark some disabled, so
// the palette's enabled-gating and dispatch can be observed.
class RecordingHandler : public CommandHandler {
 public:
  bool IsCommandEnabled(unsigned command_id) const override {
    auto it = enabled_.find(command_id);
    return it == enabled_.end() ? true : it->second;
  }
  void ExecuteCommand(unsigned command_id) override {
    executed_.push_back(command_id);
  }

  std::map<unsigned, bool> enabled_;
  std::vector<unsigned> executed_;
};

// Registers a command with the given id/title (empty title allowed, to check
// the palette skips it).
void AddCommand(CommandManager& manager, unsigned id, std::u16string title) {
  manager.RegisterCommand(
      CommandDescriptor{.command_id = id, .title = std::move(title)});
}

// The palette's list, found by the object name it sets on construction.
QListWidget* ListOf(CommandPalette& palette) {
  return palette.findChild<QListWidget*>("commandPaletteList");
}

QLineEdit* FilterOf(CommandPalette& palette) {
  return palette.findChild<QLineEdit*>("commandPaletteFilter");
}

std::vector<std::u16string> VisibleTitles(CommandPalette& palette) {
  QListWidget* list = ListOf(palette);
  std::vector<std::u16string> titles;
  for (int row = 0; row < list->count(); ++row)
    titles.push_back(list->item(row)->text().toStdU16String());
  return titles;
}

// Sends a key press to the filter field so the palette's installed event
// filter runs (navigation / activation), matching real keyboard input.
void PressKey(CommandPalette& palette, int key) {
  QKeyEvent event{QEvent::KeyPress, key, Qt::NoModifier};
  QApplication::sendEvent(FilterOf(palette), &event);
}

CommandPalette::HandlerResolver ResolverFor(CommandHandler& handler) {
  return [&handler](unsigned) -> CommandHandler* { return &handler; };
}

class CommandPaletteTest : public ::testing::Test {
 protected:
  // Per-test QApplication (Qt requires one before any QWidget), destroyed
  // with the fixture. Never keep a static QApplication in a test binary: it
  // is destroyed during atexit teardown, where ~QGuiApplication crashes on
  // macOS after other Qt statics are already gone.
  AppEnvironment app_env_;
};

TEST_F(CommandPaletteTest, ListsCommandsSkippingEmptyTitles) {
  CommandManager manager;
  AddCommand(manager, 1, u"Open Display");
  AddCommand(manager, 2, u"");  // no title -> not offered
  AddCommand(manager, 3, u"Write Value");

  RecordingHandler handler;
  CommandPalette palette{nullptr, manager, ResolverFor(handler)};

  EXPECT_EQ(VisibleTitles(palette),
            (std::vector<std::u16string>{u"Open Display", u"Write Value"}));
}

TEST_F(CommandPaletteTest, TypingFiltersTheList) {
  CommandManager manager;
  AddCommand(manager, 1, u"Open Display");
  AddCommand(manager, 2, u"Write Value");
  AddCommand(manager, 3, u"Acknowledge Alarm");

  RecordingHandler handler;
  CommandPalette palette{nullptr, manager, ResolverFor(handler)};

  FilterOf(palette)->setText(QStringLiteral("val"));

  EXPECT_EQ(VisibleTitles(palette),
            (std::vector<std::u16string>{u"Write Value"}));
}

TEST_F(CommandPaletteTest, PresetFilterSeedsAndNarrowsTheQuery) {
  CommandManager manager;
  AddCommand(manager, 1, u"Open Display");
  AddCommand(manager, 2, u"Write Value");
  AddCommand(manager, 3, u"Acknowledge Alarm");

  RecordingHandler handler;
  CommandPalette palette{nullptr, manager, ResolverFor(handler)};
  palette.PresetFilter(QStringLiteral("val"));

  EXPECT_EQ(VisibleTitles(palette),
            (std::vector<std::u16string>{u"Write Value"}));
}

TEST_F(CommandPaletteTest, ExtraItemsAreMatchedAndActivated) {
  CommandManager manager;
  AddCommand(manager, 1, u"Open Display");

  RecordingHandler handler;
  bool tag_activated = false;
  std::vector<CommandPalette::ExtraItem> extras;
  extras.push_back({u"Pump Pressure", u"", [&] { tag_activated = true; }});

  CommandPalette palette{nullptr, manager, ResolverFor(handler),
                         std::move(extras)};

  FilterOf(palette)->setText(QStringLiteral("pump"));
  EXPECT_EQ(VisibleTitles(palette),
            (std::vector<std::u16string>{u"Pump Pressure"}));

  PressKey(palette, Qt::Key_Return);
  EXPECT_TRUE(tag_activated);
  EXPECT_TRUE(handler.executed_.empty());  // a tag is not a command
}

// An entry's detail is its own item role, drawn right-aligned by the list's
// delegate. It used to follow the title after a '\t' in the item text, which
// the list draws as a jump to the next tab stop: details sat ragged, and a
// title ending near a stop ran into its detail («Реактивная мощностьтег»).
TEST_F(CommandPaletteTest, DetailIsARoleNotPartOfTheTitle) {
  CommandManager manager;
  AddCommand(manager, 1, u"Open Display");

  RecordingHandler handler;
  std::vector<CommandPalette::ExtraItem> extras;
  extras.push_back({u"Pump Pressure", u"tag", [] {}});
  CommandPalette palette{nullptr, manager, ResolverFor(handler),
                         std::move(extras)};

  FilterOf(palette)->setText(QStringLiteral("pump"));
  QListWidget* list = ListOf(palette);
  ASSERT_EQ(list->count(), 1);
  EXPECT_EQ(list->item(0)->text(), QStringLiteral("Pump Pressure"));
  EXPECT_EQ(list->item(0)->data(CommandPalette::kDetailRole).toString(),
            QStringLiteral("tag"));

  FilterOf(palette)->setText(QStringLiteral("open"));
  ASSERT_EQ(list->count(), 1);
  EXPECT_FALSE(list->item(0)->data(CommandPalette::kDetailRole).isValid());
}

// Commands and signals were one ranked list, told apart by nothing but a
// faint detail (UX audit 2026-11-25, item 5.6). Each kind now sits under its
// own heading, which is never the selected row.
TEST_F(CommandPaletteTest, CommandsAndSignalsAreGroupedUnderHeadings) {
  CommandManager manager;
  AddCommand(manager, 1, u"Pump Start");

  RecordingHandler handler;
  std::vector<CommandPalette::ExtraItem> extras;
  extras.push_back({u"Pump Pressure", u"Station / Pumps", [] {}});
  CommandPalette palette{nullptr, manager, ResolverFor(handler),
                         std::move(extras)};

  FilterOf(palette)->setText(QStringLiteral("pump"));
  QListWidget* list = ListOf(palette);
  ASSERT_EQ(list->count(), 4);
  EXPECT_TRUE(list->item(0)->data(CommandPalette::kHeadingRole).toBool());
  EXPECT_EQ(list->item(1)->text(), QStringLiteral("Pump Start"));
  EXPECT_TRUE(list->item(2)->data(CommandPalette::kHeadingRole).toBool());
  EXPECT_EQ(list->item(3)->text(), QStringLiteral("Pump Pressure"));
  EXPECT_EQ(list->item(3)->data(CommandPalette::kDetailRole).toString(),
            QStringLiteral("Station / Pumps"));

  // The first entry, not the heading above it, is current; moving down steps
  // over the signals' heading.
  EXPECT_EQ(list->currentRow(), 1);
  PressKey(palette, Qt::Key_Down);
  EXPECT_EQ(list->currentRow(), 3);
  PressKey(palette, Qt::Key_Up);
  EXPECT_EQ(list->currentRow(), 1);
}

// The typed text is marked in each title, case-blind, for the delegate to draw
// in bold.
TEST_F(CommandPaletteTest, TheMatchedSpanIsMarked) {
  CommandManager manager;
  AddCommand(manager, 1, u"Write Value");

  RecordingHandler handler;
  CommandPalette palette{nullptr, manager, ResolverFor(handler)};
  FilterOf(palette)->setText(QStringLiteral("VAL"));

  QListWidget* list = ListOf(palette);
  ASSERT_EQ(list->count(), 1);
  EXPECT_EQ(list->item(0)->data(CommandPalette::kMatchRole).toPoint(),
            QPoint(6, 3));
}

TEST_F(CommandPaletteTest, EnterRunsTheSelectedCommand) {
  CommandManager manager;
  AddCommand(manager, 1, u"Open Display");
  AddCommand(manager, 2, u"Write Value");

  RecordingHandler handler;
  CommandPalette palette{nullptr, manager, ResolverFor(handler)};

  // Filter down to the single command, then activate it.
  FilterOf(palette)->setText(QStringLiteral("write"));
  PressKey(palette, Qt::Key_Return);

  EXPECT_EQ(handler.executed_, (std::vector<unsigned>{2}));
}

TEST_F(CommandPaletteTest, DisabledCommandIsNotExecuted) {
  CommandManager manager;
  AddCommand(manager, 1, u"Write Value");

  RecordingHandler handler;
  handler.enabled_[1] = false;
  CommandPalette palette{nullptr, manager, ResolverFor(handler)};

  PressKey(palette, Qt::Key_Return);

  EXPECT_TRUE(handler.executed_.empty());
}

TEST_F(CommandPaletteTest, ArrowKeysMoveSelectionBeforeActivating) {
  CommandManager manager;
  AddCommand(manager, 1, u"Alpha");
  AddCommand(manager, 2, u"Beta");
  AddCommand(manager, 3, u"Gamma");

  RecordingHandler handler;
  CommandPalette palette{nullptr, manager, ResolverFor(handler)};

  // Row 0 (Alpha) is selected initially; move down twice to Gamma (id 3).
  PressKey(palette, Qt::Key_Down);
  PressKey(palette, Qt::Key_Down);
  PressKey(palette, Qt::Key_Return);

  EXPECT_EQ(handler.executed_, (std::vector<unsigned>{3}));
}

}  // namespace
