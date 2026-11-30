#include "modules/login/connections_dialog.h"

#include <gtest/gtest.h>

namespace {

ConnectionDefinition Row(std::string server_uri, std::string endpoint) {
  return {.display_name = u"Plant",
          .server_uri = std::move(server_uri),
          .endpoint = std::move(endpoint)};
}

TEST(ValidateConnectionDefinitionsTest, AcceptsAnEmptyListAndDistinctRows) {
  EXPECT_TRUE(ValidateConnectionDefinitions({}).empty());
  EXPECT_TRUE(ValidateConnectionDefinitions(
                  {Row("urn:a", "opc.tcp://a"), Row("urn:b", "opc.tcp://b")})
                  .empty());
}

TEST(ValidateConnectionDefinitionsTest, RefusesARowWithoutEndpointOrUri) {
  EXPECT_FALSE(ValidateConnectionDefinitions({Row("urn:a", "")}).empty());
  EXPECT_FALSE(ValidateConnectionDefinitions({Row("", "opc.tcp://a")}).empty());
}

TEST(ValidateConnectionDefinitionsTest, RefusesTwoRowsWithOneServerUri) {
  const std::u16string problem = ValidateConnectionDefinitions(
      {Row("urn:a", "opc.tcp://a"), Row("urn:a", "opc.tcp://b")});
  EXPECT_NE(problem.find(u"urn:a"), std::u16string::npos);
}

TEST(ConnectionDefinitionsFileTest, AnExportedListImportsAsItWas) {
  const std::vector<ConnectionDefinition> definitions = {
      Row("urn:a", "opc.tcp://a"),
      {.display_name = u"Plant B",
       .server_uri = "urn:b",
       .endpoint = "opc.tcp://b:4840",
       .security_mode = scada::SessionSecuritySettings::Mode::SignAndEncrypt,
       .user_name = u"operator"}};
  const std::string text = ConnectionDefinitionsToFileText(definitions);
  // One field to a line, for the integrator who reads or diffs the file.
  EXPECT_NE(text.find("\n    \"server_uri\": \"urn:b\""), std::string::npos)
      << text;
  EXPECT_EQ(ConnectionDefinitionsFromFileText(text), definitions);
  EXPECT_EQ(
      ConnectionDefinitionsFromFileText(ConnectionDefinitionsToFileText({})),
      std::vector<ConnectionDefinition>{});
}

TEST(ConnectionDefinitionsFileTest, AFileThatIsNotAListIsRefused) {
  EXPECT_EQ(ConnectionDefinitionsFromFileText("not json ["), std::nullopt);
  EXPECT_EQ(ConnectionDefinitionsFromFileText(R"({"server_uri": "urn:a"})"),
            std::nullopt);
  // An import replaces the list, so one entry that is not a connection
  // refuses the file rather than dropping the row unseen.
  EXPECT_EQ(ConnectionDefinitionsFromFileText(
                R"([42, {"server_uri": "urn:a", "endpoint": "opc.tcp://a"}])"),
            std::nullopt);
  EXPECT_EQ(ConnectionDefinitionsFromFileText(R"([{"name": "no endpoint"}])"),
            std::nullopt);
  const auto empty = ConnectionDefinitionsFromFileText("[]");
  ASSERT_TRUE(empty);
  EXPECT_TRUE(empty->empty());
}

}  // namespace
