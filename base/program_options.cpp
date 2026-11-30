#include "base/program_options.h"

#include <string>
#include <string_view>

namespace client {

namespace {
boost::program_options::variables_map& GetVariablesMap() {
  static boost::program_options::variables_map vm;
  return vm;
}
}  // namespace

void InitProgramOptions(int argc, char* argv[]) {
  namespace po = boost::program_options;

  po::options_description desc;
  desc.add_options()("debug", "Enable debug mode")(
      // No longer gates anything: Excel export is offered wherever Excel is
      // registered (backlog 873). Still accepted so an old shortcut starts.
      "excel", "Accepted for compatibility; has no effect")(
      "locale", po::value<std::string>(),
      "Application locale; a language chosen in Settings takes precedence")(
      "verbose-logging", "Enable verbose logging")(
      "log-service-read", "Log service read operations")(
      "log-service-browse", "Log service browse operations")(
      "log-service-history", "Log service history operations")(
      "log-service-event", "Log service event operations")(
      "log-service-model-change-event", "Log model change events")(
      "log-service-node-semantics-change-event",
      "Log node semantics change events")("log-alias-service",
                                          "Log alias service operations")(
      "otlp-endpoint", po::value<std::string>(),
      "OTLP/gRPC endpoint (host:port) process metrics, traces and logs are "
      "exported to; unset disables export")(
      "otlp-export-interval-ms", po::value<std::string>(),
      "Metric export period in milliseconds (default 60000)")(
      "test-settings-file", po::value<std::string>(),
      "E2E-only login settings file")("test-status-file",
                                      po::value<std::string>(),
                                      "E2E-only login status marker file")(
      "test-log-dir", po::value<std::string>(),
      "E2E-only client log and dump directory")(
      "test-operator-use-cases-file", po::value<std::string>(),
      "E2E-only operator use-case coverage report file")(
      "test-object-view-values-file", po::value<std::string>(),
      "E2E-only object view values report file")(
      "test-object-tree-labels-file", po::value<std::string>(),
      "E2E-only object tree labels report file")(
      "test-hardware-tree-devices-file", po::value<std::string>(),
      "E2E-only hardware tree devices report file")(
      "test-historical-timed-data-file", po::value<std::string>(),
      "E2E-only historical timed-data view report file")(
      "test-historical-timed-data-end", po::value<std::string>(),
      "E2E-only end of the historical timed-data window "
      "(scada::Time internal value); makes the view read a fixed past "
      "window so only server-side history can populate it")(
      "test-profile-save-file", po::value<std::string>(),
      "E2E-only profile save report file")(
      "test-profile-save-user-id", po::value<std::string>(),
      "E2E-only profile save target user node ID")(
      "test-display-menu-file", po::value<std::string>(),
      "E2E-only Display menu report file: lists the menu's rows, opens the "
      "first and reports the readings its schematic is given")(
      "test-display-menu-readings", po::value<std::string>(),
      "E2E-only: how many of the schematic's bindings the Display menu check "
      "waits to read with good quality before it reports (default 1)")(
      "test-display-menu-table-rows", po::value<std::string>(),
      "E2E-only: how many rows of the open Table views the Display menu "
      "check also waits to read with good quality (default 0)")(
      "test-alarms-file", po::value<std::string>(),
      "E2E-only alarms report file: lists the events in the alarm list and "
      "acknowledges each one")(
      "test-alarms-count", po::value<std::string>(),
      "E2E-only: how many events the alarms check waits to hold, all "
      "acknowledged, before it reports done (default 1)")(
      "test-data-dir", po::value<std::string>(),
      "E2E-only client data directory. Overrides the per-user profile and "
      "file-cache location so a run cannot read or write the developer's own "
      "client settings");

  auto& vm = GetVariablesMap();
  po::store(po::command_line_parser(argc, argv)
                .options(desc)
                .allow_unregistered()
                .run(),
            vm);
  po::notify(vm);
}

bool HasOption(std::string_view name) {
  return GetVariablesMap().count(std::string{name}) > 0;
}

std::string GetOptionValue(std::string_view name) {
  auto& vm = GetVariablesMap();
  auto it = vm.find(std::string{name});
  if (it == vm.end())
    return {};
  try {
    return it->second.as<std::string>();
  } catch (...) {
    return {};
  }
}

}  // namespace client
