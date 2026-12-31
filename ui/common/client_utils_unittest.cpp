#include "ui/common/client_utils.h"

#include "aui/translation.h"
#include "base/any_executor.h"
#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "common/node_state.h"
#include "node_service/test/fake_node_service.h"
#include "timed_data/timed_data_service_fake.h"
#include "timed_data/timed_data_spec.h"

#include <gmock/gmock.h>

using namespace testing;

TEST(ClientUtilsTest, ExpandGroupItemIdsAsyncRespectsMaxCount) {
  const scada::NodeId root_id{7000, 1};
  const scada::NodeId first_id{7001, 1};
  const scada::NodeId group_id{7002, 1};
  const scada::NodeId second_id{7003, 1};
  const scada::NodeId third_id{7004, 1};

  // root --Organizes--> first
  //      --HasComponent--> group --Organizes--> {second, third}
  FakeNodeService node_service;
  const NodeRef root = node_service.Add(
      {.node_id = root_id, .node_class = scada::NodeClass::Object});
  node_service.Add({.node_id = first_id,
                    .node_class = scada::NodeClass::Variable,
                    .parent_id = root_id,
                    .reference_type_id = scada::id::Organizes});
  node_service.Add({.node_id = group_id,
                    .node_class = scada::NodeClass::Object,
                    .parent_id = root_id,
                    .reference_type_id = scada::id::HasComponent});
  node_service.Add({.node_id = second_id,
                    .node_class = scada::NodeClass::Variable,
                    .parent_id = group_id,
                    .reference_type_id = scada::id::Organizes});
  node_service.Add({.node_id = third_id,
                    .node_class = scada::NodeClass::Variable,
                    .parent_id = group_id,
                    .reference_type_id = scada::id::Organizes});

  TestExecutor executor;
  auto node_ids =
      WaitAwaitable(executor, ExpandGroupItemIdsAsync(executor, root,
                                                      /*max_count=*/2));

  EXPECT_THAT(node_ids, UnorderedElementsAre(first_id, second_id));
}

TEST(ClientUtilsTest, ExpandGroupItemIdsAsyncZeroLimitDoesNotFetch) {
  const scada::NodeId root_id{7100, 1};
  FakeNodeService node_service;
  const NodeRef root = node_service.Add(
      {.node_id = root_id, .node_class = scada::NodeClass::Object});
  node_service.SetFetchStatus(root_id, NodeFetchStatus::None);

  TestExecutor executor;
  auto node_ids =
      WaitAwaitable(executor, ExpandGroupItemIdsAsync(executor, root,
                                                      /*max_count=*/0));

  EXPECT_TRUE(node_ids.empty());
  // A zero limit must not touch the node at all.
  EXPECT_TRUE(node_service.fetch_requests(root_id).empty());
}

// Backlog 137: a value carries bare letters, and only the manual said what they
// mean.
TEST(ClientUtilsTest, TooltipExplainsTheLettersOfTheValue) {
  FakeTimedDataService timed_data_service;
  const auto timed_data = timed_data_service.AddTimedData("TS.1");
  TimedDataSpec spec;
  spec.Connect(timed_data_service, "TS.1");

  timed_data->current.value = 1.0;
  EXPECT_EQ(GetTimedDataTooltipText(spec).find(u'['), std::u16string::npos);

  timed_data->current.qualifier =
      scada::Qualifier{}.set_online(false).set_stale(true);
  const std::u16string text = GetTimedDataTooltipText(spec);
  EXPECT_NE(text.find(u"\n[С]: " + Translate("No connection to the device")),
            std::u16string::npos);
  EXPECT_NE(text.find(u"\n[У]: " + Translate("Stale value")),
            std::u16string::npos);
  EXPECT_EQ(text.find(u"[Р]"), std::u16string::npos);
}

// The named-node lists behind the device pickers sort for display: case-blind
// and alphabet-aware, not by code point (task 716).
TEST(ClientUtilsTest, SortNamedNodesOrdersForDisplay) {
  NamedNodes nodes;
  for (const char16_t* name :
       {u"Яблоко", u"beta", u"Alpha", u"ёлка", u"Ель", u"gamma"}) {
    nodes.emplace_back(name, NodeRef{});
  }

  SortNamedNodes(nodes);

  std::vector<std::u16string> names;
  for (const auto& [name, node] : nodes)
    names.push_back(name);
  EXPECT_THAT(names, ElementsAre(u"Alpha", u"beta", u"gamma", u"Ель", u"ёлка",
                                 u"Яблоко"));
}
