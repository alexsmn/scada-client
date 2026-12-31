#include "app/startup_exception.h"

std::string DescribeStartupException(std::exception_ptr exception) {
  if (exception) {
    try {
      std::rethrow_exception(exception);
    } catch (const std::exception& e) {
      return e.what();
    } catch (...) {
      return "unknown exception";
    }
  }

  return "unknown exception";
}

std::string GetStartupErrorMessage(std::exception_ptr exception) {
  return "main() exception: " + DescribeStartupException(exception);
}
