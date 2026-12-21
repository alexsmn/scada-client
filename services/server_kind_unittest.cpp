#include "services/server_kind.h"

#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "model/data_items_node_ids.h"
#include "model/devices_node_ids.h"
#include "scada/attribute_service.h"
#include "scada/session_service_mock.h"
#include "scada/standard_node_ids.h"
#include "scada/view_service.h"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace {

using scada::model::ServerKind;

// Answers every Read with one fixed DataValue, or a whole-call failure, and
// records the node and the trace id it was asked with.
class FixedAttributeService final : public scada::AttributeService {
 public:
  scada::CoStatusOr<std::vector<scada::DataValue>> Read(
      scada::ServiceContext context,
      std::vector<scada::ReadValueId> inputs) override {
    read_trace_ids.push_back(context.trace_id());
    for (const scada::ReadValueId& input : inputs)
      read_node_ids.push_back(input.node_id);
    return Answer(call_status, value, inputs.size());
  }

  scada::CoStatusOr<std::vector<scada::StatusCode>> Write(
      scada::ServiceContext,
      std::vector<scada::WriteValue>) override {
    return Fail();
  }

  std::optional<scada::Status> call_status;
  scada::DataValue value;
  std::vector<scada::NodeId> read_node_ids;
  std::vector<std::string> read_trace_ids;

 private:
  static scada::CoStatusOr<std::vector<scada::DataValue>> Answer(
      std::optional<scada::Status> call_status,
      scada::DataValue value,
      size_t count) {
    if (call_status)
      co_return *call_status;
    co_return std::vector<scada::DataValue>(count, value);
  }

  static scada::CoStatusOr<std::vector<scada::StatusCode>> Fail() {
    co_return scada::Status{scada::StatusCode::Bad};
  }
};

// Answers every Browse with one fixed result, or a whole-call failure, and
// records what it was asked to browse.
class FixedViewService final : public scada::ViewService {
 public:
  scada::CoStatusOr<std::vector<scada::BrowseResult>> Browse(
      scada::ServiceContext,
      std::vector<scada::BrowseDescription> inputs) override {
    browsed.insert(browsed.end(), inputs.begin(), inputs.end());
    return Answer(call_status, result, inputs.size());
  }

  scada::CoStatusOr<std::vector<scada::BrowsePathResult>> TranslateBrowsePaths(
      scada::ServiceContext,
      std::vector<scada::BrowsePath> inputs) override {
    return NoPaths(inputs.size());
  }

  // Puts these nodes under ObjectsFolder.
  void Organize(std::vector<scada::NodeId> children) {
    result = {};
    for (scada::NodeId& child : children) {
      result.references.push_back(
          {.reference_type_id = scada::NodeId{scada::id::Organizes},
           .forward = true,
           .node_id = std::move(child)});
    }
  }

  std::optional<scada::Status> call_status;
  scada::BrowseResult result;
  std::vector<scada::BrowseDescription> browsed;

 private:
  static scada::CoStatusOr<std::vector<scada::BrowseResult>> Answer(
      std::optional<scada::Status> call_status,
      scada::BrowseResult result,
      size_t count) {
    if (call_status)
      co_return *call_status;
    co_return std::vector<scada::BrowseResult>(count, result);
  }

  static scada::CoStatusOr<std::vector<scada::BrowsePathResult>> NoPaths(
      size_t count) {
    co_return std::vector<scada::BrowsePathResult>(count);
  }
};

constexpr char kScadaUri[] = "http://telecontrol.ru/opcua/scada";

class ServerKindTest : public ::testing::Test {
 protected:
  ServerKindTest() {
    // A tier of ours, unless a test says otherwise.
    views_->Organize(
        {scada::data_items::id::DataItems, scada::devices::id::Devices});
  }

  ServerKind Probe() {
    return WaitAwaitable(executor_, ReadServerKind(attributes_, views_));
  }

  void Publish(std::vector<scada::String> uris) {
    attributes_->value = scada::MakeReadResult(std::move(uris));
  }

  TestExecutor executor_;
  std::shared_ptr<FixedAttributeService> attributes_ =
      std::make_shared<FixedAttributeService>();
  std::shared_ptr<FixedViewService> views_ =
      std::make_shared<FixedViewService>();
};

TEST_F(ServerKindTest, ReadsTheServersNamespaceArray) {
  Publish({"http://opcfoundation.org/UA/"});
  Probe();
  EXPECT_EQ(attributes_->read_node_ids,
            (std::vector<scada::NodeId>{
                scada::NodeId{scada::id::Server_NamespaceArray}}));
}

// The bootstrap's ReadServerKind phase hands its span's context in, so the
// probe nests under that phase in a trace.
TEST_F(ServerKindTest, TheReadCarriesTheCallersContext) {
  constexpr char kTraceParent[] =
      "00-0af7651916cd43dd8448eb211c80319c-b7ad6b7169203331-01";
  Publish({"http://opcfoundation.org/UA/"});
  EXPECT_EQ(WaitAwaitable(executor_,
                          ReadServerKind(attributes_, views_,
                                         scada::ServiceContext{}.with_trace_id(
                                             std::string{kTraceParent}))),
            ServerKind::kForeign);
  EXPECT_EQ(attributes_->read_trace_ids,
            (std::vector<std::string>{kTraceParent}));
}

TEST_F(ServerKindTest, AServerPublishingOurNamespaceIsOurs) {
  Publish({"http://opcfoundation.org/UA/", "urn:host:scada-iec104",
           "http://telecontrol.ru/opcua/scada"});
  EXPECT_EQ(Probe(), ServerKind::kOurs);
}

TEST_F(ServerKindTest, AServerWithoutOurNamespaceIsForeign) {
  Publish({"http://opcfoundation.org/UA/", "urn:open62541.server.application",
           "http://example.com/vendor"});
  EXPECT_EQ(Probe(), ServerKind::kForeign);
  // The namespace settles it; nothing is browsed.
  EXPECT_TRUE(views_->browsed.empty());
}

// The second question is one Browse of ObjectsFolder's hierarchical children.
TEST_F(ServerKindTest, BrowsesObjectsFolderForDataItems) {
  Publish({"http://opcfoundation.org/UA/", kScadaUri});
  EXPECT_EQ(Probe(), ServerKind::kOurs);
  ASSERT_EQ(views_->browsed.size(), 1u);
  EXPECT_EQ(views_->browsed[0].node_id,
            scada::NodeId{scada::id::ObjectsFolder});
  EXPECT_EQ(views_->browsed[0].direction, scada::BrowseDirection::Forward);
  EXPECT_EQ(views_->browsed[0].reference_type_id,
            scada::NodeId{scada::id::HierarchicalReferences});
  EXPECT_TRUE(views_->browsed[0].include_subtypes);
}

// A scada-proxy whose only downstreams are third-party servers publishes our
// namespace (it serves the SCADA types, its users and methods) but hosts no
// DataItems: a gateway, foreign to the Client as it is to the web client
// (docs/product/web-any-server.md, section 2).
TEST_F(ServerKindTest, OurNamespaceWithoutDataItemsIsAGatewayAndForeign) {
  Publish({"http://opcfoundation.org/UA/", "urn:host:scada-proxy", kScadaUri,
           "urn:open62541.server.application"});
  views_->Organize({scada::NodeId{12345, 4}});
  EXPECT_EQ(Probe(), ServerKind::kForeign);

  views_->Organize({});
  EXPECT_EQ(Probe(), ServerKind::kForeign);
}

// A proxy with a tier of ours behind it has the tier's DataItems under Objects
// beside the third-party subtree, and stays ours.
TEST_F(ServerKindTest, AProxyOverOurTiersIsOurs) {
  Publish({"http://opcfoundation.org/UA/", "urn:host:scada-proxy", kScadaUri,
           "urn:open62541.server.application"});
  views_->Organize({scada::NodeId{12345, 4}, scada::data_items::id::DataItems});
  EXPECT_EQ(Probe(), ServerKind::kOurs);
}

// A Browse that cannot answer is no evidence of a gateway: the default stays.
TEST_F(ServerKindTest, AnUnanswerableBrowseDecidesOurs) {
  Publish({"http://opcfoundation.org/UA/", kScadaUri});

  views_->call_status = scada::Status{scada::StatusCode::Bad_Timeout};
  EXPECT_EQ(Probe(), ServerKind::kOurs);

  views_->call_status.reset();
  views_->result = {.status_code = scada::StatusCode::Bad_WrongNodeId};
  EXPECT_EQ(Probe(), ServerKind::kOurs);

  // Only part of the children came back, and DataItems was not among them.
  views_->Organize({scada::devices::id::Devices});
  views_->result.continuation_point = {'\x01'};
  EXPECT_EQ(Probe(), ServerKind::kOurs);
}

// Without a view service the namespace alone decides, as it did before.
TEST_F(ServerKindTest, WithoutAViewServiceTheNamespaceDecides) {
  Publish({"http://opcfoundation.org/UA/", kScadaUri});
  EXPECT_EQ(WaitAwaitable(executor_, ReadServerKind(attributes_, nullptr)),
            ServerKind::kOurs);
}

// Nothing to go on is not evidence of a foreign server: the Client keeps the
// behaviour it had before it asked.
TEST_F(ServerKindTest, AnUnanswerableReadDecidesOurs) {
  attributes_->call_status = scada::Status{scada::StatusCode::Bad_Timeout};
  EXPECT_EQ(Probe(), ServerKind::kOurs);

  attributes_->call_status.reset();
  attributes_->value = scada::MakeReadError(scada::StatusCode::Bad);
  EXPECT_EQ(Probe(), ServerKind::kOurs);

  attributes_->value = scada::MakeReadResult(scada::String{"not an array"});
  EXPECT_EQ(Probe(), ServerKind::kOurs);

  Publish({});
  EXPECT_EQ(Probe(), ServerKind::kOurs);
}

TEST(ServerKindSessionServiceTest, AnswersIsScadaFromTheKindItIsTold) {
  auto inner = std::make_shared<testing::NiceMock<scada::MockSessionService>>();
  ON_CALL(*inner, IsScada()).WillByDefault(testing::Return(false));
  ON_CALL(*inner, GetAccessRights()).WillByDefault(testing::Return(42u));
  ServerKindSessionService session{inner};

  // Before the probe has answered: the behaviour from before it existed.
  EXPECT_TRUE(session.IsScada());

  session.set_server_kind(ServerKind::kForeign);
  EXPECT_FALSE(session.IsScada());

  session.set_server_kind(ServerKind::kOurs);
  EXPECT_TRUE(session.IsScada());

  // Everything else is the wrapped session's.
  EXPECT_EQ(session.GetAccessRights(), 42u);
}

}  // namespace
