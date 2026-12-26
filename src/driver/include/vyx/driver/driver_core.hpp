#pragma once

#include <string>
#include <vector>

namespace vyx {

void reportError(const std::string& message);
int runDriver(const std::vector<std::string>& args);

}  // namespace vyx