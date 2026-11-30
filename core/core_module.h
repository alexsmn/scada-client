#pragma once

#include "base/any_executor.h"
#include "base/lifetime.h"
#include "controller/command_registry.h"
#include "core/global_command_context.h"
#include "core/selection_command_context.h"

#include <memory>
#include <stack>
#include <string>

class ProgressHost;
class TraceSink;
class Tracer;

namespace scada::metrics {
class OpenTelemetryTraces;
}  // namespace scada::metrics

// Where the client's spans are exported. An empty `endpoint` (the default)
// keeps the tracer watchdog-only: spans are checked for hangs and dropped.
struct CoreTraceExportOptions {
  // The OTel `service.name` resource attribute.
  std::string service_name = "scada-client";
  // OTLP/gRPC collector (host:port); empty disables export.
  std::string endpoint;
  // Root sampling ratio in [0, 1] (ParentBased(TraceIdRatioBased)).
  double sampling_ratio = 1.0;
};

class CoreModule {
 public:
  explicit CoreModule(AnyExecutor executor,
                      CoreTraceExportOptions trace_export = {});
  ~CoreModule();

  Tracer& tracer() SCADA_LIFETIME_BOUND { return *tracer_; }

  BasicCommandRegistry<GlobalCommandContext>& global_commands() {
    return global_commands_;
  }

  BasicCommandRegistry<SelectionCommandContext>& selection_commands() {
    return selection_commands_;
  }

  ProgressHost& progress_host() SCADA_LIFETIME_BOUND { return *progress_host_; }

  // Empties both command registries. Everything in them is registered by the
  // post-login modules, so a session rebuild clears them before registering
  // again; the tracer and the progress host are not session state and stay.
  void ClearCommands() {
    global_commands_.Clear();
    selection_commands_.Clear();
  }

 private:
  std::stack<std::shared_ptr<void>> singletons_;

  // Declaration order is teardown order in reverse: the tracer goes first,
  // then the composite sink, then the sinks it fans out to, and the OTel
  // provider last, so no span event reaches a destroyed sink.
  std::unique_ptr<scada::metrics::OpenTelemetryTraces> otel_traces_;
  std::unique_ptr<TraceSink> otel_trace_sink_;
  std::unique_ptr<TraceSink> trace_sink_;
  std::unique_ptr<Tracer> tracer_;

  BasicCommandRegistry<GlobalCommandContext> global_commands_;
  BasicCommandRegistry<SelectionCommandContext> selection_commands_;

  std::unique_ptr<ProgressHost> progress_host_;
};
