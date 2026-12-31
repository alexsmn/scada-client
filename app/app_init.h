#pragma once

#include "base/at_exit.h"

#include <expected>
#include <string>

// Sets up what the process needs before QApplication: the command line, the
// paths, the log. A client with nowhere to write its log is not to start, which
// is what `status()` then says.
class AppInit {
 public:
  AppInit(int argc, char* argv[]);
  ~AppInit();

  // An error is a text for the person who started the client.
  const std::expected<void, std::string>& status() const { return status_; }

 private:
  scada::base::AtExitManager at_exit_manager_;
  std::expected<void, std::string> status_;
};
