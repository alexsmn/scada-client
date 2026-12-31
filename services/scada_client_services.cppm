// scada.client.services — named C++20 module facade over the
// client_services_qt headers.
//
// Same design and rules as scada.base (see core/base/scada_base.cppm and
// core/docs/cxx-modules.md): headers stay the source of truth, the global
// module fragment includes them, the purview re-exports names with
// `export using`. The `export import`s of scada.client.aui / scada.common
// mirror client_services' PUBLIC links (the third PUBLIC link, transport,
// has no facade — its headers stay textual for consumers).
//
// Deliberately NOT in this facade:
//  - speech_service_mock.h, task_manager_mock.h: test mocks (excluded from
//    the library target by scada_module()'s *_mock rule).
//  - sapi.h: Windows-only COM type-library header (unguarded
//    #include <comdef.h>); its SpeechLib::* names are third-party COM
//    surface and would never be exported anyway. Include it textually in
//    Windows-only TUs.
//  - atl_module.h: ATL plumbing. Its meaningful content (CAtlExeModuleT and
//    the ATL-required `_Module` global) is Windows-only; the non-Windows
//    branch is an empty stub. Include-only.
//
// Included with a note:
//  - speech_service_impl.h is self-guarded internally (#ifdef _WIN32 around
//    <wrl/client.h> and the voice_ member) and only forward-declares
//    SpeechLib::ISpVoice, so it does NOT pull sapi.h and compiles on macOS.
//    The SpeechLib namespace (third-party COM) is not exported.
//
// Not exported (include the header textually / import the owning facade):
//  - the scada::id node-id constants pulled in via create_tree.h
//    (model/scada_node_ids.h): namespace-scope constexpr => internal
//    linkage, ill-formed to export;
//  - TimedDataSpec (timed_data/timed_data_spec.h via device_state_notifier.h)
//    and the node_service names (node_ref.h, node_util.h): owned and
//    exported by scada.timed_data / scada.node_service respectively;
//  - the LOG_* / LOG_NAME macros (base/boost_log.h via
//    device_state_notifier.h): macros cannot be exported.

// facade-omits: services/sapi.h -- Windows-only COM type library
// facade-omits: services/atl_module.h -- ATL plumbing, Windows-only content

module;

// ---- Global module fragment: headers stay the source of truth ----
#include "services/alias_resolver_factory.h"
#include "services/alias_service.h"
#include "services/connection_manager.h"
#include "services/connection_state_reporter.h"
#include "services/create_tree.h"
#include "services/data_quality.h"
#include "services/device_state_notifier.h"
#include "services/failover_session_service.h"
#include "services/legacy_event_severity.h"
#include "services/limit_band.h"
#include "services/operator_number.h"
#include "services/server_kind.h"
#include "services/sparkline.h"
#include "services/speech_service.h"
#include "services/speech_service_impl.h"
#include "services/task_manager.h"
#include "services/task_manager_impl.h"
#include "services/telemetry.h"
#include "services/telemetry_client.h"
#include "services/tracing_data_services.h"
#include "services/user_node_session.h"

export module scada.client.services;

// Mirror client_services' PUBLIC link transitivity.
export import scada.client.aui;
export import scada.common;

export {
  // alias_resolver_factory.h
  using ::ClientAliases;
  using ::CreateAliasResolver;

  // alias_service.h
  using ::AliasService;
  using ::AliasServiceContext;

  // connection_state_reporter.h
  using ::ConnectionStateReporter;
  using ::ConnectionStateReporterContext;

  // create_tree.h
  using ::CreateTree;

  // data_quality.h
  using ::DataQualityFor;
  using ::DataQualityLabel;

  // device_state_notifier.h (ToString/ToLocalizedString extend the global
  // overload sets also exported by scada.core; exporting the name here
  // captures every overload visible in this GMF, matching the ::Format
  // precedent in scada.common)
  using ::DeviceState;
  using ::DeviceStateNotifier;
  using ::ToLocalizedString;
  using ::ToString;

  // legacy_event_severity.h
  using ::LegacySeverityProbe;
  using ::RescaleLegacyEventSeverities;
  using ::RescaleLegacySeverities;
  using ::RescaleLegacySeverity;

  // server_kind.h
  using ::ReadServerKind;
  using ::ServerKindSessionService;

  // speech_service.h / speech_service_impl.h
  using ::Speech;
  using ::SpeechService;

  // task_manager.h / task_manager_impl.h
  using ::TaskManager;
  using ::TaskManagerImpl;
  using ::TaskManagerImplContext;

  // telemetry.h / telemetry_client.h
  using ::TelemetryClient;
  using ::TelemetryEvent;
  using ::TelemetrySender;
  using ::TelemetryType;

  // connection_manager.h
  using ::ConnectionDefinition;
  using ::ConnectionDefinitionsToJson;
  using ::ConnectionDefinitionsFromJson;
  using ::kConnectionsSettingName;
  using ::ReadConnectionDefinitions;
  using ::WriteConnectionDefinitions;
  using ::ConnectionManager;
  using ::ConnectionManagerContext;

  // failover_session_service.h
  using ::SplitServerAddresses;
  using ::SetServerAddress;
  using ::ServiceLevelProbe;
  using ::FailoverSessionService;

  // limit_band.h
  using ::LimitValues;
  using ::LimitBand;
  using ::LimitBandFor;
  using ::IsAlarmBand;
  using ::IsHighBand;
  using ::ReadLimitValues;
  using ::FetchLimitBands;

  // operator_number.h
  using ::ParseOperatorNumber;

  // sparkline.h
  using ::kSparklineWindow;
  using ::SparklinePoint;
  using ::ComputeSparklinePoints;
  using ::NumericSeries;

  // tracing_data_services.h
  using ::TraceDataServices;
  using ::ServiceContextUnder;

  // user_node_session.h
  using ::ResolveUserNode;
  using ::UserNodeSessionService;
}  // export
