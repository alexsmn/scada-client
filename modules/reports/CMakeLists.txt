client_component_module(client_component_reports)

if(TARGET client_component_reports_qt)
  target_link_libraries(client_component_reports_qt PRIVATE
    client_component_summary_qt
    client_ui_common_qt
  )
endif()

if(TARGET client_component_reports_qt_unittests)
  target_link_libraries(client_component_reports_qt_unittests PRIVATE
    address_space
    node_service
  )
endif()
