client_module(client_vidicon_display_native CONFIG qt)

client_module_link_libraries(client_vidicon_display_native PUBLIC
  client_controller
  client_display_view
)

client_module_link_libraries(client_vidicon_display_native PRIVATE
  client_display_frame
  # Whether the account may acknowledge an alarm.
  client_events
  client_filesystem
  # What the control window asks of an object.
  client_component_write
  # DisplaySelectionRegistry: where the view publishes the selected element
  # for the status strip (ADR 0012 phase 5).
  client_services
)

# AppEnvironment: the QApplication the view's widgets need.
if(TARGET client_vidicon_display_native_qt_unittests)
  find_package(Qt6 REQUIRED COMPONENTS Test)
  target_link_libraries(client_vidicon_display_native_qt_unittests PRIVATE
    aui_test_qt
    Qt6::Test
  )
endif()
