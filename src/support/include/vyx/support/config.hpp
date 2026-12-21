#pragma once

#include <map>
#include <string>
#include <vector>

namespace vyx {

struct Config {
    std::map<std::string, std::string> values;
    std::map<std::string, std::map<std::string, std::string>> tables;
};

bool loadConfig(const std::string& path, Config& config, std::string& error);

}
