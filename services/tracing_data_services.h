#pragma once

#include "scada/data_services.h"
#include "scada/service_context.h"

class TraceSpan;
class Tracer;

// Wraps the request/response services the Client sends to a Server so that
// every call is a CLIENT span on `tracer`, and the span's W3C traceparent
// rides the call's `ServiceContext` to the wire.
//
// This is the client's outbound boundary, and the only one it needs: both
// back-ends inject `ServiceContext::trace_id()` into their requests — the
// native session/view proxies into `Request.trace_id`, the OPC UA adapters
// into the RequestHeader's `additionalHeader` — so the server's SERVER span
// parents to this one and a trace starts where the user's wait does
// (scada-server-framework/docs/tracing.md, "Context propagation").
//
// Wrapped: Read, Write (AttributeService), Browse, TranslateBrowsePaths
// (ViewService), Call (MethodService), HistoryReadRaw, HistoryReadEvents
// (HistoryService). The session, node-management and monitored-item services
// are returned as they are: they carry no per-call context, or (monitored
// items) are long-lived subscriptions rather than calls.
//
// With a tracer that exports nothing (`Tracer::None()`, or the watchdog-only
// sink when no OTLP endpoint is configured) `traceparent()` is empty and the
// caller's context goes out unchanged.
//
// `tracer` must outlive the returned services and every call made on them.
DataServices TraceDataServices(DataServices services, Tracer& tracer);

// A context whose calls nest under `span`: it carries the span's traceparent,
// which the decorator above takes as the remote parent of its CLIENT span.
// For a span that exports nothing the traceparent is empty and so is the
// context's trace id, exactly as before.
scada::ServiceContext ServiceContextUnder(const TraceSpan& span);
