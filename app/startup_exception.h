#pragma once

#include <exception>
#include <string>

// What `exception`, which ended the startup, says of itself.
std::string DescribeStartupException(std::exception_ptr exception);

// The same for the person who started the client.
std::string GetStartupErrorMessage(std::exception_ptr exception);
