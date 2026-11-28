#include "aui/prompt_dialog.h"

#include "aui/dialog_service.h"
#include "aui/qt/dialog_util.h"

#include <QInputDialog>
#include <QLineEdit>

#include <exception>
#include <optional>

Awaitable<std::u16string> RunPromptDialog(DialogService& dialog_service,
                                          const std::u16string& prompt,
                                          const std::u16string& title,
                                          const std::u16string& initial_value) {
  auto dialog =
      std::make_unique<QInputDialog>(dialog_service.GetParentWidget());
  dialog->setWindowTitle(QString::fromStdU16String(title));
  dialog->setLabelText(QString::fromStdU16String(prompt));
  dialog->setTextValue(QString::fromStdU16String(initial_value));
  return StartMappedModalDialog(std::move(dialog), [](QInputDialog& dialog) {
    return dialog.textValue().toStdU16String();
  });
}

Awaitable<std::optional<std::u16string>> RunPasswordDialog(
    DialogService& dialog_service,
    std::u16string prompt,
    std::u16string title) {
  auto dialog =
      std::make_unique<QInputDialog>(dialog_service.GetParentWidget());
  dialog->setWindowTitle(QString::fromStdU16String(title));
  dialog->setLabelText(QString::fromStdU16String(prompt));
  dialog->setTextEchoMode(QLineEdit::Password);
  // A rejected modal completes by throwing (aui/qt/dialog_util.h).
  try {
    co_return co_await StartMappedModalDialog(
        std::move(dialog), [](QInputDialog& dialog) {
          return std::optional<std::u16string>{
              dialog.textValue().toStdU16String()};
        });
  } catch (const std::exception&) {
  }
  co_return std::nullopt;
}
