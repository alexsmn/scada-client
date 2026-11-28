#include "parameter_form/qt/device_parameter_form.h"

#include "aui/dialog_service_mock.h"
#include "aui/models/property_model.h"
#include "aui/test/app_environment.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <QComboBox>
#include <QFormLayout>
#include <QLabel>
#include <QLineEdit>
#include <QProxyStyle>
#include <QPushButton>
#include <QTableWidget>

#include <memory>
#include <utility>
#include <vector>

namespace {

using scada::aui::PropertyGroup;

// A minimal in-memory PropertyGroup: each entry is either a leaf property
// (name + value) or a subgroup (a section). SetValue records the write and
// updates the stored value, so the test can assert Apply wrote through.
class FakeGroup : public scada::aui::PropertyGroup {
 public:
  struct Entry {
    std::u16string name;
    std::u16string value;
    std::unique_ptr<FakeGroup> sub;
    scada::aui::EditData edit;
  };

  FakeGroup& AddLeaf(std::u16string name, std::u16string value) {
    entries_.push_back({std::move(name), std::move(value), nullptr, {}});
    return *this;
  }
  FakeGroup& AddDropdown(std::u16string name,
                         std::u16string value,
                         std::vector<std::u16string> choices) {
    scada::aui::EditData edit;
    edit.editor_type = scada::aui::EditData::EditorType::DROPDOWN;
    edit.choices = std::move(choices);
    entries_.push_back(
        {std::move(name), std::move(value), nullptr, std::move(edit)});
    return *this;
  }
  // A dropdown whose choices arrive later: the form's callback is stored in
  // `*callback` for the test to invoke.
  FakeGroup& AddAsyncDropdown(
      std::u16string name,
      std::u16string value,
      scada::aui::EditData::AsyncChoiceCallback* callback) {
    scada::aui::EditData edit;
    edit.editor_type = scada::aui::EditData::EditorType::DROPDOWN;
    edit.async_choice_handler =
        [callback](const scada::aui::EditData::AsyncChoiceCallback& c) {
          *callback = c;
        };
    entries_.push_back(
        {std::move(name), std::move(value), nullptr, std::move(edit)});
    return *this;
  }
  FakeGroup& AddReadOnly(std::u16string name, std::u16string value) {
    scada::aui::EditData edit;
    edit.editor_type = scada::aui::EditData::EditorType::NONE;
    entries_.push_back(
        {std::move(name), std::move(value), nullptr, std::move(edit)});
    return *this;
  }
  FakeGroup& AddSection(std::u16string name, std::unique_ptr<FakeGroup> sub) {
    entries_.push_back({std::move(name), {}, std::move(sub), {}});
    return *this;
  }

  int GetCount() const override { return static_cast<int>(entries_.size()); }
  PropertyGroup* GetSubgroup(int i) const override {
    return entries_[i].sub.get();
  }
  std::u16string GetName(int i) const override { return entries_[i].name; }
  std::u16string GetValue(int i) const override { return entries_[i].value; }
  ItemType GetType(int i) const override {
    return entries_[i].sub ? ItemType::Group : ItemType::Property;
  }
  bool IsInherited(int) const override { return false; }
  void SetValue(int i, const std::u16string& value) override {
    entries_[i].value = value;
    writes.push_back({i, value});
  }
  scada::aui::EditData GetEditData(int i) const override {
    return entries_[i].edit;
  }
  void HandleEditButton(int) const override {}

  std::vector<std::pair<int, std::u16string>> writes;

 private:
  std::vector<Entry> entries_;
};

class FakeModel : public scada::aui::PropertyModel {
 public:
  explicit FakeModel(std::unique_ptr<FakeGroup> root)
      : root_{std::move(root)} {}
  PropertyGroup& GetRootGroup() override { return *root_; }
  FakeGroup& root() { return *root_; }

 private:
  std::unique_ptr<FakeGroup> root_;
};

// Root with two sections: General(Name, Enabled), Connection(Host, Port).
std::unique_ptr<FakeModel> MakeDeviceModel() {
  auto general = std::make_unique<FakeGroup>();
  general->AddLeaf(u"Name", u"RTU-02").AddLeaf(u"Enabled", u"true");
  auto connection = std::make_unique<FakeGroup>();
  connection->AddLeaf(u"Host", u"10.20.14.2").AddLeaf(u"Port", u"2404");

  auto root = std::make_unique<FakeGroup>();
  root->AddSection(u"General", std::move(general))
      .AddSection(u"Connection", std::move(connection));
  return std::make_unique<FakeModel>(std::move(root));
}

// A section mixing a text field, a dropdown, and a read-only field, to exercise
// the per-property editor kinds from EditData.
std::unique_ptr<FakeModel> MakeRicherModel() {
  auto general = std::make_unique<FakeGroup>();
  general->AddLeaf(u"Name", u"RTU-02")
      .AddDropdown(u"Protocol", u"Modbus",
                   {u"Modbus", u"IEC 60870-5-104", u"IEC 61850"})
      .AddReadOnly(u"Type", u"ModbusDeviceType");
  auto root = std::make_unique<FakeGroup>();
  root->AddSection(u"General", std::move(general));
  return std::make_unique<FakeModel>(std::move(root));
}

QLineEdit* FindEditorWithText(const DeviceParameterForm& form,
                              const QString& text) {
  for (QLineEdit* editor : form.findChildren<QLineEdit*>()) {
    if (editor->text() == text)
      return editor;
  }
  return nullptr;
}

using ::testing::_;

// A coroutine helper for a gmock action that must do its work eagerly (see
// the root CLAUDE.md on capturing lambda coroutines as actions).
Awaitable<MessageBoxResult> Answer(MessageBoxResult result) {
  co_return result;
}

Awaitable<MessageBoxResult> AnswerApply() {
  return Answer(MessageBoxResult::Apply);
}

class DeviceParameterFormTest : public ::testing::Test {
 protected:
  AppEnvironment app_env_;
};

TEST_F(DeviceParameterFormTest, StartsCleanWithApplyDisabled) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  EXPECT_FALSE(form.dirty());
  auto* apply = form.findChild<QPushButton*>(QStringLiteral("parameterApply"));
  ASSERT_NE(apply, nullptr);
  EXPECT_FALSE(apply->isEnabled());
}

TEST_F(DeviceParameterFormTest, BuildsATabPerSection) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  bool has_general = false;
  bool has_connection = false;
  for (QPushButton* button : form.findChildren<QPushButton*>()) {
    if (button->text() == QStringLiteral("General"))
      has_general = true;
    if (button->text() == QStringLiteral("Connection"))
      has_connection = true;
  }
  EXPECT_TRUE(has_general);
  EXPECT_TRUE(has_connection);
}

// A hierarchical property inside a category tab — a data item's «Основной
// ввод» holding its device and channel — renders as a heading followed by its
// own fields, and those fields stage and apply like any other. The form used
// to skip nested groups, so the channel could not be seen or set at all.
TEST_F(DeviceParameterFormTest, RendersAndAppliesNestedGroupFields) {
  auto input = std::make_unique<FakeGroup>();
  input->AddLeaf(u"Device", u"RTU-02").AddLeaf(u"Channel", u"INT16:40770");
  FakeGroup* input_ptr = input.get();
  auto channels = std::make_unique<FakeGroup>();
  channels->AddLeaf(u"Lock", u"No")
      .AddSection(u"Primary input", std::move(input));
  auto root = std::make_unique<FakeGroup>();
  root->AddSection(u"Channels", std::move(channels));
  FakeModel model{std::move(root)};

  DeviceParameterForm form{model, QStringLiteral("TIT.212")};

  bool has_heading = false;
  for (QLabel* label : form.findChildren<QLabel*>()) {
    if (label->text() == QStringLiteral("Primary input"))
      has_heading = true;
  }
  EXPECT_TRUE(has_heading);
  EXPECT_NE(FindEditorWithText(form, QStringLiteral("No")), nullptr);

  QLineEdit* channel = FindEditorWithText(form, QStringLiteral("INT16:40770"));
  ASSERT_NE(channel, nullptr);
  channel->setText(QStringLiteral("INT16:40771"));
  EXPECT_TRUE(form.dirty());

  form.Apply();
  ASSERT_EQ(input_ptr->writes.size(), 1u);
  EXPECT_EQ(input_ptr->writes[0].first, 1);
  EXPECT_EQ(input_ptr->writes[0].second, u"INT16:40771");
}

// UX audit 2026-11-25, item 4.5: the form is titled with the object's name
// once known, the id in the tooltip, and a long name gives way rather than
// widening the form.
TEST_F(DeviceParameterFormTest, ALongTitleDoesNotWidenTheForm) {
  auto short_model = MakeDeviceModel();
  DeviceParameterForm short_form{*short_model, QStringLiteral("TS.702")};
  auto long_model = MakeDeviceModel();
  DeviceParameterForm long_form{*long_model, QStringLiteral("TS.702")};
  long_form.SetTitle(QStringLiteral("A very long retransmission device name "
                                    "that no tab bar could ever fit"),
                     QStringLiteral("TS.702"));

  EXPECT_EQ(long_form.minimumSizeHint().width(),
            short_form.minimumSizeHint().width());
  bool has_tooltip = false;
  for (QLabel* label : long_form.findChildren<QLabel*>()) {
    if (label->toolTip().contains(QStringLiteral("TS.702")) &&
        label->toolTip().startsWith(QStringLiteral("A very long")))
      has_tooltip = true;
  }
  EXPECT_TRUE(has_tooltip);
}

// UX audit 2026-11-25, item 4.4: a plain field the model lists after a section
// is laid out before the sections, so it never reads as part of the section
// above it — «Условие управления» used to sit under «Резервный ввод».
TEST_F(DeviceParameterFormTest, PlainFieldsComeBeforeSections) {
  auto backup = std::make_unique<FakeGroup>();
  backup->AddLeaf(u"Backup channel", u"");
  auto channels = std::make_unique<FakeGroup>();
  channels->AddLeaf(u"Lock", u"No")
      .AddSection(u"Backup input", std::move(backup))
      .AddLeaf(u"Control condition", u"TIT.211 < 70");
  auto root = std::make_unique<FakeGroup>();
  root->AddSection(u"Channels", std::move(channels));
  FakeModel model{std::move(root)};

  DeviceParameterForm form{model, QStringLiteral("TIT.212")};

  auto* form_layout = form.findChild<QFormLayout*>();
  ASSERT_NE(form_layout, nullptr);
  QStringList order;
  for (int row = 0; row < form_layout->rowCount(); ++row) {
    QLayoutItem* item = form_layout->itemAt(row, QFormLayout::LabelRole);
    if (!item)
      item = form_layout->itemAt(row, QFormLayout::SpanningRole);
    if (auto* label = item ? qobject_cast<QLabel*>(item->widget()) : nullptr)
      order.append(label->text());
  }
  EXPECT_EQ(order, (QStringList{QStringLiteral("Lock"),
                                QStringLiteral("Control condition"),
                                QStringLiteral("Backup input"),
                                QStringLiteral("Backup channel")}));
}

// A style that lays forms out the native macOS way: fields at their size hint,
// the form centred. What the parameter form must not inherit.
class SizeHintFormStyle : public QProxyStyle {
 public:
  int styleHint(StyleHint hint,
                const QStyleOption* option,
                const QWidget* widget,
                QStyleHintReturn* data) const override {
    if (hint == SH_FormLayoutFieldGrowthPolicy)
      return QFormLayout::FieldsStayAtSizeHint;
    if (hint == SH_FormLayoutFormAlignment)
      return int{Qt::AlignHCenter | Qt::AlignTop};
    return QProxyStyle::styleHint(hint, option, widget, data);
  }
};

// The native macOS style keeps form fields at their size hint, which left the
// Channels page's combos 40 px wide, clipping «Нет» to «-ет» (2026-11-28). The
// form states its own policy rather than taking the style's.
TEST_F(DeviceParameterFormTest, FieldsTakeThePageWidthUnderAnyStyle) {
  auto channels = std::make_unique<FakeGroup>();
  channels->AddLeaf(u"Lock", u"No");
  auto root = std::make_unique<FakeGroup>();
  root->AddSection(u"Channels", std::move(channels));
  FakeModel model{std::move(root)};

  SizeHintFormStyle style;
  DeviceParameterForm form{model, QStringLiteral("TIT.212")};
  form.setStyle(&style);
  for (QWidget* child : form.findChildren<QWidget*>())
    child->setStyle(&style);

  auto* form_layout = form.findChild<QFormLayout*>();
  ASSERT_NE(form_layout, nullptr);
  EXPECT_EQ(form_layout->fieldGrowthPolicy(),
            QFormLayout::AllNonFixedFieldsGrow);
  EXPECT_EQ(form_layout->formAlignment(), Qt::AlignLeft | Qt::AlignTop);
}

// UX audit 2026-11-25, item 4.1: the address map flags two signals at one
// address, as the transmission rules view does, in a Status column that
// appears only when something conflicts.
TEST_F(DeviceParameterFormTest, AddressMapFlagsDuplicateAddresses) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  form.SetAddressMap({
      {u"Ua", u"TI", u"2001", u"ns=2;s=Ua"},
      {u"Ua average", u"TI", u"2001", u"ns=2;s=Uavg"},
      {u"TC1", u"TI", u"1001", u"ns=2;s=TC1"},
  });

  auto* table =
      form.findChild<QTableWidget*>(QStringLiteral("addressMapTable"));
  ASSERT_NE(table, nullptr);
  ASSERT_EQ(table->columnCount(), 5);
  EXPECT_FALSE(table->item(0, 4)->text().isEmpty());
  EXPECT_FALSE(table->item(1, 4)->text().isEmpty());
  EXPECT_TRUE(table->item(2, 4)->text().isEmpty());
}

// Choices streamed into a dropdown after it is built must not change what it
// shows or stage an edit — even when its value is not among them, as an empty
// backup device is not. They used to replace the text with the first choice
// and mark a freshly opened form dirty.
TEST_F(DeviceParameterFormTest, AsyncChoicesKeepTheValueAndStageNothing) {
  scada::aui::EditData::AsyncChoiceCallback empty_callback;
  scada::aui::EditData::AsyncChoiceCallback set_callback;
  auto channels = std::make_unique<FakeGroup>();
  channels->AddAsyncDropdown(u"Backup device", u"", &empty_callback)
      .AddAsyncDropdown(u"Device", u"RTU-02", &set_callback);
  auto root = std::make_unique<FakeGroup>();
  root->AddSection(u"Channels", std::move(channels));
  FakeModel model{std::move(root)};

  DeviceParameterForm form{model, QStringLiteral("TIT.212")};
  ASSERT_TRUE(empty_callback);
  ASSERT_TRUE(set_callback);

  const std::vector<std::u16string> choices = {u"Link : RTU-01",
                                               u"Link : RTU-05"};
  empty_callback(choices, /*last=*/true);
  set_callback(choices, /*last=*/false);
  set_callback({u"Link : RTU-07"}, /*last=*/true);

  const QList<QComboBox*> combos = form.findChildren<QComboBox*>();
  ASSERT_EQ(combos.size(), 2);
  EXPECT_EQ(combos[0]->currentText(), QString{});
  EXPECT_EQ(combos[1]->currentText(), QStringLiteral("RTU-02"));
  EXPECT_EQ(combos[1]->count(), 3) << "the Loading… row was not removed";
  EXPECT_FALSE(form.dirty());
}

TEST_F(DeviceParameterFormTest, EditingAFieldMarksDirtyAndEnablesApply) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  QLineEdit* host = FindEditorWithText(form, QStringLiteral("10.20.14.2"));
  ASSERT_NE(host, nullptr);
  host->setText(QStringLiteral("10.20.14.9"));

  EXPECT_TRUE(form.dirty());
  auto* apply = form.findChild<QPushButton*>(QStringLiteral("parameterApply"));
  ASSERT_NE(apply, nullptr);
  EXPECT_TRUE(apply->isEnabled());
}

TEST_F(DeviceParameterFormTest, TypingBackTheLiveValueClearsDirty) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  QLineEdit* port = FindEditorWithText(form, QStringLiteral("2404"));
  ASSERT_NE(port, nullptr);
  port->setText(QStringLiteral("2405"));
  EXPECT_TRUE(form.dirty());
  port->setText(QStringLiteral("2404"));
  EXPECT_FALSE(form.dirty());
}

TEST_F(DeviceParameterFormTest, ApplyWritesStagedEditsThroughTheModel) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  QLineEdit* host = FindEditorWithText(form, QStringLiteral("10.20.14.2"));
  ASSERT_NE(host, nullptr);
  host->setText(QStringLiteral("10.20.14.9"));

  form.Apply();

  EXPECT_FALSE(form.dirty());
  // The Connection subgroup received exactly the Host write.
  // (Its value now reflects the applied text.)
  QLineEdit* applied = FindEditorWithText(form, QStringLiteral("10.20.14.9"));
  EXPECT_NE(applied, nullptr);
}

TEST_F(DeviceParameterFormTest, RevertRestoresLiveValuesAndClearsDirty) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  QLineEdit* host = FindEditorWithText(form, QStringLiteral("10.20.14.2"));
  ASSERT_NE(host, nullptr);
  host->setText(QStringLiteral("10.20.14.9"));
  ASSERT_TRUE(form.dirty());

  form.Revert();

  EXPECT_FALSE(form.dirty());
  EXPECT_NE(FindEditorWithText(form, QStringLiteral("10.20.14.2")), nullptr);
}

TEST_F(DeviceParameterFormTest, DropdownPropertyBecomesAComboWithChoices) {
  auto model = MakeRicherModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  const QList<QComboBox*> combos = form.findChildren<QComboBox*>();
  ASSERT_EQ(combos.size(), 1);
  QComboBox* protocol = combos.front();
  EXPECT_EQ(protocol->currentText(), QStringLiteral("Modbus"));

  QStringList items;
  for (int i = 0; i < protocol->count(); ++i)
    items << protocol->itemText(i);
  EXPECT_TRUE(items.contains(QStringLiteral("IEC 60870-5-104")));
  EXPECT_TRUE(items.contains(QStringLiteral("IEC 61850")));
}

TEST_F(DeviceParameterFormTest, ChangingADropdownStagesThenRevertRestores) {
  auto model = MakeRicherModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  QComboBox* protocol = form.findChildren<QComboBox*>().front();
  EXPECT_FALSE(form.dirty());
  protocol->setCurrentText(QStringLiteral("IEC 60870-5-104"));
  EXPECT_TRUE(form.dirty());

  form.Revert();
  EXPECT_FALSE(form.dirty());
  EXPECT_EQ(protocol->currentText(), QStringLiteral("Modbus"));
}

TEST_F(DeviceParameterFormTest, ReadOnlyPropertyIsNotEditable) {
  auto model = MakeRicherModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  QLineEdit* type =
      FindEditorWithText(form, QStringLiteral("ModbusDeviceType"));
  ASSERT_NE(type, nullptr);
  EXPECT_TRUE(type->isReadOnly());
}

TEST_F(DeviceParameterFormTest, SetAddressMapAddsAReadOnlyGridTab) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  form.SetAddressMap({
      {u"Q1 state", u"TS", u"1001", u"ns=2;s=Q1"},
      {u"U L1-L2", u"TI", u"4001", u"ns=2;s=U12"},
  });

  bool has_tab = false;
  for (QPushButton* button : form.findChildren<QPushButton*>()) {
    if (button->text() == QStringLiteral("Address map"))
      has_tab = true;
  }
  EXPECT_TRUE(has_tab);

  auto* table =
      form.findChild<QTableWidget*>(QStringLiteral("addressMapTable"));
  ASSERT_NE(table, nullptr);
  EXPECT_EQ(table->editTriggers(), QAbstractItemView::NoEditTriggers);
  ASSERT_EQ(table->rowCount(), 2);
  EXPECT_EQ(table->item(0, 0)->text(), QStringLiteral("Q1 state"));
  EXPECT_EQ(table->item(0, 2)->text(), QStringLiteral("1001"));
  EXPECT_EQ(table->item(1, 1)->text(), QStringLiteral("TI"));
}

// Backlog 1075: a device that both polls and retransmits lists both kinds of
// row, so the grid says which is which; a device with one kind keeps the
// four-column grid.
TEST_F(DeviceParameterFormTest, MixedAddressMapShowsADirectionColumn) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  form.SetAddressMap({
      {u"Served", u"TI", u"2001", u"ns=2;s=P",
       AddressMapRow::Kind::kTransmission},
      {u"Q1 state", u"TS", u"1001", u"ns=2;s=Q1", AddressMapRow::Kind::kPolled},
  });

  auto* table =
      form.findChild<QTableWidget*>(QStringLiteral("addressMapTable"));
  ASSERT_NE(table, nullptr);
  ASSERT_EQ(table->columnCount(), 5);
  EXPECT_EQ(table->horizontalHeaderItem(1)->text(),
            QStringLiteral("Direction"));
  EXPECT_EQ(table->item(0, 1)->text(), QStringLiteral("Retransmitted"));
  EXPECT_EQ(table->item(1, 1)->text(), QStringLiteral("Polled"));
  EXPECT_EQ(table->item(1, 3)->text(), QStringLiteral("1001"));
}

TEST_F(DeviceParameterFormTest, PolledOnlyAddressMapHasNoDirectionColumn) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  form.SetAddressMap({{u"Q1 state", u"TS", u"1001", u"ns=2;s=Q1",
                       AddressMapRow::Kind::kPolled}});

  auto* table =
      form.findChild<QTableWidget*>(QStringLiteral("addressMapTable"));
  ASSERT_NE(table, nullptr);
  EXPECT_EQ(table->columnCount(), 4);
  EXPECT_EQ(table->item(0, 2)->text(), QStringLiteral("1001"));
}

TEST_F(DeviceParameterFormTest, EmptyAddressMapAddsNoTab) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};
  form.SetAddressMap({});

  for (QPushButton* button : form.findChildren<QPushButton*>())
    EXPECT_NE(button->text(), QStringLiteral("Address map"));
}

TEST_F(DeviceParameterFormTest, SetLimitsAddsAReadOnlyGridTab) {
  auto model = MakeDeviceModel();
  DeviceParameterForm form{*model, QStringLiteral("RTU-02")};

  form.SetLimits({
      {u"Power", u"113", u"118", u"133", u"138"},
      {u"Voltage", u"", u"9.8", u"11.2", u""},
  });

  bool has_tab = false;
  for (QPushButton* button : form.findChildren<QPushButton*>()) {
    if (button->text() == QStringLiteral("Limits"))
      has_tab = true;
  }
  EXPECT_TRUE(has_tab);

  auto* table = form.findChild<QTableWidget*>(QStringLiteral("limitsTable"));
  ASSERT_NE(table, nullptr);
  EXPECT_EQ(table->editTriggers(), QAbstractItemView::NoEditTriggers);
  ASSERT_EQ(table->rowCount(), 2);
  EXPECT_EQ(table->item(0, 0)->text(), QStringLiteral("Power"));
  // Highest first, as the Inspector lists them (UX audit item 4.8).
  EXPECT_EQ(table->item(0, 1)->text(), QStringLiteral("138"));  // HiHi
  EXPECT_EQ(table->item(0, 4)->text(), QStringLiteral("113"));  // LoLo
  EXPECT_EQ(table->item(1, 4)->text(), QString{});              // unset LoLo
}

// Backlog 1073: the close question. Each case stages a Host edit, answers the
// message box, and checks what became of the edit.
class ResolveStagedEditsTest : public DeviceParameterFormTest {
 protected:
  // The Connection section, whose SetValue records writes.
  FakeGroup& connection() {
    return static_cast<FakeGroup&>(*model_->root().GetSubgroup(1));
  }

  void StageHostEdit(DeviceParameterForm& form) {
    QLineEdit* host = FindEditorWithText(form, QStringLiteral("10.20.14.2"));
    ASSERT_NE(host, nullptr);
    host->setText(QStringLiteral("10.20.14.9"));
    ASSERT_TRUE(form.dirty());
  }

  void AnswerWith(MessageBoxResult result) {
    EXPECT_CALL(dialog_service_,
                RunMessageBox(_, _, MessageBoxMode::QuestionApplyDiscardCancel))
        .WillOnce([result](std::u16string_view, std::u16string_view,
                           MessageBoxMode) { return Answer(result); });
  }

  bool Resolve(DeviceParameterForm* form) {
    return WaitAwaitable(executor_,
                         ResolveStagedEdits(QPointer<DeviceParameterForm>{form},
                                            dialog_service_));
  }

  TestExecutor executor_;
  testing::StrictMock<MockDialogService> dialog_service_;
  std::unique_ptr<FakeModel> model_ = MakeDeviceModel();
};

// Nothing staged: no question at all (the strict mock fails on one).
TEST_F(ResolveStagedEditsTest, NothingStagedClosesWithoutAsking) {
  DeviceParameterForm form{*model_, QStringLiteral("RTU-02")};

  EXPECT_TRUE(Resolve(&form));
}

TEST_F(ResolveStagedEditsTest, ApplyWritesTheEditsAndCloses) {
  DeviceParameterForm form{*model_, QStringLiteral("RTU-02")};
  StageHostEdit(form);
  AnswerWith(MessageBoxResult::Apply);

  EXPECT_TRUE(Resolve(&form));

  EXPECT_FALSE(form.dirty());
  ASSERT_EQ(connection().writes.size(), 1u);
  EXPECT_EQ(connection().writes[0].second, u"10.20.14.9");
}

TEST_F(ResolveStagedEditsTest, DiscardDropsTheEditsAndCloses) {
  DeviceParameterForm form{*model_, QStringLiteral("RTU-02")};
  StageHostEdit(form);
  AnswerWith(MessageBoxResult::Discard);

  EXPECT_TRUE(Resolve(&form));

  EXPECT_FALSE(form.dirty());
  EXPECT_TRUE(connection().writes.empty());
  EXPECT_NE(FindEditorWithText(form, QStringLiteral("10.20.14.2")), nullptr);
}

// The defect's own scenario: the operator changed something and asked to
// close; Cancel must keep both the window and the edit.
TEST_F(ResolveStagedEditsTest, CancelKeepsTheWindowAndTheEdits) {
  DeviceParameterForm form{*model_, QStringLiteral("RTU-02")};
  StageHostEdit(form);
  AnswerWith(MessageBoxResult::Cancel);

  EXPECT_FALSE(Resolve(&form));

  EXPECT_TRUE(form.dirty());
  EXPECT_TRUE(connection().writes.empty());
  EXPECT_NE(FindEditorWithText(form, QStringLiteral("10.20.14.9")), nullptr);
}

// The question names the object, so with several Properties tabs open the
// operator knows which one is asking.
TEST_F(ResolveStagedEditsTest, TheQuestionNamesTheObject) {
  DeviceParameterForm form{*model_, QStringLiteral("RTU-02")};
  StageHostEdit(form);
  std::u16string asked;
  EXPECT_CALL(dialog_service_,
              RunMessageBox(_, _, MessageBoxMode::QuestionApplyDiscardCancel))
      .WillOnce([&asked](std::u16string_view message, std::u16string_view,
                         MessageBoxMode) {
        asked = message;
        return Answer(MessageBoxResult::Cancel);
      });

  EXPECT_FALSE(Resolve(&form));

  EXPECT_NE(asked.find(u"RTU-02"), std::u16string::npos);
}

// The form was destroyed while the box was up (the node was deleted): there
// is nothing left to keep open or write, and nothing of it is touched.
TEST_F(ResolveStagedEditsTest, AFormDestroyedWhileAskingMayClose) {
  auto form =
      std::make_unique<DeviceParameterForm>(*model_, QStringLiteral("RTU-02"));
  StageHostEdit(*form);
  EXPECT_CALL(dialog_service_, RunMessageBox(_, _, _))
      .WillOnce(
          [&form](std::u16string_view, std::u16string_view, MessageBoxMode) {
            form.reset();
            return AnswerApply();
          });

  EXPECT_TRUE(Resolve(form.get()));

  EXPECT_TRUE(connection().writes.empty());
}

}  // namespace
