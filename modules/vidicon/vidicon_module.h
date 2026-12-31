#pragma once

#include "base/any_executor.h"

#include <memory>

class ControllerRegistry;
class FileRegistry;
class TimedDataService;

struct VidiconModuleContext {
  TimedDataService& timed_data_service_;
  ControllerRegistry& controller_registry_;
  FileRegistry& file_registry_;
};

class VidiconModule : private VidiconModuleContext {
 public:
  explicit VidiconModule(VidiconModuleContext&& context);
  ~VidiconModule();
};
