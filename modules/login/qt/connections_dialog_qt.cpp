#include "modules/login/connections_dialog.h"

#include "aui/dialog_service.h"
#include "aui/qt/dialog_util.h"
#include "aui/translation.h"
#include "base/u16format.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFile>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

#include <exception>
#include <memory>

namespace {

enum Column { kName, kServerUri, kEndpoint, kSecurity, kUser, kColumnCount };

// The security modes in the order the login dialog lists them, with its
// labels.
constexpr scada::SessionSecuritySettings::Mode kModes[] = {
    scada::SessionSecuritySettings::Mode::None,
    scada::SessionSecuritySettings::Mode::Auto,
    scada::SessionSecuritySettings::Mode::SignAndEncrypt};

QString ModeLabel(scada::SessionSecuritySettings::Mode mode) {
  switch (mode) {
    case scada::SessionSecuritySettings::Mode::Auto:
      return QString::fromStdU16String(Translate("Most secure available"));
    case scada::SessionSecuritySettings::Mode::SignAndEncrypt:
      return QString::fromStdU16String(Translate("Sign and encrypt"));
    case scada::SessionSecuritySettings::Mode::None:
      break;
  }
  return QString::fromStdU16String(Translate("No security"));
}

// The list as a table the operator edits in place: one row per server.
class ConnectionsDialog final : public QDialog {
 public:
  ConnectionsDialog(QWidget* parent,
                    const std::vector<ConnectionDefinition>& definitions)
      : QDialog{parent} {
    setWindowTitle(QString::fromStdU16String(Translate("Connections")));

    auto* intro = new QLabel{QString::fromStdU16String(
        Translate("Servers to connect to besides the one you sign in to. "
                  "Each appears as a root in the Nodes pane once it is "
                  "connected."))};
    intro->setWordWrap(true);

    table_ = new QTableWidget{0, kColumnCount};
    table_->setHorizontalHeaderLabels(
        {QString::fromStdU16String(Translate("Name")),
         QString::fromStdU16String(Translate("Server URI")),
         QString::fromStdU16String(Translate("Endpoint")),
         QString::fromStdU16String(Translate("Security")),
         QString::fromStdU16String(Translate("User"))});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    for (const ConnectionDefinition& definition : definitions)
      AddRow(definition);
    table_->resizeColumnsToContents();

    auto* add = new QPushButton{QString::fromStdU16String(Translate("Add"))};
    auto* remove =
        new QPushButton{QString::fromStdU16String(Translate("Remove"))};
    connect(add, &QPushButton::clicked, this, [this] {
      AddRow(ConnectionDefinition{.endpoint = "opc.tcp://"});
      table_->setCurrentCell(table_->rowCount() - 1, kName);
      table_->editItem(table_->item(table_->rowCount() - 1, kName));
    });
    connect(remove, &QPushButton::clicked, this, [this] {
      if (const int row = table_->currentRow(); row >= 0)
        table_->removeRow(row);
    });
    // Decision B: the list is set up once per site and copied to each
    // workstation as a file.
    auto* export_button =
        new QPushButton{QString::fromStdU16String(Translate("Export..."))};
    auto* import_button =
        new QPushButton{QString::fromStdU16String(Translate("Import..."))};
    connect(export_button, &QPushButton::clicked, this,
            &ConnectionsDialog::Export);
    connect(import_button, &QPushButton::clicked, this,
            &ConnectionsDialog::Import);
    auto* row_buttons = new QHBoxLayout;
    row_buttons->addWidget(add);
    row_buttons->addWidget(remove);
    row_buttons->addStretch();
    row_buttons->addWidget(export_button);
    row_buttons->addWidget(import_button);

    problem_ = new QLabel;
    problem_->setWordWrap(true);
    problem_->hide();

    auto* buttons =
        new QDialogButtonBox{QDialogButtonBox::Ok | QDialogButtonBox::Cancel};
    connect(buttons, &QDialogButtonBox::accepted, this, [this] {
      const std::u16string problem =
          ValidateConnectionDefinitions(Definitions());
      if (!problem.empty()) {
        ShowProblem(problem);
        return;
      }
      accept();
    });
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout{this};
    layout->addWidget(intro);
    layout->addWidget(table_);
    layout->addLayout(row_buttons);
    layout->addWidget(problem_);
    layout->addWidget(buttons);
    resize(sizeHint().expandedTo(QSize{fontMetrics().averageCharWidth() * 100,
                                       fontMetrics().height() * 20}));
  }

  // The rows as definitions, trimmed; a row with nothing in it is dropped.
  std::vector<ConnectionDefinition> Definitions() const {
    std::vector<ConnectionDefinition> definitions;
    for (int row = 0; row < table_->rowCount(); ++row) {
      ConnectionDefinition definition{
          .display_name = Text(row, kName).toStdU16String(),
          .server_uri = Text(row, kServerUri).toStdString(),
          .endpoint = Text(row, kEndpoint).toStdString(),
          .user_name = Text(row, kUser).toStdU16String()};
      if (definition.endpoint == "opc.tcp://")
        definition.endpoint.clear();
      if (auto* combo =
              qobject_cast<QComboBox*>(table_->cellWidget(row, kSecurity))) {
        definition.security_mode = kModes[combo->currentIndex()];
      }
      if (definition.display_name.empty() && definition.server_uri.empty() &&
          definition.endpoint.empty() && definition.user_name.empty()) {
        continue;
      }
      if (definition.display_name.empty())
        definition.display_name =
            QString::fromStdString(definition.server_uri).toStdU16String();
      definitions.push_back(std::move(definition));
    }
    return definitions;
  }

 private:
  static QString FileFilter() {
    return QString::fromStdU16String(Translate("Connection lists (*.json)"));
  }

  void ShowProblem(const std::u16string& problem) {
    problem_->setText(QString::fromStdU16String(problem));
    problem_->show();
  }

  // Writes the rows as they stand to a file the operator names.
  void Export() {
    // Only a list OK would save: an incomplete row would not import back.
    const std::vector<ConnectionDefinition> definitions = Definitions();
    if (const std::u16string problem =
            ValidateConnectionDefinitions(definitions);
        !problem.empty()) {
      ShowProblem(problem);
      return;
    }
    const QString path = QFileDialog::getSaveFileName(
        this, QString::fromStdU16String(Translate("Export Connections")),
        QStringLiteral("connections.json"), FileFilter());
    if (path.isEmpty())
      return;
    const std::string text = ConnectionDefinitionsToFileText(definitions);
    QFile file{path};
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate) ||
        file.write(text.data(), static_cast<qint64>(text.size())) !=
            static_cast<qint64>(text.size())) {
      ShowProblem(
          u16format(Translate("Cannot write {}."), path.toStdU16String()));
      return;
    }
    problem_->hide();
  }

  // Replaces the rows with a file's list; nothing is saved until OK.
  void Import() {
    const QString path = QFileDialog::getOpenFileName(
        this, QString::fromStdU16String(Translate("Import Connections")),
        QString{}, FileFilter());
    if (path.isEmpty())
      return;
    QFile file{path};
    std::optional<std::vector<ConnectionDefinition>> definitions;
    if (file.open(QIODevice::ReadOnly)) {
      const QByteArray bytes = file.readAll();
      definitions = ConnectionDefinitionsFromFileText(std::string_view{
          bytes.constData(), static_cast<std::size_t>(bytes.size())});
    }
    if (!definitions) {
      ShowProblem(u16format(Translate("{} is not a list of connections."),
                            path.toStdU16String()));
      return;
    }
    table_->setRowCount(0);
    for (const ConnectionDefinition& definition : *definitions)
      AddRow(definition);
    table_->resizeColumnsToContents();
    problem_->hide();
  }

  void AddRow(const ConnectionDefinition& definition) {
    const int row = table_->rowCount();
    table_->insertRow(row);
    table_->setItem(row, kName,
                    new QTableWidgetItem{
                        QString::fromStdU16String(definition.display_name)});
    table_->setItem(
        row, kServerUri,
        new QTableWidgetItem{QString::fromStdString(definition.server_uri)});
    table_->setItem(
        row, kEndpoint,
        new QTableWidgetItem{QString::fromStdString(definition.endpoint)});
    table_->setItem(
        row, kUser,
        new QTableWidgetItem{QString::fromStdU16String(definition.user_name)});
    auto* security = new QComboBox;
    for (const auto mode : kModes) {
      security->addItem(ModeLabel(mode));
      if (mode == definition.security_mode)
        security->setCurrentIndex(security->count() - 1);
    }
    table_->setCellWidget(row, kSecurity, security);
  }

  QString Text(int row, int column) const {
    const QTableWidgetItem* item = table_->item(row, column);
    return item ? item->text().trimmed() : QString{};
  }

  QTableWidget* table_ = nullptr;
  QLabel* problem_ = nullptr;
};

}  // namespace

Awaitable<std::optional<std::vector<ConnectionDefinition>>>
RunConnectionsDialog(DialogService& dialog_service,
                     std::vector<ConnectionDefinition> definitions) {
  auto dialog = std::make_unique<ConnectionsDialog>(
      dialog_service.GetParentWidget(), definitions);
  // A rejected modal completes by throwing (aui/qt/dialog_util.h).
  try {
    co_return co_await StartMappedModalDialog(
        std::move(dialog), [](ConnectionsDialog& dialog) {
          return std::optional<std::vector<ConnectionDefinition>>{
              dialog.Definitions()};
        });
  } catch (const std::exception&) {
  }
  co_return std::nullopt;
}
