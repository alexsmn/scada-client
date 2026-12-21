#include "faceplate/faceplate_lookup.h"

#include "common/test/scoped_temp_dir.h"
#include "model/data_items_node_ids.h"
#include "model/node_id_util.h"
#include "node_service/test/fake_node_service.h"

#include <gtest/gtest.h>

#include <fstream>

namespace {

constexpr scada::NodeId kObject{3, 1};
constexpr scada::NodeId kAlias{4, 1};

void Touch(const std::filesystem::path& path) {
  std::ofstream{path} << "";
}

TEST(FindFaceplateFileTest, FindsTheTypesFile) {
  scada::ScopedTempDir dir{"faceplate_lookup"};
  Touch(dir.path() / "Pump.vds");

  EXPECT_EQ(FindFaceplateFile(dir.path(), "Pump"), dir.path() / "Pump.vds");
  EXPECT_FALSE(FindFaceplateFile(dir.path(), "Valve"));
}

// A type's browse name is configuration: one that could leave the folder
// finds nothing.
TEST(FindFaceplateFileTest, ANameThatIsAPathFindsNothing) {
  scada::ScopedTempDir dir{"faceplate_lookup"};
  std::filesystem::create_directory(dir.path() / "sub");
  Touch(dir.path() / "sub" / "Pump.vds");
  Touch(dir.path() / "..vds");

  EXPECT_FALSE(FindFaceplateFile(dir.path(), ""));
  EXPECT_FALSE(FindFaceplateFile(dir.path(), "."));
  EXPECT_FALSE(FindFaceplateFile(dir.path(), "sub/Pump"));
  EXPECT_FALSE(FindFaceplateFile(dir.path(), "sub\\Pump"));
  EXPECT_FALSE(FindFaceplateFile(dir.path() / "sub", "../sub/Pump"));
}

TEST(FaceplateParameterValueTest, IsTheObjectsAlias) {
  FakeNodeService node_service;
  node_service.Add(scada::NodeState{.node_id = kObject});
  node_service.Add(scada::NodeState{
      .node_id = kAlias,
      .attributes = {.browse_name = scada::QualifiedName{"PS12.Pump3"}},
      .references = {{scada::data_items::id::AliasOf, true, kObject}}});

  EXPECT_EQ(FaceplateParameterValue(node_service.GetNode(kObject)),
            "PS12.Pump3");
}

TEST(FaceplateParameterValueTest, IsTheNodeIdWithoutAnAlias) {
  FakeNodeService node_service;
  node_service.Add(scada::NodeState{.node_id = kObject});

  const std::string value =
      FaceplateParameterValue(node_service.GetNode(kObject));
  EXPECT_FALSE(value.empty());
  EXPECT_EQ(value, scada::NodeIdToStoredString(kObject,
                                               scada::NamespaceUriForIndex{}));
}

}  // namespace
