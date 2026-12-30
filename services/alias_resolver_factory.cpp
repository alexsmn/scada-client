#include "services/alias_resolver_factory.h"

#include "base/boost_log.h"
#include "base/program_options.h"
#include "services/alias_service.h"

ClientAliases CreateAliasResolver(AnyExecutor executor,
                                  scada::client scada_client,
                                  NodeService& node_service,
                                  scada::SessionService* session_service) {
  // Null logger suppresses AliasService diagnostics unless explicitly enabled.
  auto alias_logger =
      client::HasOption("log-alias-service")
          ? std::make_shared<BoostLogger>(LOG_NAME("AliasService"))
          : nullptr;

  auto alias_service = std::make_shared<AliasService>(
      AliasServiceContext{.logger_ = alias_logger,
                          .executor_ = std::move(executor),
                          .scada_client_ = std::move(scada_client),
                          .node_service_ = node_service,
                          .session_service_ = session_service});

  return {.resolve = std::bind_front(&AliasService::Resolve, alias_service),
          .expand_short_names =
              std::bind_front(&AliasService::ExpandShortNames, alias_service)};
}
