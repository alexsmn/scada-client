#include "display_view/display_live_data.h"

#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "common/aliases_mock.h"
#include "common/variable_handle.h"
#include "events/node_event_provider_mock.h"
#include "node_service/static/static_node_service.h"
#include "scada/attribute_service.h"
#include "scada/monitored_item_service_mock.h"
#include "scada/standard_node_ids.h"
#include "timed_data/timed_data_service_fake.h"
#include "timed_data/timed_data_service_impl.h"
#include "timed_data/timed_data_service_mock.h"
#include "timed_data/timed_data_spec.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <chrono>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace {

using testing::Return;

// What a schematic's value field is sent when there is nothing to show. It
// must never be empty: an empty text left the runtime to keep whatever the
// field last showed, which for a field that never got a reading is the
// designer's saved number (backlog 1005).

TEST(DisplayLiveDataTest, AnUnconnectedSourceReadsAsBadWithTheMark) {
  const TimedDataSpec spec;
  const DisplayDataSourceReading reading =
      DisplayLiveData::MakeReading("TIT_U", spec);

  EXPECT_EQ(reading.data_source, "TIT_U");
  EXPECT_FALSE(reading.value.has_value());
  EXPECT_EQ(reading.text, "?");
  EXPECT_NE(reading.quality, 0);
}

TEST(DisplayLiveDataTest, AConnectedSourceWithNoValueYetShowsTheMark) {
  testing::NiceMock<MockTimedDataService> service;
  TimedDataSpec spec;
  spec.Connect(service, "TIT_U");
  ASSERT_TRUE(spec.connected());
  ON_CALL(*service.default_timed_data_, GetDataValue())
      .WillByDefault(Return(scada::DataValue{}));

  const DisplayDataSourceReading reading =
      DisplayLiveData::MakeReading("TIT_U", spec);

  EXPECT_FALSE(reading.value.has_value());
  EXPECT_EQ(reading.text, "?");
  EXPECT_TRUE(reading.state.empty());
}

TEST(DisplayLiveDataTest, AValueIsSentAsANumberAndText) {
  testing::NiceMock<MockTimedDataService> service;
  TimedDataSpec spec;
  spec.Connect(service, "TIT_U");
  scada::DataValue value;
  value.value = 12.5;
  ON_CALL(*service.default_timed_data_, GetDataValue())
      .WillByDefault(Return(value));

  const DisplayDataSourceReading reading =
      DisplayLiveData::MakeReading("TIT_U", spec);

  ASSERT_TRUE(reading.value.has_value());
  EXPECT_DOUBLE_EQ(*reading.value, 12.5);
  EXPECT_FALSE(reading.text.empty());
  EXPECT_NE(reading.text, "?");
  EXPECT_EQ(reading.quality, 0);
}

// What a Vidicon schematic's formulas ask about a tag beside its value.
TEST(DisplayLiveDataTest, AReadingSaysWhenItWasTakenAndOfWhat) {
  testing::NiceMock<MockTimedDataService> service;
  TimedDataSpec spec;
  spec.Connect(service, "TIT_U");
  scada::DataValue value;
  value.value = 12.5;
  value.source_timestamp =
      scada::Time{std::chrono::milliseconds{1'798'376'709'250}};
  ON_CALL(*service.default_timed_data_, GetDataValue())
      .WillByDefault(Return(value));
  ON_CALL(*service.default_timed_data_, GetTitle())
      .WillByDefault(Return(scada::LocalizedText{u"Phase A current"}));

  DisplayDataSourceReading reading =
      DisplayLiveData::MakeReading("TIT_U", spec);
  EXPECT_EQ(reading.timestamp, std::chrono::milliseconds{1'798'376'709'250});
  EXPECT_EQ(reading.description, "Phase A current");
  // The mock is no analog item, so it has no units, and none are made up.
  EXPECT_EQ(reading.units, "");

  value.source_timestamp = scada::kNullTime;
  ON_CALL(*service.default_timed_data_, GetDataValue())
      .WillByDefault(Return(value));
  reading = DisplayLiveData::MakeReading("TIT_U", spec);
  EXPECT_FALSE(reading.timestamp.has_value());
}

TEST(DisplayLiveDataTest, AnAlarmTagNamesTheObjectItWatches) {
  EXPECT_EQ(DisplayAlarmTagObject("{AE:Phase.A}"), "{Phase.A}");
  EXPECT_EQ(DisplayAlarmTagObject(R"({\\host\AE:Phase.A})"),
            R"({\\host\Phase.A})");
  for (const char* other : {"", "{", "{Phase.A}", "AE:Phase.A", "{Phase.AE:}",
                            R"({\\host)", R"({\\host\Phase.A})"}) {
    EXPECT_FALSE(DisplayAlarmTagObject(other).has_value()) << other;
  }
}

// Only the server's table of short names tells it from a tag of a value.
TEST(DisplayLiveDataTest, AShortNameMayStandForAnAlarmServer) {
  const std::string alarm = "{[Alarms]PS1.Q1}";
  const std::string value = "{[Link]PS1.Q1}";
  FakeTimedDataService service;
  for (const std::string& source : {alarm, value})
    service.AddTimedData(source);
  service.expanded = {{alarm, R"({AE:Demo.IEC104AE.1\PS1.Q1})"},
                      {value, R"({Demo.IEC104.3\PS1.Q1})"}};

  std::map<std::string, DisplayDataSourceReading> readings;
  DisplayLiveData live_data{service, std::vector{alarm, value},
                            [&](const DisplayDataSourceReading& reading) {
                              readings[reading.data_source] = reading;
                            }};

  EXPECT_EQ(readings[alarm].text, "0");
  EXPECT_EQ(readings[value].text, "?");
}

// The drawing would otherwise keep the alarm it was saved with, and blink.
TEST(DisplayLiveDataTest, AShortNamesAlarmNobodyFindsIsOffAndBad) {
  const std::string alarm = "{[Alarms]PS1.Q1}";
  const std::string value = "{[Link]PS1.Q1}";
  FakeTimedDataService service;
  service.expanded = {{alarm, R"({AE:Demo.IEC104AE.1\PS1.Q1})"},
                      {value, R"({Demo.IEC104.3\PS1.Q1})"}};

  std::map<std::string, DisplayDataSourceReading> readings;
  DisplayLiveData live_data{service, std::vector{alarm, value},
                            [&](const DisplayDataSourceReading& reading) {
                              readings[reading.data_source] = reading;
                            }};

  EXPECT_EQ(readings[alarm].value, 0.0);
  EXPECT_EQ(readings[alarm].text, "?");
  EXPECT_NE(readings[alarm].quality, 0);
  EXPECT_EQ(readings[value].value, std::nullopt);
}

TEST(DisplayLiveDataTest, AFormulaIsNoAlarmTag) {
  EXPECT_TRUE(DisplayAlarmTagObject("{AE:Phase.A}"));
  EXPECT_FALSE(DisplayAlarmTagObject("{AE:Phase.A} + {Phase.B}"));
}

// An open display keeps the object it found, and so what it reads of it.
TEST(DisplayLiveDataTest, AnEditedShortNameDoesNotChangeAnOpenAlarmTag) {
  const std::string alarm = "{[Alarms]PS1.Q1}";
  const scada::NodeId node_id{1, 1};
  StaticNodeService node_service;
  node_service.Add({.node_id = node_id,
                    .node_class = scada::NodeClass::Variable,
                    .type_definition_id = scada::id::BaseVariableType});
  FakeTimedDataService service;
  const std::shared_ptr<FakeTimedData> object = service.AddTimedData(alarm);
  object->node = node_service.GetNode(node_id);
  object->alerting = true;
  service.expanded = {{alarm, R"({ae:Demo.IEC104AE.1\PS1.Q1})"}};

  DisplayLiveData live_data{service, std::vector{alarm},
                            [](const DisplayDataSourceReading&) {}};
  EXPECT_THAT(live_data.AlertingDataSources(), testing::IsEmpty());

  service.expanded = {{alarm, R"({Demo.IEC104.3\PS1.Q1})"}};
  EXPECT_THAT(live_data.AlertingDataSources(), testing::IsEmpty());
}

// Its own reading may be bad or missing; whether it alarms is still known.
TEST(DisplayLiveDataTest, AnAlarmTagReadsOneWhileTheAlarmIsUnacknowledged) {
  DisplayDataSourceReading object{.data_source = "{AE:Phase.A}",
                                  .value = 12.5,
                                  .text = "12.5?",
                                  .quality = -1,
                                  .alerting = true};
  DisplayDataSourceReading reading = DisplayLiveData::MakeAlarmReading(object);
  EXPECT_EQ(reading.data_source, "{AE:Phase.A}");
  EXPECT_EQ(reading.value, 1.0);
  EXPECT_EQ(reading.quality, 0);
  EXPECT_FALSE(reading.alerting);

  object.alerting = false;
  EXPECT_EQ(DisplayLiveData::MakeAlarmReading(object).value, 0.0);
}

// A schematic bound to a third-party server's node by namespace URI, as the
// Designer writes it, gets that node's live value through the real formula
// service: what a display opened on a foreign server shows
// (docs/product/foreign-node-references.md, phase 4). The index the
// connection gave the namespace is its own and appears nowhere in the binding.
class DisplayLiveDataForeignServerTest : public testing::Test {
 protected:
  DisplayLiveDataForeignServerTest() {
    node_service_.Add({.node_id = kPlantNodeId,
                       .node_class = scada::NodeClass::Variable,
                       .type_definition_id = scada::id::BaseVariableType});
    ON_CALL(monitored_item_service_,
            CreateMonitoredItem(testing::_, testing::_))
        .WillByDefault(Return(nullptr));
    ON_CALL(monitored_item_service_,
            CreateMonitoredItem(
                testing::FieldsAre(kPlantNodeId, scada::AttributeId::Value),
                testing::_))
        .WillByDefault(
            Return(scada::CreateMonitoredVariable(plant_value_variable_)));
  }

  static constexpr scada::NamespaceIndex kPlantNamespaceIndex = 200;
  inline static const scada::NodeId kPlantNodeId{
      std::string{"Plant.Temperature"}, kPlantNamespaceIndex};
  inline static const std::string kBinding =
      "{nsu=urn:plant;s=Plant.Temperature}";

  static std::optional<scada::NamespaceIndex> PlantNamespaceIndex(
      std::string_view uri) {
    if (uri == "urn:plant")
      return kPlantNamespaceIndex;
    return std::nullopt;
  }

  TestExecutor executor_;
  // Strict: a binding by URI must never be taken for an alias, which a foreign
  // server has no folder for.
  testing::StrictMock<MockAliasResolver> alias_resolver_;
  testing::NiceMock<scada::MockMonitoredItemService> monitored_item_service_;
  testing::NiceMock<MockNodeEventProvider> node_event_provider_;
  StaticNodeService node_service_{
      {.monitored_item_service = &monitored_item_service_,
       .monitored_item_executor = executor_}};
  TimedDataServiceImpl timed_data_service_{
      TimedDataContext{.executor_ = executor_,
                       .alias_resolver_ = alias_resolver_.AsStdFunction(),
                       .node_service_ = node_service_,
                       .node_event_provider_ = node_event_provider_,
                       .namespace_index_for_uri_ = PlantNamespaceIndex}};
  const std::shared_ptr<scada::VariableHandle> plant_value_variable_ =
      std::make_shared<scada::VariableHandle>();
};

TEST_F(DisplayLiveDataForeignServerTest, ABindingByUriShowsTheLiveValue) {
  plant_value_variable_->ForwardData(scada::MakeReadResult(42.5));

  std::vector<DisplayDataSourceReading> readings;
  const std::vector<std::string> sources{kBinding};
  DisplayLiveData live_data{timed_data_service_, sources,
                            [&](const DisplayDataSourceReading& reading) {
                              readings.push_back(reading);
                            }};
  Drain(executor_);

  ASSERT_FALSE(readings.empty());
  const DisplayDataSourceReading& last = readings.back();
  EXPECT_EQ(last.data_source, kBinding);
  ASSERT_TRUE(last.value.has_value());
  EXPECT_DOUBLE_EQ(*last.value, 42.5);
  EXPECT_EQ(last.quality, 0);
  // A click on the shape selects the node the binding names.
  EXPECT_EQ(live_data.FindDataSourceForNode(kPlantNodeId), kBinding);
}

}  // namespace
