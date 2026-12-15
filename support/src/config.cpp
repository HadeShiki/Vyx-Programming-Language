#include "vyx/support/config.hpp"

#include <fstream>
#include <sstream>
#include <string_view>

namespace vyx {
namespace {

std::string trim(std::string s) {
    const char* ws = " \t\r\n";
    auto start = s.find_first_not_of(ws);
    if (start == std::string::npos) return "";
    auto end = s.find_last_not_of(ws);
    return s.substr(start, end - start + 1);
}

bool isCommentOrEmpty(std::string_view line) {
    std::string t = trim(std::string(line));
    return t.empty() || t[0] == '#' || t[0] == ';';
}

}

bool loadConfig(const std::string& path, Config& config, std::string& error) {
    std::ifstream in(path);
    if (!in) {
        error = "cannot open '" + path + "'";
        return false;
    }
    std::string currentTable;
    std::string line;
    while (std::getline(in, line)) {
        if (isCommentOrEmpty(line)) continue;
        std::string trimmed = trim(line);
        if (trimmed.front() == '[' && trimmed.back() == ']') {
            currentTable = trimmed.substr(1, trimmed.size() - 2);
            continue;
        }
        auto eq = trimmed.find('=');
        if (eq == std::string::npos) continue;
        std::string key = trim(trimmed.substr(0, eq));
        std::string value = trim(trimmed.substr(eq + 1));
        if (value.size() >= 2 && value.front() == '"' && value.back() == '"') {
            value = value.substr(1, value.size() - 2);
        }
        if (currentTable.empty()) {
            config.values.emplace(std::move(key), std::move(value));
        } else {
            config.tables[currentTable].emplace(std::move(key), std::move(value));
        }
    }
    return true;
}

}
