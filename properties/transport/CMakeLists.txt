client_module(client_properties_transport)

client_module_link_libraries(client_properties_transport PUBLIC
  aui
  client_include_roots
  transport
)

# Qt.

target_sources(client_properties_transport_qt PRIVATE
  "qt/transport_dialog.ui"
)
