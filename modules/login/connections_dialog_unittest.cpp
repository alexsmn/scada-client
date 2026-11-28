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

}  // namespace
