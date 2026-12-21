#include "faceplate/qt/faceplate_selection_panel.h"

#include "aui/test/app_environment.h"
#include "common/test/scoped_temp_dir.h"
#include "controller/qt/selection_panel_registry.h"
#include "controller/selection_model.h"
#include "display_view/display_runtime.h"
#include "model/data_items_node_ids.h"
#include "node_service/test/fake_node_service.h"
#include "timed_data/timed_data_service_mock.h"

#include <QWidget>

#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <cstdlib>
#include <filesystem>
#include <memory>

namespace {

// Points the loader at the runtime the configure named, before the first
// DisplayRuntime::Get(), as display_runtime_unittest.cpp does.
class RuntimeUnderTest : public ::testing::Environment {
 public:
  void SetUp() override {
#ifdef SCADA_DISPLAY_RUNTIME_UNDER_TEST
    const char* library = SCADA_DISPLAY_RUNTIME_UNDER_TEST;
    if (!*library)
      return;
#ifdef _WIN32
    _putenv_s("SCADA_DISPLAY_RUNTIME", library);
#else
    ::setenv("SCADA_DISPLAY_RUNTIME", library, /*overwrite=*/1);
#endif
#endif
  }
};

const ::testing::Environment* kRuntimeUnderTest =
    ::testing::AddGlobalTestEnvironment(new RuntimeUnderTest);

using testing::_;

constexpr scada::NodeId kPumpType{2, 1};
constexpr scada::NodeId kPump{3, 1};
constexpr scada::NodeId kAlias{4, 1};
constexpr scada::NodeId kValveType{5, 1};
constexpr scada::NodeId kValve{6, 1};

// The section's object name is persisted in saved page layouts, so it must
// never change once shipped.
TEST(FaceplateSelectionPanelTest, RegistersOneSectionUnderItsName) {
  AppEnvironment app_env;
  SelectionPanelRegistry registry;
  RegisterFaceplateSelectionPanel(registry);
  ASSERT_EQ(registry.factories().size(), 1u);

  std::unique_ptr<SelectionPanel> panel =
      registry.factories().front()(SelectionPanelContext{});
  ASSERT_NE(panel, nullptr);
  EXPECT_EQ(panel->object_name(), "FaceplateDock");
  EXPECT_EQ(panel->title(), u"Faceplate");

  // No selection shows nothing.
  EXPECT_FALSE(panel->ShowSelection(nullptr));
  delete &panel->widget();
}

class FaceplateSelectionPanelFixture : public testing::Test {
 protected:
  FaceplateSelectionPanelFixture() {
    node_service_.Add(scada::NodeState{
        .node_id = kPumpType,
        .node_class = scada::NodeClass::ObjectType,
        .attributes = {.browse_name = scada::QualifiedName{"Pump"}}});
    node_service_.Add(
        scada::NodeState{.node_id = kPump, .type_definition_id = kPumpType});
    node_service_.Add(scada::NodeState{
        .node_id = kAlias,
        .attributes = {.browse_name = scada::QualifiedName{"PS12.Pump3"}},
        .references = {{scada::data_items::id::AliasOf, true, kPump}}});
    node_service_.Add(scada::NodeState{
        .node_id = kValveType,
        .node_class = scada::NodeClass::ObjectType,
        .attributes = {.browse_name = scada::QualifiedName{"Valve"}}});
    node_service_.Add(
        scada::NodeState{.node_id = kValve, .type_definition_id = kValveType});
  }

  AppEnvironment app_env_;
  scada::ScopedTempDir dir_{"faceplate_panel"};
  FakeNodeService node_service_;
  testing::NiceMock<MockTimedDataService> timed_data_service_;
  SelectionModel selection_{{timed_data_service_}};
};

// A type with no faceplate shows none.
TEST_F(FaceplateSelectionPanelFixture, ATypeWithoutAFaceplateShowsNothing) {
  std::unique_ptr<SelectionPanel> panel =
      MakeFaceplateSelectionPanel([this] { return dir_.path(); });
  selection_.SelectNode(node_service_.GetNode(kValve));
  EXPECT_FALSE(panel->ShowSelection(&selection_));
  delete &panel->widget();
}

// The pump's faceplate is shown, pointed at the pump through its alias, and
// subscribed to the address that makes.
TEST_F(FaceplateSelectionPanelFixture, ShowsTheTypesFaceplateForTheObject) {
#ifdef SCADA_DISPLAY_TEST_FACEPLATE
  const std::filesystem::path fixture{SCADA_DISPLAY_TEST_FACEPLATE};
#else
  const std::filesystem::path fixture;
#endif
  if (!DisplayRuntime::Get() || fixture.empty() ||
      !std::filesystem::exists(fixture)) {
    GTEST_SKIP() << "no display runtime or faceplate fixture in this build";
  }
  std::filesystem::copy_file(fixture, dir_.path() / "Pump.vds");

  EXPECT_CALL(timed_data_service_, GetFormulaTimedData("PS12.Pump3.State", _))
      .Times(testing::AtLeast(1));
  EXPECT_CALL(timed_data_service_, GetFormulaTimedData("Pump1.State", _))
      .Times(0);

  std::unique_ptr<SelectionPanel> panel =
      MakeFaceplateSelectionPanel([this] { return dir_.path(); });
  selection_.SelectNode(node_service_.GetNode(kPump));
  EXPECT_TRUE(panel->ShowSelection(&selection_));
  // The same selection again keeps what is shown.
  EXPECT_TRUE(panel->ShowSelection(&selection_));

  selection_.SelectNode(node_service_.GetNode(kValve));
  EXPECT_FALSE(panel->ShowSelection(&selection_));
  delete &panel->widget();
}

}  // namespace
