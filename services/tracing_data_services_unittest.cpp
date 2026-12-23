#include "services/tracing_data_services.h"

#include "base/test/awaitable_test.h"
#include "base/test/test_executor.h"
#include "metrics/otel_trace_sink.h"
#include "metrics/otel_traces.h"
#include "metrics/trace_parent.h"
#include "metrics/tracer.h"
#include "metrics/tracing.h"
#include "scada/attribute_service.h"
#include "scada/method_service.h"
#include "scada/standard_node_ids.h"
#include "scada/view_service.h"

#include <gtest/gtest.h>
#include <opentelemetry/exporters/memory/in_memory_span_data.h>
#include <opentelemetry/exporters/memory/in_memory_span_exporter.h>

#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace {

namespace memory = opentelemetry::exporter::memory;

opentelemetry::trace::SpanId SpanIdOf(const std::array<uint8_t, 8>& id) {
  return opentelemetry::trace::SpanId{
      opentelemetry::nostd::span<const uint8_t, 8>{id.data(), 8}};
}

opentelemetry::trace::TraceId TraceIdOf(const std::array<uint8_t, 16>& id) {
  return opentelemetry::trace::TraceId{
      opentelemetry::nostd::span<const uint8_t, 16>{id.data(), 16}};
}

constexpr std::string_view kCallerTraceParent =
    "00-0af7651916cd43dd8448eb211c80319c-b7ad6b7169203331-01";

// Records the trace id each call reached the transport with: what the native
// proxies put in `Request.trace_id` and the OPC UA adapters in the
// RequestHeader.
class RecordingServices final : public scada::AttributeService,
                                public scada::ViewService,
                                public scada::MethodService {
 public:
  scada::CoStatusOr<std::vector<scada::DataValue>> Read(
      scada::ServiceContext context,
      std::vector<scada::ReadValueId> inputs) override {
    wire_trace_ids.push_back(context.trace_id());
    co_return std::vector<scada::DataValue>(inputs.size());
  }

  scada::CoStatusOr<std::vector<scada::StatusCode>> Write(
      scada::ServiceContext context,
      std::vector<scada::WriteValue> inputs) override {
    wire_trace_ids.push_back(context.trace_id());
    co_return std::vector<scada::StatusCode>(inputs.size(),
                                             scada::StatusCode::Good);
  }

  scada::CoStatusOr<std::vector<scada::BrowseResult>> Browse(
      scada::ServiceContext context,
      std::vector<scada::BrowseDescription> inputs) override {
    wire_trace_ids.push_back(context.trace_id());
    co_return std::vector<scada::BrowseResult>(inputs.size());
  }

  scada::CoStatusOr<std::vector<scada::BrowsePathResult>> TranslateBrowsePaths(
      scada::ServiceContext context,
      std::vector<scada::BrowsePath> inputs) override {
    wire_trace_ids.push_back(context.trace_id());
    co_return std::vector<scada::BrowsePathResult>(inputs.size());
  }

  scada::CoStatusOr<scada::CallResult> Call(
      scada::NodeId,
      scada::NodeId,
      std::vector<scada::Variant>,
      scada::ServiceContext context) override {
    wire_trace_ids.push_back(context.trace_id());
    co_return scada::CallResult{};
  }

  std::vector<std::string> wire_trace_ids;
};

// The decorator over a real OTel pipeline with an in-memory exporter:
// TraceDataServices -> Tracer -> OtelTraceSink -> InMemorySpanExporter.
class TracingDataServicesTest : public ::testing::Test {
 protected:
  TracingDataServicesTest() {
    auto exporter = std::make_unique<memory::InMemorySpanExporter>();
    span_data_ = exporter->GetData();
    traces_ = std::make_unique<scada::metrics::OpenTelemetryTraces>(
        scada::metrics::OpenTelemetryTracesOptions{
            .service_name = "scada-client-test", .endpoint = "localhost:4317"},
        std::move(exporter));
    sink_ = std::make_unique<scada::metrics::OtelTraceSink>(traces_->tracer());
    tracer_ = std::make_unique<Tracer>(*sink_);
  }

  DataServices Trace(Tracer& tracer) {
    return TraceDataServices(DataServices{.view_service_ = inner_,
                                          .attribute_service_ = inner_,
                                          .method_service_ = inner_},
                             tracer);
  }

  std::vector<std::unique_ptr<opentelemetry::sdk::trace::SpanData>>
  ExportedSpans() {
    traces_->ForceFlush();
    return span_data_->GetSpans();
  }

  TestExecutor executor_;
  const std::shared_ptr<RecordingServices> inner_ =
      std::make_shared<RecordingServices>();
  std::shared_ptr<memory::InMemorySpanData> span_data_;
  std::unique_ptr<scada::metrics::OpenTelemetryTraces> traces_;
  std::unique_ptr<scada::metrics::OtelTraceSink> sink_;
  std::unique_ptr<Tracer> tracer_;
};

TEST_F(TracingDataServicesTest, ReadIsAClientSpanWhoseTraceParentGoesOut) {
  DataServices services = Trace(*tracer_);

  auto result = WaitAwaitable(
      executor_, services.attribute_service_->Read(
                     scada::ServiceContext{},
                     {scada::ReadValueId{.node_id = scada::id::Server}}));
  ASSERT_TRUE(result.ok());

  auto spans = ExportedSpans();
  ASSERT_EQ(spans.size(), 1u);
  EXPECT_EQ(spans[0]->GetName(), "scada.client/Read");
  EXPECT_EQ(spans[0]->GetSpanKind(), opentelemetry::trace::SpanKind::kClient);

  // The transport saw this span's traceparent, so the server's SERVER span
  // parents to it.
  ASSERT_EQ(inner_->wire_trace_ids.size(), 1u);
  auto wire = ParseTraceParent(inner_->wire_trace_ids[0]);
  ASSERT_TRUE(wire);
  EXPECT_EQ(spans[0]->GetSpanId(), SpanIdOf(wire->span_id));
}

TEST_F(TracingDataServicesTest, ContinuesTheCallersTrace) {
  DataServices services = Trace(*tracer_);

  EXPECT_TRUE(WaitAwaitable(
      executor_,
      services.view_service_->Browse(
          scada::ServiceContext{}.with_trace_id(
              std::string{kCallerTraceParent}),
          {scada::BrowseDescription{.node_id = scada::id::Server}})));

  auto spans = ExportedSpans();
  ASSERT_EQ(spans.size(), 1u);
  EXPECT_EQ(spans[0]->GetName(), "scada.client/Browse");
  auto caller = ParseTraceParent(kCallerTraceParent);
  ASSERT_TRUE(caller);
  EXPECT_EQ(spans[0]->GetTraceId(), TraceIdOf(caller->trace_id));
  EXPECT_EQ(spans[0]->GetParentSpanId(), SpanIdOf(caller->span_id));
}

// What the bootstrap does: a phase span, and the phase's calls made with
// `ServiceContextUnder(phase)`, so each CLIENT span is the phase's child.
TEST_F(TracingDataServicesTest, ACallUnderASpanIsItsChild) {
  DataServices services = Trace(*tracer_);

  {
    TraceSpan phase = tracer_->StartSpan("scada.client/LoadProfile");
    EXPECT_TRUE(WaitAwaitable(
        executor_, services.attribute_service_->Read(
                       ServiceContextUnder(phase),
                       {scada::ReadValueId{.node_id = scada::id::Server}})));
  }

  auto spans = ExportedSpans();
  ASSERT_EQ(spans.size(), 2u);
  // The call ends first, so it is exported first.
  EXPECT_EQ(spans[0]->GetName(), "scada.client/Read");
  EXPECT_EQ(spans[1]->GetName(), "scada.client/LoadProfile");
  EXPECT_EQ(spans[0]->GetTraceId(), spans[1]->GetTraceId());
  EXPECT_EQ(spans[0]->GetParentSpanId(), spans[1]->GetSpanId());
}

TEST_F(TracingDataServicesTest, ANonExportingSpanGivesAnEmptyContext) {
  TraceSpan span = Tracer::None().StartSpan("scada.client/LoadProfile");
  EXPECT_TRUE(ServiceContextUnder(span).trace_id().empty());
}

TEST_F(TracingDataServicesTest, EveryWrappedCallIsASpan) {
  DataServices services = Trace(*tracer_);

  EXPECT_TRUE(WaitAwaitable(
      executor_, services.attribute_service_->Write(
                     scada::ServiceContext{},
                     {scada::WriteValue{.node_id = scada::id::Server}})));
  EXPECT_TRUE(WaitAwaitable(
      executor_, services.view_service_->TranslateBrowsePaths(
                     scada::ServiceContext{},
                     {scada::BrowsePath{.node_id = scada::id::Server}})));
  EXPECT_TRUE(WaitAwaitable(executor_, services.method_service_->Call(
                                           scada::id::Server, scada::id::Server,
                                           {}, scada::ServiceContext{})));

  auto spans = ExportedSpans();
  ASSERT_EQ(spans.size(), 3u);
  EXPECT_EQ(spans[0]->GetName(), "scada.client/Write");
  EXPECT_EQ(spans[1]->GetName(), "scada.client/TranslateBrowsePaths");
  EXPECT_EQ(spans[2]->GetName(), "scada.client/Call");
  // Each call is its own root: nothing parents them.
  EXPECT_NE(spans[0]->GetTraceId(), spans[1]->GetTraceId());
}

TEST_F(TracingDataServicesTest, NonExportingTracerLeavesTheContextAlone) {
  DataServices services = Trace(Tracer::None());

  EXPECT_TRUE(WaitAwaitable(
      executor_, services.attribute_service_->Read(
                     scada::ServiceContext{}.with_trace_id(
                         std::string{kCallerTraceParent}),
                     {scada::ReadValueId{.node_id = scada::id::Server}})));

  ASSERT_EQ(inner_->wire_trace_ids.size(), 1u);
  EXPECT_EQ(inner_->wire_trace_ids[0], kCallerTraceParent);
  EXPECT_TRUE(ExportedSpans().empty());
}

TEST_F(TracingDataServicesTest, AbsentServicesStayAbsent) {
  DataServices services = TraceDataServices(DataServices{}, *tracer_);

  EXPECT_FALSE(services.attribute_service_);
  EXPECT_FALSE(services.view_service_);
  EXPECT_FALSE(services.method_service_);
  EXPECT_FALSE(services.history_service_);
}

}  // namespace
