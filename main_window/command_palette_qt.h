#pragma once

#include "main_window/command_match.h"

#include <QDialog>

#include <functional>
#include <vector>

class CommandManager;
class CommandHandler;
class QLineEdit;
class QListWidget;

// A Ctrl-K command palette: type to filter every registered command by title
// and run the selected one. Commands are executed through the supplied
// resolver (the main window's handler resolution), so only enabled commands
// actually run and the palette needs no direct knowledge of command contexts.
class CommandPalette : public QDialog {
  Q_OBJECT

 public:
  // Resolves the handler that would run `command_id`, or nullptr if none. The
  // palette checks IsCommandEnabled and calls ExecuteCommand on it.
  using HandlerResolver = std::function<CommandHandler*(unsigned command_id)>;

  // The list item role holding an entry's detail — its shortcut, or a signal's
  // folder path — which is drawn right-aligned beside the title
  // rather than appended to the item's text.
  static constexpr int kDetailRole = Qt::UserRole + 1;
  // The span of the title the query matched, as a QPoint{start, length}, for
  // the delegate to draw in bold. Absent for an empty query.
  static constexpr int kMatchRole = Qt::UserRole + 2;
  // True on a group heading row («Команды», «Сигналы»): drawn as a caption,
  // never selected or activated.
  static constexpr int kHeadingRole = Qt::UserRole + 3;

  // A non-command entry (e.g. an address-space tag) shown alongside commands
  // and matched the same way; `activate` runs when it is chosen.
  struct ExtraItem {
    std::u16string title;
    std::u16string detail;
    std::function<void()> activate;
  };

  CommandPalette(QWidget* parent,
                 const CommandManager& command_manager,
                 HandlerResolver resolver,
                 std::vector<ExtraItem> extra_items = {});
  ~CommandPalette() override;

  // Seeds the filter (e.g. with the character that opened the palette) and
  // places the caret at the end, so type-to-search from the context bar
  // continues uninterrupted.
  void PresetFilter(const QString& text);

 protected:
  // QObject
  bool eventFilter(QObject* watched, QEvent* event) override;

 private:
  void Refilter();
  void ActivateCurrent();
  void MoveSelection(int delta);
  // Adds a group heading row to the list.
  void AddHeading(const QString& text);

  std::vector<CommandEntry> entries_;
  HandlerResolver resolver_;
  // Non-command entries, indexed by (entry command_id - kExtraItemBase).
  std::vector<ExtraItem> extra_items_;

  QLineEdit* filter_ = nullptr;
  QListWidget* list_ = nullptr;
};
