#include "bulk_create/qt/bulk_create_preview_panel.h"

#include "aui/qt/theme_qt.h"
#include "aui/severity_colors.h"
#include "aui/translation.h"

#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

#include <string_view>
#include <utility>

namespace {

// The preview grid's columns: # / Name / NodeId / IOA / Status. The IOA column
// is hidden for a subject that does not address on a link, so its index is
// named rather than spelled at the two places that need it.
constexpr int kIoaColumn = 3;
constexpr int kColumnCount = 5;

const scada::aui::ThemeTokens& PanelTokens() {
  return scada::aui::ActiveThemeTokens();
}

QString Tr(std::string_view text) {
  return QString::fromStdU16String(Translate(text));
}

QSpinBox* MakeSpin(int min, int max, int value) {
  auto* spin = new QSpinBox;
  spin->setRange(min, max);
  spin->setValue(value);
  return spin;
}

}  // namespace

BulkCreatePreviewPanel::BulkCreatePreviewPanel(QWidget* parent)
    : QWidget{parent} {
  const scada::aui::ThemeTokens& tokens = PanelTokens();
  setObjectName(QStringLiteral("bulkCreatePreviewPanel"));
  setStyleSheet(QStringLiteral("#bulkCreatePreviewPanel{background:%1;}")
                    .arg(tokens.bg_elevated.name()));

  auto* root = new QVBoxLayout{this};
  root->setContentsMargins(14, 14, 14, 14);
  root->setSpacing(10);
  root->addWidget(BuildForm());
  root->addWidget(BuildPreview());

  // The widgets are built showing the address controls, so the initial state
  // has to be reconciled with `subject_` rather than assumed to match it.
  ApplySubject();
  Refresh();
}

BulkCreatePreviewPanel::~BulkCreatePreviewPanel() = default;

QWidget* BulkCreatePreviewPanel::BuildForm() {
  const scada::aui::ThemeTokens& tokens = PanelTokens();
  auto* form_host = new QWidget;
  auto* form = new QFormLayout{form_host};
  form->setContentsMargins(0, 0, 0, 0);
  form->setLabelAlignment(Qt::AlignLeft);

  // Translated: the former default, `TS{n} current`, reached a Russian
  // operator's objects in English (backlog 1076).
  name_template_ = new QLineEdit(Tr("Object {n}"));
  name_template_->setObjectName(QStringLiteral("nameTemplate"));
  // Empty: the Server then assigns free numeric ids, as for an ordinary
  // create. The former default, `ns=2;s=RTU.TS{n}.I`, was a string identifier,
  // which the Server refuses -- so the wizard's own proposal never created
  // anything until the operator cleared it (backlog 960).
  node_id_template_ = new QLineEdit;
  node_id_template_->setPlaceholderText(Tr("Assigned by the Server"));
  node_id_template_->setObjectName(QStringLiteral("nodeIdTemplate"));
  start_index_ = MakeSpin(0, 1000000, 1);
  count_ = MakeSpin(0, 100000, 12);
  count_->setObjectName(QStringLiteral("countSpin"));
  index_step_ = MakeSpin(1, 100000, 1);
  // Up to the property's own bound: the wizard seeds the start from the
  // destination's next free address, which a 3-octet IEC 60870 link puts as
  // high as 16 777 215.
  ioa_start_ = MakeSpin(0, static_cast<int>(kMaxBulkCreateIoa), 4001);
  ioa_step_ = MakeSpin(1, 100000, 1);

  form->addRow(Tr("Name template"), name_template_);
  form->addRow(Tr("NodeId template"), node_id_template_);
  form->addRow(Tr("Start index"), start_index_);
  form->addRow(Tr("Count"), count_);
  form->addRow(Tr("Index step"), index_step_);
  form->addRow(Tr("IOA start"), ioa_start_);
  form->addRow(Tr("IOA step"), ioa_step_);
  // Kept so SetSubject can hide each label with its field. QFormLayout gives a
  // row's label no relationship to the widget once added, so hiding only the
  // spin box would leave "IOA start" captioning the row below it.
  ioa_start_label_ = form->labelForField(ioa_start_);
  ioa_step_label_ = form->labelForField(ioa_step_);

  // Muted field-label colour so the grid reads as the focus.
  form_host->setStyleSheet(
      QStringLiteral("QLabel{color:%1;}").arg(tokens.fg_muted.name()));

  connect(name_template_, &QLineEdit::textChanged, this,
          [this](const QString&) { Refresh(); });
  connect(node_id_template_, &QLineEdit::textChanged, this,
          [this](const QString&) { Refresh(); });
  for (QSpinBox* spin :
       {start_index_, count_, index_step_, ioa_start_, ioa_step_}) {
    connect(spin, &QSpinBox::valueChanged, this, [this](int) { Refresh(); });
  }

  return form_host;
}

QWidget* BulkCreatePreviewPanel::BuildPreview() {
  const scada::aui::ThemeTokens& tokens = PanelTokens();
  auto* host = new QWidget;
  auto* layout = new QVBoxLayout{host};
  layout->setContentsMargins(0, 0, 0, 0);
  layout->setSpacing(6);

  summary_ = new QLabel;
  summary_->setObjectName(QStringLiteral("previewSummary"));
  summary_->setStyleSheet(
      QStringLiteral("color:%1;font-weight:600;").arg(tokens.fg.name()));
  layout->addWidget(summary_);

  preview_ = new QTableWidget;
  preview_->setObjectName(QStringLiteral("previewGrid"));
  // Grid lines from the theme, not the style: the native macOS style answers
  // SH_Table_GridLineColor with NSColor.gridColor resolved in the host's
  // appearance, not the theme's — black under a Light theme on a Dark Mac.
  preview_->setStyleSheet(QStringLiteral("QTableWidget{gridline-color:%1;}")
                              .arg(tokens.border.name(QColor::HexArgb)));
  preview_->setColumnCount(kColumnCount);
  preview_->setHorizontalHeaderLabels(
      {QStringLiteral("#"), Tr("Name"), Tr("NodeId"), Tr("IOA"), Tr("Status")});
  preview_->verticalHeader()->setVisible(false);
  preview_->setEditTriggers(QAbstractItemView::NoEditTriggers);
  preview_->setSelectionMode(QAbstractItemView::NoSelection);
  preview_->horizontalHeader()->setStretchLastSection(true);
  preview_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
  preview_->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
  layout->addWidget(preview_);

  return host;
}

BulkCreateParams BulkCreatePreviewPanel::CurrentParams() const {
  BulkCreateParams params;
  params.name_template = name_template_->text().toStdU16String();
  params.node_id_template = node_id_template_->text().toStdU16String();
  params.start_index = start_index_->value();
  params.count = count_->value();
  params.index_step = index_step_->value();
  params.subject = subject_;
  params.ioa_start = ioa_start_->value();
  params.ioa_step = ioa_step_->value();
  return params;
}

void BulkCreatePreviewPanel::ApplySubject() {
  // Only the transmission branch addresses its rows on a link, so only it
  // shows the address controls and the IOA column. The controls keep their
  // values while hidden -- switching subject twice must not silently reset the
  // operator's addressing -- and ExpandBulkCreate ignores them for the other
  // subject anyway, so a stale value cannot reach a data item.
  const bool uses_ioa = BulkCreateSubjectUsesIoa(subject_);
  for (QWidget* widget :
       {static_cast<QWidget*>(ioa_start_), static_cast<QWidget*>(ioa_step_),
        ioa_start_label_, ioa_step_label_}) {
    if (widget)
      widget->setVisible(uses_ioa);
  }
  if (preview_)
    preview_->setColumnHidden(kIoaColumn, !uses_ioa);
}

void BulkCreatePreviewPanel::SetSubject(BulkCreateSubject subject) {
  if (subject_ == subject)
    return;
  subject_ = subject;
  ApplySubject();
  Refresh();
}

void BulkCreatePreviewPanel::SetExistingNodeIds(
    std::set<std::u16string> existing) {
  existing_node_ids_ = std::move(existing);
  Refresh();
}

void BulkCreatePreviewPanel::SetExistingAddresses(std::set<int> existing) {
  existing_addresses_ = std::move(existing);
  Refresh();
}

void BulkCreatePreviewPanel::SetIoaStart(int ioa_start) {
  ioa_start_->setValue(ioa_start);
}

void BulkCreatePreviewPanel::SetParams(const BulkCreateParams& params) {
  name_template_->setText(QString::fromStdU16String(params.name_template));
  node_id_template_->setText(
      QString::fromStdU16String(params.node_id_template));
  start_index_->setValue(params.start_index);
  count_->setValue(params.count);
  index_step_->setValue(params.index_step);
  ioa_start_->setValue(params.ioa_start);
  ioa_step_->setValue(params.ioa_step);
  subject_ = params.subject;
  ApplySubject();
  Refresh();
}

void BulkCreatePreviewPanel::Refresh() {
  if (!preview_ || !summary_)
    return;

  const scada::aui::ThemeTokens& tokens = PanelTokens();
  rows_ = ExpandBulkCreate(CurrentParams(), existing_node_ids_);
  MarkDuplicateAddresses(rows_, existing_addresses_);

  preview_->setRowCount(static_cast<int>(rows_.size()));
  for (int i = 0; i < static_cast<int>(rows_.size()); ++i) {
    const BulkCreatePreviewRow& row = rows_[i];
    auto set_cell = [&](int column, const QString& text) {
      preview_->setItem(i, column, new QTableWidgetItem(text));
    };
    set_cell(0, QString::number(row.number));
    set_cell(1, QString::fromStdU16String(row.name));
    set_cell(2, QString::fromStdU16String(row.node_id));
    set_cell(3, QString::number(row.ioa));

    auto* status =
        new QTableWidgetItem(row.ioa_out_of_range ? Tr("address out of range")
                             : row.conflict       ? Tr("exists")
                             : row.duplicate_address ? Tr("duplicate address")
                                                     : Tr("new"));
    if (row.conflict || row.ioa_out_of_range || row.duplicate_address)
      status->setForeground(tokens.bad);
    else
      status->setForeground(tokens.good);
    preview_->setItem(i, 4, status);
  }

  const BulkCreateSummary summary = SummarizeBulkCreate(rows_);
  // e.g. «Новые: 23 · Конфликты: 1». Label first, count second: a count
  // before a Russian adjective needs three plural forms, and «5 новый» shipped
  // with the singular (UX audit 2026-11-25, item 4.9).
  QString text =
      QStringLiteral("%1 %2").arg(Tr("New items:")).arg(summary.new_count);
  if (summary.conflict_count > 0) {
    text += QStringLiteral(" · %1 %2")
                .arg(Tr("Conflicts:"))
                .arg(summary.conflict_count);
  }
  if (summary.duplicate_address_count > 0) {
    text += QStringLiteral(" · %1 %2")
                .arg(Tr("Duplicate addresses:"))
                .arg(summary.duplicate_address_count);
  }
  if (summary.out_of_range_count > 0) {
    text += QStringLiteral(" · %1 %2")
                .arg(Tr("Out of range:"))
                .arg(summary.out_of_range_count);
  }
  summary_->setText(text);
}

BulkCreatePreviewPanel* MakeBulkCreatePreviewPanel() {
  return new BulkCreatePreviewPanel;
}
