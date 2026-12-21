#include "services/tracing_data_services.h"

#include "metrics/trace_attribute_util.h"
#include "metrics/tracer.h"
#include "metrics/tracing.h"
#include "scada/attribute_service.h"
#include "scada/history_service.h"
#include "scada/method_service.h"
#include "scada/view_service.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace {

// Starts a CLIENT span continuing the context's trace, and rewrites the
// context so the span's traceparent is what the transport injects (steps 1
// and 2 of the convention in scada-server-framework/docs/tracing.md).
TraceSpan StartClientSpan(Tracer& tracer,
                          std::string_view name,
                          scada::ServiceContext& context) {
  TraceSpan span =
      tracer.StartSpan(name, TraceSpanKind::kClient, context.trace_id());
  if (std::string trace_parent = span.traceparent(); !trace_parent.empty())
    context = context.with_trace_id(std::move(trace_parent));
  return span;
}

// Annotates a span with a batched request's size and (capped) node ids.
template <class Items, class NodeIdOf>
void SetBatchAttributes(TraceSpan& span,
                        const Items& items,
                        NodeIdOf&& node_id_of) {
  span.SetAttribute("scada.input_count", std::to_string(std::size(items)));
  span.SetAttribute("scada.node_ids",
                    scada::metrics::JoinForAttribute(items, node_id_of));
}

// The coroutines below copy `inner_` into the frame before suspending, so a
// decorator dropped mid-call (a session torn down) cannot leave a call
// reading a dead member. The span lives in the frame too: it ends when the
// call completes, or when the frame is destroyed if the caller abandons it.

class TracingAttributeService final : public scada::AttributeService {
 public:
  TracingAttributeService(std::shared_ptr<scada::AttributeService> inner,
                          Tracer& tracer)
      : inner_{std::move(inner)}, tracer_{tracer} {}

  scada::CoStatusOr<std::vector<scada::DataValue>> Read(
      scada::ServiceContext context,
      std::vector<scada::ReadValueId> inputs) override {
    auto inner = inner_;
    TraceSpan span = StartClientSpan(tracer_, "scada.client/Read", context);
    SetBatchAttributes(span, inputs, [](const scada::ReadValueId& input) {
      return input.node_id.ToString();
    });
    co_return co_await inner->Read(std::move(context), std::move(inputs));
  }

  scada::CoStatusOr<std::vector<scada::StatusCode>> Write(
      scada::ServiceContext context,
      std::vector<scada::WriteValue> inputs) override {
    auto inner = inner_;
    TraceSpan span = StartClientSpan(tracer_, "scada.client/Write", context);
    SetBatchAttributes(span, inputs, [](const scada::WriteValue& input) {
      return input.node_id.ToString();
    });
    co_return co_await inner->Write(std::move(context), std::move(inputs));
  }

 private:
  const std::shared_ptr<scada::AttributeService> inner_;
  Tracer& tracer_;
};

class TracingViewService final : public scada::ViewService {
 public:
  TracingViewService(std::shared_ptr<scada::ViewService> inner, Tracer& tracer)
      : inner_{std::move(inner)}, tracer_{tracer} {}

  scada::CoStatusOr<std::vector<scada::BrowseResult>> Browse(
      scada::ServiceContext context,
      std::vector<scada::BrowseDescription> inputs) override {
    auto inner = inner_;
    TraceSpan span = StartClientSpan(tracer_, "scada.client/Browse", context);
    SetBatchAttributes(span, inputs, [](const scada::BrowseDescription& input) {
      return input.node_id.ToString();
    });
    co_return co_await inner->Browse(std::move(context), std::move(inputs));
  }

  scada::CoStatusOr<std::vector<scada::BrowsePathResult>> TranslateBrowsePaths(
      scada::ServiceContext context,
      std::vector<scada::BrowsePath> inputs) override {
    auto inner = inner_;
    TraceSpan span =
        StartClientSpan(tracer_, "scada.client/TranslateBrowsePaths", context);
    SetBatchAttributes(span, inputs, [](const scada::BrowsePath& input) {
      return input.node_id.ToString();
    });
    co_return co_await inner->TranslateBrowsePaths(std::move(context),
                                                   std::move(inputs));
  }

 private:
  const std::shared_ptr<scada::ViewService> inner_;
  Tracer& tracer_;
};

class TracingMethodService final : public scada::MethodService {
 public:
  TracingMethodService(std::shared_ptr<scada::MethodService> inner,
                       Tracer& tracer)
      : inner_{std::move(inner)}, tracer_{tracer} {}

  scada::CoStatusOr<scada::CallResult> Call(
      scada::NodeId node_id,
      scada::NodeId method_id,
      std::vector<scada::Variant> arguments,
      scada::ServiceContext context) override {
    auto inner = inner_;
    TraceSpan span = StartClientSpan(tracer_, "scada.client/Call", context);
    span.SetAttribute("scada.node_id", node_id.ToString());
    span.SetAttribute("scada.method_id", method_id.ToString());
    co_return co_await inner->Call(std::move(node_id), std::move(method_id),
                                   std::move(arguments), std::move(context));
  }

 private:
  const std::shared_ptr<scada::MethodService> inner_;
  Tracer& tracer_;
};

class TracingHistoryService final : public scada::HistoryService {
 public:
  TracingHistoryService(std::shared_ptr<scada::HistoryService> inner,
                        Tracer& tracer)
      : inner_{std::move(inner)}, tracer_{tracer} {}

  scada::CoStatusOr<scada::HistoryReadRawResult> HistoryReadRaw(
      scada::ServiceContext context,
      scada::HistoryReadRawDetails details) override {
    auto inner = inner_;
    TraceSpan span =
        StartClientSpan(tracer_, "scada.client/HistoryReadRaw", context);
    span.SetAttribute("scada.node_id", details.node_id.ToString());
    co_return co_await inner->HistoryReadRaw(std::move(context),
                                             std::move(details));
  }

  scada::CoStatusOr<scada::HistoryReadEventsResult> HistoryReadEvents(
      scada::ServiceContext context,
      scada::NodeId node_id,
      scada::Time from,
      scada::Time to,
      scada::EventFilter filter) override {
    auto inner = inner_;
    TraceSpan span =
        StartClientSpan(tracer_, "scada.client/HistoryReadEvents", context);
    span.SetAttribute("scada.node_id", node_id.ToString());
    co_return co_await inner->HistoryReadEvents(
        std::move(context), std::move(node_id), from, to, std::move(filter));
  }

 private:
  const std::shared_ptr<scada::HistoryService> inner_;
  Tracer& tracer_;
};

}  // namespace

scada::ServiceContext ServiceContextUnder(const TraceSpan& span) {
  std::string trace_parent = span.traceparent();
  if (trace_parent.empty())
    return {};
  return scada::ServiceContext{}.with_trace_id(std::move(trace_parent));
}

DataServices TraceDataServices(DataServices services, Tracer& tracer) {
  if (services.attribute_service_) {
    services.attribute_service_ = std::make_shared<TracingAttributeService>(
        std::move(services.attribute_service_), tracer);
  }
  if (services.view_service_) {
    services.view_service_ = std::make_shared<TracingViewService>(
        std::move(services.view_service_), tracer);
  }
  if (services.method_service_) {
    services.method_service_ = std::make_shared<TracingMethodService>(
        std::move(services.method_service_), tracer);
  }
  if (services.history_service_) {
    services.history_service_ = std::make_shared<TracingHistoryService>(
        std::move(services.history_service_), tracer);
  }
  return services;
}
