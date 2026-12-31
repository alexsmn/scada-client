#include "graph/graph_setup_dialog.h"

#include "aui/dialog_service.h"
#include "aui/qt/dialog_util.h"
#include "aui/translation.h"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QIcon>
#include <QPixmap>
#include <QSpinBox>
#include <QString>
#include <QVBoxLayout>

#include <memory>
#include <utility>

namespace {

QString ToQString(std::u16string_view text) {
  return QString::fromUtf16(text.data(), text.size());
}

QIcon MakeColorIcon(const QColor& color) {
  QPixmap pixmap{16, 16};
  pixmap.fill(color);
  return QIcon{pixmap};
}

class GraphSetupDialogQt final : public QDialog {
 public:
  GraphSetupDialogQt(const GraphSetupDialog& setup, QWidget* parent)
      : QDialog{parent} {
    setWindowTitle(ToQString(Translate("Graph Setup")));

    color_combo_ = new QComboBox{this};
    for (int i = 0; i < static_cast<int>(scada::aui::GetColorCount()); ++i) {
      color_combo_->addItem(MakeColorIcon(scada::aui::GetColor(i).qcolor()),
                            ToQString(scada::aui::GetColorName(i)), i);
    }
    int color_index = scada::aui::FindColor(setup.color);
    color_combo_->setCurrentIndex(color_index >= 0 ? color_index : 0);

    line_weight_spin_ = new QSpinBox{this};
    line_weight_spin_->setRange(1, 10);
    line_weight_spin_->setValue(setup.line_weight_);

    auto* form_layout = new QFormLayout;
    form_layout->addRow(ToQString(Translate("Color:")), color_combo_);
    form_layout->addRow(ToQString(Translate("Line weight:")), line_weight_spin_);

    auto* button_box = new QDialogButtonBox{
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this};
    connect(button_box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(button_box, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto* layout = new QVBoxLayout{this};
    layout->addLayout(form_layout);
    layout->addWidget(button_box);
  }

  // What the fields hold now.
  GraphSetupDialog setup() const {
    return {.color = scada::aui::GetColor(color_combo_->currentData().toInt()),
            .line_weight_ = line_weight_spin_->value()};
  }

 private:
  QComboBox* color_combo_ = nullptr;
  QSpinBox* line_weight_spin_ = nullptr;
};

}  // namespace

Awaitable<std::optional<GraphSetupDialog>> RunGraphSetupDialog(
    DialogService& dialog_service,
    GraphSetupDialog setup) {
  auto dialog = std::make_unique<GraphSetupDialogQt>(
      setup, dialog_service.GetParentWidget());
  co_return co_await StartFinishedModalDialog(
      std::move(dialog),
      [](GraphSetupDialogQt& dialog,
         int result) -> std::optional<GraphSetupDialog> {
        if (result != QDialog::Accepted)
          return std::nullopt;
        return dialog.setup();
      });
}
