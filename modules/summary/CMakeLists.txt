client_component_module(client_component_summary)

if(TARGET client_component_summary_qt)
  target_link_libraries(client_component_summary_qt PRIVATE
    # The Reports list, opened on a report saved from a Summary.
    client_component_node_table_qt
    client_ui_common_qt
    transport
  )
endif()

if(TARGET client_component_summary_qt_unittests)
  target_link_libraries(client_component_summary_qt_unittests PRIVATE
    client_controller_test_qt
    scada_common
  )
endif()
