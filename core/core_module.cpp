#include "core/core_module.h"

#include "base/any_executor.h"
#include "core/progress_host_impl.h"
#include "metrics/composite_trace_sink.h"
#include "metrics/otel_trace_sink.h"
#include "metrics/otel_traces.h"
#include "metrics/trace_sink_impl.h"
#include "metrics/tracer.h"

#include <vector>

using namespace std::chrono_literals;

// The same composition as the server framework's CoreModule
// (scada-server-framework/modules/core/core_module.cpp): the hung-span
// watchdog always, the OTel export bridge when an endpoint is configured, and
// a CompositeTraceSink fanning out to both.
CoreModule::CoreModule(AnyExecutor executor,
                       CoreTraceExportOptions trace_export) {
  auto watchdog_sink = std::make_shared<TraceSinkImpl>(executor, 15s);
  singletons_.emplace(watchdog_sink);

  std::vector<TraceSink*> trace_sinks{watchdog_sink.get()};
  if (!trace_export.endpoint.empty()) {
    otel_traces_ = std::make_unique<scada::metrics::OpenTelemetryTraces>(
        scada::metrics::OpenTelemetryTracesOptions{
            .service_name = std::move(trace_export.service_name),
            .endpoint = std::move(trace_export.endpoint),
            .sampling_ratio = trace_export.sampling_ratio});
    otel_trace_sink_ =
        std::make_unique<scada::metrics::OtelTraceSink>(otel_traces_->tracer());
    trace_sinks.push_back(otel_trace_sink_.get());
  }
  trace_sink_ = std::make_unique<scada::metrics::CompositeTraceSink>(
      std::move(trace_sinks));

  tracer_ = std::make_unique<Tracer>(*trace_sink_);

  progress_host_ = std::make_unique<ProgressHostImpl>();
}

CoreModule::~CoreModule() {}
