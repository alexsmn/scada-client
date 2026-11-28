#include "parameter_form/qt/device_parameter_form.h"

#include "aui/dialog_service.h"
#include "aui/models/property_model.h"
#include "aui/qt/header_width.h"
#include "aui/qt/theme_qt.h"
#include "aui/severity_colors.h"
#include "aui/translation.h"
#include "base/u16format.h"

#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QFontMetricsF>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStringList>
#include <QStyle>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string_view>
#include <utility>

namespace {

using scada::aui::PropertyGroup;

// The design tokens for the active theme. The form is only built under a
// token theme (the factory gates on it), so the legacy fallback is harmless.
const scada::aui::ThemeTokens& FormTokens() {
  return scada::aui::ActiveThemeTokens();
}

QString Tr(std::string_view text) {
  return QString::fromStdU16String(Translate(text));
}

bool IsSection(PropertyGroup& group, int index) {
  return group.GetSubgroup(index) != nullptr;
}

// The form's title: asks for its whole text but gives way to the subtabs,
// eliding to the width it is granted. A plain QLabel's minimum is its whole
// text, so an object's name («Ретрансляция КП-02 MODBUS» rather than the id it
// once showed) widened the whole form (UX audit 2026-11-25, item 4.5).
class ElidedTitleLabel : public QLabel {
 public:
  void SetFullText(QString text) {
    full_text_ = std::move(text);
    updateGeometry();
    Elide();
  }

  QSize sizeHint() const override {
    // Fractional advance, rounded up, plus a pixel: elidedText measures in
    // fractions and elides a string granted exactly its integer advance.
    const int text_width =
        static_cast<int>(
            std::ceil(QFontMetricsF{font()}.horizontalAdvance(full_text_))) +
        1;
    return {text_width + contentsMargins().left() + contentsMargins().right(),
            QLabel::sizeHint().height()};
  }

  QSize minimumSizeHint() const override {
    return {fontMetrics().averageCharWidth() * 4,
            QLabel::minimumSizeHint().height()};
  }

 protected:
  void resizeEvent(QResizeEvent* event) override {
    QLabel::resizeEvent(event);
    Elide();
  }

 private:
  void Elide() {
    setText(fontMetrics().elidedText(full_text_, Qt::ElideRight,
                                     contentsRect().width()));
  }

  QString full_text_;
};

}  // namespace

DeviceParameterForm::DeviceParameterForm(scada::aui::PropertyModel& model,
                                         QString title,
                                         QWidget* parent)
    : QWidget{parent}, model_{model}, title_{std::move(title)} {
  const scada::aui::ThemeTokens& tokens = FormTokens();
  setObjectName(QStringLiteral("deviceParameterForm"));
  setStyleSheet(QStringLiteral("#deviceParameterForm{background:%1;}")
                    .arg(tokens.bg.name()));

  auto* root = new QVBoxLayout{this};
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  // Form bar: title + dirty dot + subtabs + Revert / Apply.
  auto* bar = new QWidget;
  bar->setObjectName(QStringLiteral("parameterFormBar"));
  bar->setStyleSheet(
      QStringLiteral("#parameterFormBar{background:%1;border-bottom:1px solid "
                     "%2;}")
          .arg(tokens.bg_elevated.name(), tokens.border.name()));
  auto* bar_layout = new QHBoxLayout{bar};
  bar_layout->setContentsMargins(14, 6, 14, 6);
  bar_layout->setSpacing(8);

  auto* title_label = new ElidedTitleLabel;
  title_label_ = title_label;
  // The weight through the font, not the stylesheet: the label measures its
  // size hint before a stylesheet is polished in, so a bold title measured
  // in the regular face and elided with room to spare.
  title_label_->setStyleSheet(
      QStringLiteral("color:%1;").arg(tokens.fg.name()));
  QFont title_font = title_label_->font();
  title_font.setWeight(QFont::DemiBold);
  title_label_->setFont(title_font);
  title_label_->setToolTip(title_);
  title_label->SetFullText(title_);
  bar_layout->addWidget(title_label_);

  dirty_dot_ = new QLabel;
  dirty_dot_->setObjectName(QStringLiteral("parameterDirtyDot"));
  dirty_dot_->setFixedSize(8, 8);
  dirty_dot_->setStyleSheet(
      QStringLiteral("#parameterDirtyDot{border-radius:4px;background:%1;}")
          .arg(tokens.uncertain.name()));
  dirty_dot_->setToolTip(Tr("Unsaved changes"));
  bar_layout->addWidget(dirty_dot_);

  subtab_layout_ = new QHBoxLayout;
  subtab_layout_->setContentsMargins(8, 0, 0, 0);
  subtab_layout_->setSpacing(2);
  bar_layout->addLayout(subtab_layout_);

  bar_layout->addStretch(1);

  revert_ = new QPushButton{Tr("Revert")};
  revert_->setObjectName(QStringLiteral("parameterRevert"));
  revert_->setStyleSheet(
      QStringLiteral("QPushButton{background:%1;color:%2;border:1px solid %3;"
                     "border-radius:6px;padding:5px 12px;}"
                     "QPushButton:disabled{color:%4;}")
          .arg(tokens.surface_muted.name(), tokens.fg.name(),
               tokens.border_strong.name(), tokens.fg_subtle.name()));
  connect(revert_, &QPushButton::clicked, this, [this] { Revert(); });
  bar_layout->addWidget(revert_);

  apply_ = new QPushButton{Tr("Apply")};
  apply_->setObjectName(QStringLiteral("parameterApply"));
  apply_->setStyleSheet(
      QStringLiteral("QPushButton{background:%1;color:%2;border:none;"
                     "border-radius:6px;padding:5px 14px;font-weight:600;}"
                     "QPushButton:disabled{background:%3;color:%4;}")
          .arg(tokens.accent.name(), tokens.accent_fg.name(),
               tokens.surface_muted.name(), tokens.fg_subtle.name()));
  connect(apply_, &QPushButton::clicked, this, [this] { Apply(); });
  bar_layout->addWidget(apply_);

  root->addWidget(bar);

  pages_ = new QStackedWidget;
  root->addWidget(pages_, 1);

  model_.model_changed_handler = [this] { Rebuild(); };
  Rebuild();
}

DeviceParameterForm::~DeviceParameterForm() {
  // Drop the handler so a late model change cannot call into a destroyed form.
  model_.model_changed_handler = nullptr;
}

ParameterStaging::Key DeviceParameterForm::FieldKey(const Field& field) const {
  return {static_cast<const void*>(field.group), field.index};
}

bool DeviceParameterForm::dirty() const {
  return staging_.dirty();
}

QWidget* DeviceParameterForm::BuildSectionPage(
    PropertyGroup& group,
    const std::vector<int>& field_indices) {
  auto* page = new QWidget;
  auto* outer = new QVBoxLayout{page};
  outer->setContentsMargins(18, 16, 18, 16);

  auto* form = new QFormLayout;
  // Stated rather than left to the style. The native macOS style keeps form
  // fields at their size hint and centres the form (SH_FormLayoutFieldGrowth-
  // Policy, SH_FormLayoutFormAlignment), which in this page — a combo per row,
  // most of them styled per widget — left 40 px combos clipping «Нет» to «-ет»
  // and a channel «INT16:40770» to «10770». An engineering form reads by
  // scanning the value column, so the values get the page's width everywhere.
  form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
  form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  form->setHorizontalSpacing(16);
  form->setVerticalSpacing(10);

  AddFieldRows(*form, group, field_indices);

  outer->addLayout(form);
  outer->addStretch(1);

  auto* scroll = new QScrollArea;
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(true);
  scroll->setWidget(page);
  return scroll;
}

void DeviceParameterForm::AddFieldRows(QFormLayout& form,
                                       PropertyGroup& group,
                                       const std::vector<int>& field_indices) {
  const scada::aui::ThemeTokens& tokens = FormTokens();

  // A group's plain fields come before its headed sections. In model order, a
  // field after the last section rendered under that section's heading: on a
  // data item's Каналы tab «Условие управления» (control condition) and
  // «Устаревание» read as part of «Резервный ввод» (backup input), and an
  // engineer reading the form took the interlock for a backup-channel setting
  // (UX audit 2026-11-25, item 4.4). The sections keep their own order.
  std::vector<int> ordered;
  ordered.reserve(field_indices.size());
  for (int index : field_indices) {
    if (!group.GetSubgroup(index))
      ordered.push_back(index);
  }
  for (int index : field_indices) {
    if (group.GetSubgroup(index))
      ordered.push_back(index);
  }

  for (int index : ordered) {
    // A hierarchical property — a data item's «Основной ввод» with its
    // Устройство and Канал — is a subgroup inside the category. It renders as
    // a headed run of its own fields. Until 2026-11-22 the form skipped it, so
    // the Каналы tab offered no way to see or set an item's device and
    // channel at all.
    if (PropertyGroup* subgroup = group.GetSubgroup(index)) {
      auto* heading =
          new QLabel{QString::fromStdU16String(group.GetName(index))};
      heading->setStyleSheet(
          QStringLiteral("color:%1;font-weight:600;").arg(tokens.fg.name()));
      form.addRow(heading);
      std::vector<int> sub_indices(subgroup->GetCount());
      for (int i = 0; i < subgroup->GetCount(); ++i)
        sub_indices[i] = i;
      AddFieldRows(form, *subgroup, sub_indices);
      continue;
    }

    auto* label = new QLabel{QString::fromStdU16String(group.GetName(index))};
    label->setStyleSheet(
        QStringLiteral("color:%1;").arg(tokens.fg_muted.name()));

    // The editor kind (text box / dropdown / dialog-button / read-only) comes
    // from the property's EditData, seeded with its current value.
    QWidget* editor = CreateFieldEditor(group, index);
    Field field{&group, index, editor};
    // A pending edit for this field shows the staged value; blocked so it is
    // not re-registered as an edit.
    if (const std::u16string* staged = staging_.Get(FieldKey(field)))
      SetEditorText(field, QString::fromStdU16String(*staged));
    ConnectFieldEditor(field);
    fields_.push_back(field);
    form.addRow(label, editor);
  }
}

QWidget* DeviceParameterForm::CreateFieldEditor(PropertyGroup& group,
                                                int index) {
  const scada::aui::ThemeTokens& tokens = FormTokens();
  const QString value = QString::fromStdU16String(group.GetValue(index));
  const QString box_style =
      QStringLiteral(
          "background:%1;color:%2;border:1px solid %3;"
          "border-radius:6px;padding:5px 10px;")
          .arg(tokens.bg_elevated.name(), tokens.fg.name(),
               tokens.border_strong.name());

  const scada::aui::EditData edit_data = group.GetEditData(index);
  switch (edit_data.editor_type) {
    case scada::aui::EditData::EditorType::DROPDOWN: {
      auto* combo = new QComboBox;
      combo->setEditable(true);
      combo->setInsertPolicy(QComboBox::NoInsert);
      combo->setStyleSheet(QStringLiteral("QComboBox{%1}").arg(box_style));
      if (edit_data.async_choice_handler) {
        // Populate asynchronously (as the property grid's delegate does): the
        // handler streams choices in behind a trailing "Loading…" row. Guard
        // against the combo being destroyed before the callback fires.
        combo->addItem(Tr("Loading…"));
        auto canceled = std::make_shared<bool>(false);
        connect(combo, &QObject::destroyed, [canceled] { *canceled = true; });
        edit_data.async_choice_handler(
            [combo, canceled](const std::vector<std::u16string>& choices,
                              bool last) {
              if (*canceled)
                return;
              // Inserting ahead of the current row and removing the
              // placeholder move the current index, which rewrites the edit
              // text to whichever choice lands there and fires
              // editTextChanged: a field whose value is not among the choices
              // (an empty «Устройство (резерв)») came up showing the first
              // device and staged as an edit. Keep the text the field had.
              const QString text = combo->currentText();
              QSignalBlocker blocker{combo};
              for (const std::u16string& choice : choices) {
                combo->insertItem(combo->count() - 1,
                                  QString::fromStdU16String(choice));
              }
              if (last)
                combo->removeItem(combo->count() - 1);
              combo->setEditText(text);
            });
      } else {
        for (const std::u16string& choice : edit_data.choices)
          combo->addItem(QString::fromStdU16String(choice));
      }
      combo->setCurrentText(value);
      return combo;
    }

    case scada::aui::EditData::EditorType::BUTTON: {
      auto* line = new QLineEdit;
      line->setStyleSheet(QStringLiteral("QLineEdit{%1}").arg(box_style));
      line->setText(value);
      QAction* action = line->addAction(QApplication::style()->standardIcon(
                                            QStyle::SP_FileDialogDetailedView),
                                        QLineEdit::TrailingPosition);
      PropertyGroup* group_ptr = &group;
      connect(action, &QAction::triggered, this,
              [group_ptr, index] { group_ptr->HandleEditButton(index); });
      return line;
    }

    case scada::aui::EditData::EditorType::NONE: {
      // Display-only: a read-only, muted box. Never staged.
      auto* line = new QLineEdit;
      line->setReadOnly(true);
      line->setStyleSheet(
          QStringLiteral("QLineEdit{background:%1;color:%2;border:1px solid %3;"
                         "border-radius:6px;padding:5px 10px;}")
              .arg(tokens.surface_muted.name(), tokens.fg_subtle.name(),
                   tokens.border.name()));
      line->setText(value);
      return line;
    }

    case scada::aui::EditData::EditorType::TEXT:
    default: {
      auto* line = new QLineEdit;
      line->setStyleSheet(QStringLiteral("QLineEdit{%1}").arg(box_style));
      line->setText(value);
      return line;
    }
  }
}

void DeviceParameterForm::ConnectFieldEditor(const Field& field) {
  if (auto* line = qobject_cast<QLineEdit*>(field.editor)) {
    if (line->isReadOnly())
      return;  // NONE editor: display only, never staged.
    connect(line, &QLineEdit::textChanged, this,
            [this, field](const QString& text) { OnFieldEdited(field, text); });
  } else if (auto* combo = qobject_cast<QComboBox*>(field.editor)) {
    // editTextChanged fires on both typing and selecting an item (selection
    // updates the edit text), but not on the async insert/remove of choices —
    // so populating the dropdown does not register as an edit.
    connect(combo, &QComboBox::editTextChanged, this,
            [this, field](const QString& text) { OnFieldEdited(field, text); });
  }
}

void DeviceParameterForm::SetEditorText(const Field& field,
                                        const QString& text) {
  QSignalBlocker blocker{field.editor};
  if (auto* line = qobject_cast<QLineEdit*>(field.editor))
    line->setText(text);
  else if (auto* combo = qobject_cast<QComboBox*>(field.editor))
    combo->setCurrentText(text);
}

void DeviceParameterForm::Rebuild() {
  const scada::aui::ThemeTokens& tokens = FormTokens();

  fields_.clear();
  for (QPushButton* button : subtab_buttons_)
    button->deleteLater();
  subtab_buttons_.clear();
  while (pages_->count() > 0) {
    QWidget* page = pages_->widget(0);
    pages_->removeWidget(page);
    page->deleteLater();
  }

  PropertyGroup& root = model_.GetRootGroup();

  // Split the root group's entries into loose leaf properties (a "General" tab)
  // and subgroups (one tab each), preserving order.
  std::vector<int> general_fields;
  std::vector<std::pair<QString, PropertyGroup*>> sections;
  for (int i = 0; i < root.GetCount(); ++i) {
    if (IsSection(root, i))
      sections.emplace_back(QString::fromStdU16String(root.GetName(i)),
                            root.GetSubgroup(i));
    else
      general_fields.push_back(i);
  }

  auto add_subtab = [&](const QString& name, int page_index) {
    auto* button = new QPushButton{name};
    button->setCheckable(true);
    button->setCursor(Qt::PointingHandCursor);
    button->setStyleSheet(
        QStringLiteral(
            "QPushButton{background:transparent;border:none;color:%1;"
            "padding:4px 10px;border-radius:4px;}"
            "QPushButton:checked{background:%2;color:%3;font-weight:600;}")
            .arg(tokens.fg_subtle.name(), tokens.surface_muted.name(),
                 tokens.fg.name()));
    connect(button, &QPushButton::clicked, this,
            [this, page_index] { SelectSection(page_index); });
    subtab_layout_->addWidget(button);
    subtab_buttons_.push_back(button);
  };

  if (!general_fields.empty()) {
    const int page_index = pages_->count();
    pages_->addWidget(BuildSectionPage(root, general_fields));
    add_subtab(Tr("General"), page_index);
  }

  for (const auto& [name, group] : sections) {
    // Every entry, nested groups included: AddFieldRows renders a nested
    // group as a headed run of its fields.
    std::vector<int> field_indices(group->GetCount());
    for (int j = 0; j < group->GetCount(); ++j)
      field_indices[j] = j;
    const int page_index = pages_->count();
    pages_->addWidget(BuildSectionPage(*group, field_indices));
    add_subtab(name, page_index);
    // A stable handle per property group, so the screenshot generator's
    // `click_object` can select a category tab. Keyed by the group's title
    // because that is all a PropertyGroup exposes.
    subtab_buttons_.back()->setObjectName(SectionSubtabObjectName(name));
  }

  // The device's address-map preview, after the property-group tabs.
  if (!address_map_.empty()) {
    const int page_index = pages_->count();
    pages_->addWidget(BuildAddressMapPage());
    add_subtab(Tr("Address map"), page_index);
    // Stable handle so the screenshot generator can select this tab.
    subtab_buttons_.back()->setObjectName(QStringLiteral("addressMapSubtab"));
  }

  // The device's limits preview, after the address-map tab.
  if (!limits_.empty()) {
    const int page_index = pages_->count();
    pages_->addWidget(BuildLimitsPage());
    add_subtab(Tr("Limits"), page_index);
    subtab_buttons_.back()->setObjectName(QStringLiteral("limitsSubtab"));
  }

  if (pages_->count() > 0)
    SelectSection(0);
  UpdateDirtyUi();
}

void DeviceParameterForm::SetTitle(QString title, QString node_id) {
  if (title.isEmpty())
    return;
  title_ = std::move(title);
  title_label_->setToolTip(node_id.isEmpty() ? title_
                                             : title_ + QChar{u'\n'} + node_id);
  static_cast<ElidedTitleLabel*>(title_label_)->SetFullText(title_);
}

void DeviceParameterForm::SetAddressMap(std::vector<AddressMapRow> rows) {
  address_map_ = std::move(rows);
  Rebuild();
}

void DeviceParameterForm::SetLimits(std::vector<LimitRow> rows) {
  limits_ = std::move(rows);
  Rebuild();
}

namespace {

// Builds a styled read-only grid with the given headers, shared by the
// address-map and limits preview tabs.
QTableWidget* MakeReadOnlyGrid(const QString& object_name,
                               const QStringList& headers,
                               const scada::aui::ThemeTokens& tokens) {
  auto* table = new QTableWidget;
  table->setObjectName(object_name);
  table->setEditTriggers(QAbstractItemView::NoEditTriggers);
  table->setSelectionMode(QAbstractItemView::NoSelection);
  table->setColumnCount(static_cast<int>(headers.size()));
  table->setHorizontalHeaderLabels(headers);
  table->verticalHeader()->setVisible(false);
  table->horizontalHeader()->setStretchLastSection(true);
  table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
  // No column narrower than its title: adding the address map's Status column
  // squeezed «Идентификатор узла» to «нтификатор у» (UX audit 2026-11-25,
  // item 4.3).
  for (int i = 1; i < headers.size(); ++i) {
    table->horizontalHeader()->resizeSection(
        i, std::max(table->horizontalHeader()->sectionSize(i),
                    scada::aui::HeaderTitleWidth(headers[i])));
  }
  table->setStyleSheet(
      QStringLiteral("QTableWidget{background:%1;color:%2;border:none;"
                     "gridline-color:%3;}"
                     "QHeaderView::section{background:%4;color:%5;border:none;"
                     "border-bottom:1px solid %3;padding:4px 8px;}")
          .arg(tokens.bg.name(), tokens.fg.name(), tokens.border.name(),
               tokens.surface_muted.name(), tokens.fg_subtle.name()));
  return table;
}

// Fills one grid row with read-only cells.
void FillGridRow(QTableWidget* table, int row, const QStringList& cells) {
  for (int col = 0; col < cells.size(); ++col) {
    auto* item = new QTableWidgetItem{cells[col]};
    item->setFlags(Qt::ItemIsEnabled);
    table->setItem(row, col, item);
  }
}

}  // namespace

namespace {

// The address-map Direction cell: which way the device carries the signal.
QString AddressMapKindText(AddressMapRow::Kind kind) {
  switch (kind) {
    case AddressMapRow::Kind::kPolled:
      return Tr("Polled");
    case AddressMapRow::Kind::kTransmission:
      return Tr("Retransmitted");
  }
  return {};
}

}  // namespace

QWidget* DeviceParameterForm::BuildAddressMapPage() {
  // A device that both polls and retransmits lists the same kind of row for
  // two opposite things, often at overlapping addresses; only then is a
  // Direction column worth its width.
  const bool mixed =
      std::ranges::any_of(address_map_,
                          [](const AddressMapRow& row) {
                            return row.kind == AddressMapRow::Kind::kPolled;
                          }) &&
      std::ranges::any_of(address_map_, [](const AddressMapRow& row) {
        return row.kind == AddressMapRow::Kind::kTransmission;
      });

  // A Status column only when something conflicts: two signals at one
  // address of the same direction. The transmission rules view flagged this
  // and the address map did not, so the same pair read as fine here (UX audit
  // 2026-11-25, item 4.1). Word and glyph, never colour alone (§5).
  const std::vector<bool> duplicates = FindDuplicateAddresses(address_map_);
  const bool any_duplicate =
      std::ranges::find(duplicates, true) != duplicates.end();

  QStringList headers{Tr("Signal"), Tr("Type"), Tr("IOA"), Tr("NodeId")};
  if (mixed)
    headers.insert(1, Tr("Direction"));
  if (any_duplicate)
    headers.append(Tr("Status"));
  QTableWidget* table = MakeReadOnlyGrid(QStringLiteral("addressMapTable"),
                                         headers, FormTokens());
  table->setRowCount(static_cast<int>(address_map_.size()));
  for (int row = 0; row < static_cast<int>(address_map_.size()); ++row) {
    const AddressMapRow& data = address_map_[row];
    QStringList cells{QString::fromStdU16String(data.signal),
                      QString::fromStdU16String(data.type),
                      QString::fromStdU16String(data.ioa),
                      QString::fromStdU16String(data.node_id)};
    if (mixed)
      cells.insert(1, AddressMapKindText(data.kind));
    if (any_duplicate) {
      cells.append(duplicates[row]
                       ? QStringLiteral("\u26A0 ") + Tr("Duplicate address")
                       : QString{});
    }
    FillGridRow(table, row, cells);
  }
  return table;
}

QWidget* DeviceParameterForm::BuildLimitsPage() {
  // The Inspector's words and order for the same four limits, highest first:
  // this grid said «LoLo / Lo / Hi / HiHi» in English, low to high, while the
  // Inspector beside it said «Верхняя аварийная … Нижняя аварийная» (UX audit
  // 2026-11-25, item 4.8).
  QTableWidget* table = MakeReadOnlyGrid(
      QStringLiteral("limitsTable"),
      {Tr("Signal"), Tr("HiHi"), Tr("Hi"), Tr("Lo"), Tr("LoLo")}, FormTokens());
  table->setRowCount(static_cast<int>(limits_.size()));
  for (int row = 0; row < static_cast<int>(limits_.size()); ++row) {
    const LimitRow& data = limits_[row];
    FillGridRow(
        table, row,
        {QString::fromStdU16String(data.signal),
         QString::fromStdU16String(data.hihi),
         QString::fromStdU16String(data.hi), QString::fromStdU16String(data.lo),
         QString::fromStdU16String(data.lolo)});
  }
  return table;
}

void DeviceParameterForm::OnFieldEdited(const Field& field,
                                        const QString& text) {
  const ParameterStaging::Key key = FieldKey(field);
  // Stage only a real change; typing the live value back clears the edit so the
  // form does not read as dirty when nothing differs.
  if (text.toStdU16String() == field.group->GetValue(field.index))
    staging_.Remove(key);
  else
    staging_.Set(key, text.toStdU16String());
  UpdateDirtyUi();
}

void DeviceParameterForm::UpdateDirtyUi() {
  const bool is_dirty = staging_.dirty();
  revert_->setEnabled(is_dirty);
  apply_->setEnabled(is_dirty);
  dirty_dot_->setVisible(is_dirty);
}

void DeviceParameterForm::SelectSection(int index) {
  pages_->setCurrentIndex(index);
  for (size_t i = 0; i < subtab_buttons_.size(); ++i)
    subtab_buttons_[i]->setChecked(static_cast<int>(i) == index);
}

void DeviceParameterForm::Apply() {
  // Replay the staged edits onto the model's write path. SetValue may complete
  // asynchronously; the field editors already show the applied text, and the
  // model's change handler refreshes them when the write lands.
  for (const auto& [key, value] : staging_.edits()) {
    auto* group = const_cast<PropertyGroup*>(
        static_cast<const PropertyGroup*>(key.first));
    group->SetValue(key.second, value);
  }
  staging_.Clear();
  UpdateDirtyUi();
}

void DeviceParameterForm::Revert() {
  staging_.Clear();
  for (const Field& field : fields_) {
    SetEditorText(
        field, QString::fromStdU16String(field.group->GetValue(field.index)));
  }
  UpdateDirtyUi();
}

Awaitable<bool> ResolveStagedEdits(QPointer<DeviceParameterForm> form,
                                   DialogService& dialog_service) {
  if (!form || !form->dirty())
    co_return true;

  const std::u16string message = u16format(
      Translate("\"{}\" has changes that were not applied. Apply them before "
                "closing?"),
      form->title().toStdU16String());
  const std::u16string title = Translate("Unsaved changes");
  const MessageBoxResult result = co_await dialog_service.RunMessageBox(
      message, title, MessageBoxMode::QuestionApplyDiscardCancel);

  // Closed under the open box (the node was deleted, the session ended): its
  // edits went with it, and there is nothing left to keep open.
  if (!form)
    co_return true;

  switch (result) {
    case MessageBoxResult::Apply:
      form->Apply();
      co_return true;
    case MessageBoxResult::Discard:
      form->Revert();
      co_return true;
    default:
      // Cancel, Escape, or a box that answered something else: keep the
      // window and the staged edits.
      co_return false;
  }
}

QString SectionSubtabObjectName(const QString& section_title) {
  return QStringLiteral("sectionSubtab:") + section_title;
}

DeviceParameterForm* MakeDeviceParameterForm(scada::aui::PropertyModel& model,
                                             QString title) {
  return new DeviceParameterForm(model, std::move(title));
}
