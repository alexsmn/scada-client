#include "properties/property_defs.h"

#include "address_space/address_space_util.h"
#include "address_space/generic_node_factory.h"
#include "address_space/node_factory_util.h"
#include "address_space/test/scada_test_address_space.h"
#include "address_space/type_definition.h"
#include "aui/dialog_service_mock.h"
#include "aui/test/app_environment.h"
#include "base/check.h"
#include "base/format_time.h"
#include "base/test/awaitable_test.h"
#include "base/u16format.h"
#include "base/utf_convert.h"
#include "common/formula_util.h"
#include "common/node_state.h"
#include "model/data_items_node_ids.h"
#include "model/devices_node_ids.h"
#include "model/namespaces.h"
#include "model/node_id_util.h"
#include "model/security_node_ids.h"
#include "node_service/node_util.h"
#include "node_service/test/create_test_node_service.h"
#include "properties/channel_property_definition.h"
#include "properties/property_context.h"
#include "properties/property_defs.h"
#include "properties/property_service.h"
#include "properties/property_util.h"
#include "services/task_manager_mock.h"

#include "base/debug_util.h"

#include <QCoreApplication>
#include <QTranslator>

#include <algorithm>

using namespace testing;

namespace {

// Adds the IEC 60870 link/device type system that PropertyDefsTest exercises.
// These types live in the server-owned `devices_iec60870` nodeset; they are
// reproduced here in code so the client test needs no nodeset XML. Display
// names and the Mode enum strings mirror that nodeset.
void AddIec60870TestTypes(AddressSpaceImpl& address_space) {
  GenericNodeFactory factory{address_space};
  namespace dev = scada::devices::id;

  // Base LinkType : DeviceType (DeviceType comes from ScadaTestAddressSpace).
  factory.CreateNode(scada::NodeState{
      .node_id = dev::LinkType,
      .node_class = scada::NodeClass::ObjectType,
      .parent_id = dev::DeviceType,
      .reference_type_id = {scada::id::HasSubtype,
                            scada::NamespaceIndexes::NS0},
      .attributes = scada::NodeAttributes{.browse_name = "LinkType",
                                          .display_name = u"Направление"},
      .supertype_id = dev::DeviceType});

  // Mode enumeration data type with its EnumStrings array.
  factory.CreateNode(scada::NodeState{
      .node_id = dev::Iec60870ModeDataType,
      .node_class = scada::NodeClass::DataType,
      .parent_id = {scada::id::Enumeration, scada::NamespaceIndexes::NS0},
      .reference_type_id = {scada::id::HasSubtype,
                            scada::NamespaceIndexes::NS0},
      .attributes = scada::NodeAttributes{.browse_name = "Iec60870ModeType",
                                          .display_name = u"Режим МЭК-60870"},
      .supertype_id = {scada::id::Enumeration, scada::NamespaceIndexes::NS0}});
  factory.CreateNode(scada::NodeState{
      .node_id = dev::Iec60870ModeDataType_EnumStrings,
      .node_class = scada::NodeClass::Variable,
      .type_definition_id = {scada::id::PropertyType,
                             scada::NamespaceIndexes::NS0},
      .parent_id = dev::Iec60870ModeDataType,
      .reference_type_id = {scada::id::HasProperty,
                            scada::NamespaceIndexes::NS0},
      .attributes = scada::NodeAttributes{
          .browse_name = "EnumStrings",
          .display_name = u"EnumStrings",
          .data_type = {scada::id::LocalizedText, scada::NamespaceIndexes::NS0},
          .value = scada::Variant{std::vector<scada::LocalizedText>{
              u"Polling", u"Retransmission", u"Listening"}}}});

  // Iec60870LinkType : LinkType, with its Mode property declaration.
  factory.CreateNode(scada::NodeState{
      .node_id = dev::Iec60870LinkType,
      .node_class = scada::NodeClass::ObjectType,
      .parent_id = dev::LinkType,
      .reference_type_id = {scada::id::HasSubtype,
                            scada::NamespaceIndexes::NS0},
      .attributes =
          scada::NodeAttributes{.browse_name = "Iec60870LinkType",
                                .display_name = u"Направление МЭК-60870"},
      .supertype_id = dev::LinkType});
  factory.CreateNode(scada::NodeState{
      .node_id = dev::Iec60870LinkType_Mode,
      .node_class = scada::NodeClass::Variable,
      .type_definition_id = {scada::id::PropertyType,
                             scada::NamespaceIndexes::NS0},
      .parent_id = dev::Iec60870LinkType,
      .reference_type_id = {scada::id::HasProperty,
                            scada::NamespaceIndexes::NS0},
      .attributes =
          scada::NodeAttributes{.browse_name = "Mode",
                                .display_name = u"Режим",
                                .data_type = dev::Iec60870ModeDataType}});

  // Iec60870DeviceType : DeviceType.
  factory.CreateNode(scada::NodeState{
      .node_id = dev::Iec60870DeviceType,
      .node_class = scada::NodeClass::ObjectType,
      .parent_id = dev::DeviceType,
      .reference_type_id = {scada::id::HasSubtype,
                            scada::NamespaceIndexes::NS0},
      .attributes =
          scada::NodeAttributes{.browse_name = "Iec60870DeviceType",
                                .display_name = u"Устройство МЭК-60870"},
      .supertype_id = dev::DeviceType});
}

}  // namespace

class PropertyDefsTest : public Test {
 protected:
  PropertyDefsTest();

  NodeRef CreateDataItem(std::string_view channel_path);

  scada_test::ScadaTestAddressSpace address_space;
  GenericNodeFactory node_factory{address_space};

  // StaticNodeService is a *snapshot* of the address space, not a live view, so
  // anything created after it is built stays invisible. This fixture (and
  // CreateDataItem) add nodes after construction, so re-sync before each
  // lookup. Re-syncing is cheap and idempotent: Add() uses try_emplace, so
  // already known nodes are skipped and only new ones are picked up.
  std::shared_ptr<StaticNodeService> node_service =
      std::make_shared<StaticNodeService>();

  void SyncNodeService() {
    node_service->AddAll(scada::MakeNodeStates(address_space));
  }

  TestExecutor executor;
  StrictMock<MockTaskManager> task_manager;
  StrictMock<MockDialogService> dialog_service;
  PropertyContext property_context{executor, *node_service, task_manager,
                                   dialog_service};

  ChannelPropertyDefinition channel_property_definition{"Title", true};

  inline static const scada::NodeId data_item_id{1, 1};
  inline static const scada::NodeId data_group_id{2, 1};
  inline static const scada::NodeId link_id{
      1, scada::NamespaceIndexes::IEC60870_LINK};
  inline static const scada::NodeId device_id{
      1, scada::NamespaceIndexes::IEC60870_DEVICE};
  inline static const char16_t kLinkDisplayName[] = u"LinkDisplayName";
  inline static const char16_t kDeviceDisplayName[] = u"DeviceDisplayName";
};

PropertyDefsTest::PropertyDefsTest() {
  AddIec60870TestTypes(address_space);

  // Create Link.
  node_factory.CreateNode(scada::NodeState{
      .node_id = link_id,
      .node_class = scada::NodeClass::Object,
      .type_definition_id = scada::devices::id::Iec60870LinkType,
      .parent_id = scada::devices::id::Devices,
      .reference_type_id = scada::id::Organizes,
      .attributes = scada::NodeAttributes{.display_name = kLinkDisplayName},
      .properties = scada::NodeProperties{
          {scada::devices::id::Iec60870LinkType_Mode, scada::Variant{0}}}});

  // Create Device.
  node_factory.CreateNode(scada::NodeState{
      .node_id = device_id,
      .node_class = scada::NodeClass::Object,
      .type_definition_id = scada::devices::id::Iec60870DeviceType,
      .parent_id = link_id,
      .reference_type_id = scada::id::Organizes,
      .attributes = scada::NodeAttributes{.display_name = kDeviceDisplayName}});

  // Create Data Group.
  {
    auto [status, node_ptr] = node_factory.CreateNode(scada::NodeState{
        .node_id = data_group_id,
        .node_class = scada::NodeClass::Object,
        .type_definition_id = scada::data_items::id::DataGroupType,
        .parent_id = scada::data_items::id::DataItems,
        .reference_type_id = scada::id::Organizes});
    scada::base::Check(status);
    scada::base::Check(node_ptr);

    scada::AddReference(address_space, scada::data_items::id::HasDevice,
                        data_group_id, device_id);
  }

  SyncNodeService();
}

NodeRef PropertyDefsTest::CreateDataItem(std::string_view channel_path) {
  auto [status, node_ptr] = node_factory.CreateNode(scada::NodeState{
      .node_id = data_item_id,
      .node_class = scada::NodeClass::Variable,
      .type_definition_id = scada::data_items::id::DiscreteItemType,
      .parent_id = data_group_id,
      .reference_type_id = scada::id::Organizes});
  scada::base::Check(status);
  scada::base::Check(node_ptr);

  scada::SetPropertyValue(*node_ptr, scada::data_items::id::DataItemType_Input1,
                          scada::String{channel_path});

  SyncNodeService();
  return node_service->GetNode(data_item_id);
}

TEST_F(PropertyDefsTest, GetText_Device) {
  auto data_item_node = CreateDataItem(
      MakeNodeIdFormula(MakeNestedNodeId(device_id, "device.channel.path")));

  EXPECT_EQ(u16format(L"{} : {}", kLinkDisplayName, kDeviceDisplayName),
            channel_property_definition.GetText(
                property_context, data_item_node,
                scada::data_items::id::DataItemType_Input1));
}

TEST_F(PropertyDefsTest, GetText_GroupDevice) {
  auto data_item_node = CreateDataItem("GROUP_DEVICE!device.channel.path");

  EXPECT_EQ(ChannelPropertyDefinition::kParentGroupDevice,
            channel_property_definition.GetText(
                property_context, data_item_node,
                scada::data_items::id::DataItemType_Input1));
}

TEST_F(PropertyDefsTest, Enum) {
  auto mode_prop_def =
      node_service->GetNode(scada::devices::id::Iec60870LinkType_Mode);
  auto mode_data_type = mode_prop_def.data_type();
  ASSERT_TRUE(IsSubtypeOf(mode_data_type, scada::id::Enumeration));

  auto link = node_service->GetNode(link_id);
  auto* prop_def = PropertyService{}.GetPropertyDef(mode_prop_def);
  ASSERT_TRUE(prop_def);
  EXPECT_EQ(u"Polling",
            prop_def->GetText(property_context, link, mode_prop_def.node_id()));
}

// «Права» (UserType.AccessRights) grants nothing since roles became the
// authorization model, so the client must not offer it as an editable
// property — an administrator entering 3 got an account that could only look
// (backlog 937). Another Int32 declaration on the same type is still shown, so
// the test pins the exclusion rather than the data type.
TEST_F(PropertyDefsTest, AccessRightsIsNotOffered) {
  for (const scada::NodeId& prop_decl_id :
       {scada::NodeId{scada::security::id::UserType_AccessRights},
        scada::NodeId{9999, scada::security::id::UserType.namespace_index()}}) {
    node_factory.CreateNode(scada::NodeState{
        .node_id = prop_decl_id,
        .node_class = scada::NodeClass::Variable,
        .type_definition_id = {scada::id::PropertyType,
                               scada::NamespaceIndexes::NS0},
        .parent_id = scada::devices::id::Iec60870DeviceType,
        .reference_type_id = {scada::id::HasProperty,
                              scada::NamespaceIndexes::NS0},
        .attributes = scada::NodeAttributes{
            .browse_name = "Int32Property",
            .display_name = u"Int32Property",
            .data_type = {scada::id::Int32, scada::NamespaceIndexes::NS0}}});
  }
  SyncNodeService();

  PropertyService property_service;
  EXPECT_EQ(property_service.GetPropertyDef(node_service->GetNode(
                scada::security::id::UserType_AccessRights)),
            nullptr);
  EXPECT_NE(property_service.GetPropertyDef(node_service->GetNode(scada::NodeId{
                9999, scada::security::id::UserType.namespace_index()})),
            nullptr);
}

// A time is shown and never offered for editing. It used to have no definition,
// which left its column out of every table.
TEST_F(PropertyDefsTest, DateTimeIsShownAndNotEdited) {
  const scada::NodeId prop_decl_id{
      9998, scada::devices::id::Iec60870LinkType.namespace_index()};
  node_factory.CreateNode(scada::NodeState{
      .node_id = prop_decl_id,
      .node_class = scada::NodeClass::Variable,
      .type_definition_id = scada::id::PropertyType,
      .parent_id = scada::devices::id::Iec60870LinkType,
      .reference_type_id = scada::id::HasProperty,
      .attributes = scada::NodeAttributes{.browse_name = "LastRun",
                                          .display_name = u"LastRun",
                                          .data_type = scada::id::DateTime}});
  const scada::NodeId link_id{9997, scada::NamespaceIndexes::IEC60870_LINK};
  const scada::Time time = scada::Now();
  node_factory.CreateNode(scada::NodeState{
      .node_id = link_id,
      .node_class = scada::NodeClass::Object,
      .type_definition_id = scada::devices::id::Iec60870LinkType,
      .parent_id = scada::devices::id::Devices,
      .reference_type_id = scada::id::Organizes,
      .attributes = scada::NodeAttributes{.browse_name = "Link"},
      .properties = {{prop_decl_id, scada::Variant{time}}}});
  SyncNodeService();

  const PropertyDefinition* prop_def =
      PropertyService{}.GetPropertyDef(node_service->GetNode(prop_decl_id));
  ASSERT_TRUE(prop_def);
  const NodeRef link = node_service->GetNode(link_id);
  EXPECT_EQ(prop_def->GetText(property_context, link, prop_decl_id),
            UtfConvert<char16_t>(
                FormatTime(time, TIME_FORMAT_DATE | TIME_FORMAT_TIME)));
  EXPECT_EQ(prop_def->GetPropertyEditor(property_context, link, prop_decl_id)
                .editor_type,
            scada::aui::EditData::EditorType::NONE);
}

// The name of a unit goes back in the language it was shown in: without one the
// server would take the English name for the Russian.
TEST_F(PropertyDefsTest, EditedUnitKeepsItsLanguage) {
  const scada::NodeId& unit =
      scada::data_items::id::AnalogItemType_EngineeringUnits;
  const auto create = [&](unsigned number, scada::LocalizedText text) {
    const scada::NodeId node_id{number, data_item_id.namespace_index()};
    node_factory.CreateNode(scada::NodeState{
        .node_id = node_id,
        .node_class = scada::NodeClass::Variable,
        .type_definition_id = scada::data_items::id::AnalogItemType,
        .parent_id = data_group_id,
        .reference_type_id = scada::id::Organizes,
        .properties = {{unit, scada::Variant{std::move(text)}}}});
    SyncNodeService();
    return node_service->GetNode(node_id);
  };
  const auto expect_write = [&](const NodeRef& node,
                                scada::LocalizedText expected) {
    EXPECT_CALL(
        task_manager,
        PostUpdateTask(node.node_id(), _,
                       ElementsAre(Pair(unit, scada::Variant{expected}))));
    SetTextHelper(property_context, node, unit, expected.text);
  };

  expect_write(create(101, {"en", u"kW"}), {"en", u"MW"});
  expect_write(create(102, scada::LocalizedText{u"кВт"}),
               scada::LocalizedText{u"МВт"});
}

TEST_F(PropertyDefsTest, GetChildPropertyDefsAsync_ReturnsChildTypeProperties) {
  CreateDataItem("GROUP_DEVICE!device.channel.path");

  PropertyService property_service;
  TestExecutor executor;
  auto property_defs = WaitAwaitable(
      executor, property_service.GetChildPropertyDefsAsync(
                    executor, node_service->GetNode(data_group_id)));

  const auto has_input1 =
      std::ranges::any_of(property_defs, [](const auto& property_def) {
        return property_def.first.node_id() ==
               scada::data_items::id::DataItemType_Input1;
      });
  EXPECT_TRUE(has_input1);
}

TEST_F(PropertyDefsTest, DeviceChoiceHandler_LoadsChoicesFromCoroutine) {
  CreateDataItem("GROUP_DEVICE!device.channel.path");

  auto editor = channel_property_definition.GetPropertyEditor(
      property_context, node_service->GetNode(data_item_id),
      scada::data_items::id::DataItemType_Input1);
  ASSERT_TRUE(editor.async_choice_handler);

  std::vector<std::u16string> choices;
  bool completed = false;
  editor.async_choice_handler(
      [&](const std::vector<std::u16string>& batch, bool last) {
        choices.insert(choices.end(), batch.begin(), batch.end());
        completed = last;
      });
  Drain(executor);

  EXPECT_TRUE(completed);
  EXPECT_THAT(choices, IsSupersetOf({ChoiceNone(),
                                     u16format(L"{} : {}", kLinkDisplayName,
                                               kDeviceDisplayName)}));
}

namespace {

// Answers one source string, the way the installed Russian catalog would.
class OneEntryTranslator final : public QTranslator {
 public:
  QString translate(const char* context,
                    const char* source_text,
                    const char* disambiguation,
                    int n) const override {
    return std::string_view{source_text} == "Device (backup)"
               ? QStringLiteral("Устройство (резерв)")
               : QString{};
  }
};

// The definitions are namespace-scope constants, built before any catalog is
// installed; a title composed then stayed English in the Russian client
// (backlog 916). It must be translated when it is read.
TEST_F(PropertyDefsTest, ChannelTitleIsTranslatedWhenRead) {
  AppEnvironment app_env;
  ChannelPropertyDefinition definition{"Device (backup)", /*device=*/true};

  OneEntryTranslator translator;
  QCoreApplication::installTranslator(&translator);
  const std::u16string title = definition.GetTitle(property_context, {});
  QCoreApplication::removeTranslator(&translator);

  EXPECT_EQ(title, u"Устройство (резерв)");
}

// The server names the state of a running report in one invariant word. Reasons
// of a failure come in words of its own and are shown as they are.
TEST_F(PropertyDefsTest, RunningReportIsNamedInTheOperatorsWords) {
  EXPECT_EQ(LiveValuePropertyDefinition::FormatValue(scada::String{"Running"}),
            u"Being built");
  EXPECT_EQ(
      LiveValuePropertyDefinition::FormatValue(scada::String{"No archive"}),
      u"No archive");
}

}  // namespace
