#pragma once

#include <map>
#include <string>
#include <vector>

namespace vyx {

struct TomlValue {
    enum class Type { String, Table } type = Type::String;
    std::string str;
    std::map<std::string, TomlValue> table;
};

using TomlTable = std::map<std::string, TomlValue>;

TomlTable parseToml(const std::string& text);

}  // namespace vyx
