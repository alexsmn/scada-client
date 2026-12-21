# The Inspector's Faceplate section (backlog 1205;
# docs/product/faceplates-via-vds-masters.md, P4): the selected object's
# faceplate, a VDS display from the public Faceplates folder, re-pointed at the
# object through display ABI 5 and kept live.
client_module(client_faceplate CONFIG qt)

# Export the modules/ root so consumers can include
# "faceplate/qt/faceplate_selection_panel.h".
client_module_include_directories(client_faceplate PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}/.."
)

client_module_link_libraries(client_faceplate
  PUBLIC
    node_service
  PRIVATE
    aui
    # SelectionPanelRegistry: this module contributes an Inspector section.
    client_controller
    # DisplayWidget and DisplayLiveData.
    client_display_view
    # GetPublicFilePath: the faceplates are public files.
    client_filesystem
    # AliasOf and the stored node-id form.
    scada_model
    timed_data
    Qt6::Widgets
)

if(TARGET client_faceplate_qt_unittests)
  target_link_libraries(client_faceplate_qt_unittests PRIVATE
    aui_qt
    aui_test_qt
    scada_common
    # DisplayRuntime::Get() in the case that needs a runtime.
    client_display_view_qt
  )
  # The pump faceplate fixture is opened by the real runtime when one is
  # found; without it the case that needs one skips.
  target_compile_definitions(client_faceplate_qt_unittests PRIVATE
    SCADA_DISPLAY_RUNTIME_UNDER_TEST="${SCADA_DISPLAY_RUNTIME_LIBRARY}"
    SCADA_DISPLAY_TEST_FACEPLATE="${CMAKE_CURRENT_SOURCE_DIR}/../../tools/screenshot_generator/fixtures/faceplates/Pump.vds"
  )
endif()
