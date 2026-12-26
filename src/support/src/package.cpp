#include "vyx/support/package.hpp"
#include "vyx/support/toml.hpp"

#include <optional>
#include <string>
#include <vector>

namespace vyx {

std::optional<PackageManifest> parsePackageManifest(const std::string& text) {
    PackageManifest manifest;
    TomlTable root = parseToml(text);

    auto pkgIt = root.find("package");
    if (pkgIt == root.end() || pkgIt->second.type != TomlValue::Type::Table) {
        return std::nullopt;
    }
    const TomlTable& pkg = pkgIt->second.table;

    auto nameIt = pkg.find("name");
    if (nameIt != pkg.end() && nameIt->second.type == TomlValue::Type::String) {
        manifest.name = nameIt->second.str;
    }

    auto verIt = pkg.find("version");
    if (verIt != pkg.end() && verIt->second.type == TomlValue::Type::String) {
        manifest.version = verIt->second.str;
    }

    auto depIt = root.find("dependencies");
    if (depIt != root.end() && depIt->second.type == TomlValue::Type::Table) {
        for (const auto& [depName, depVal] : depIt->second.table) {
            if (depVal.type == TomlValue::Type::String) {
                manifest.dependencies[depName] = depVal.str;
            }
        }
    }

    auto srcIt = root.find("sources");
    if (srcIt != root.end() && srcIt->second.type == TomlValue::Type::Table) {
        const TomlTable& sources = srcIt->second.table;
        auto pathsIt = sources.find("paths");
        if (pathsIt != sources.end() && pathsIt->second.type == TomlValue::Type::Table) {
            for (const auto& [_, pathVal] : pathsIt->second.table) {
                if (pathVal.type == TomlValue::Type::String) {
                    manifest.sourcePaths.push_back(pathVal.str);
                }
            }
        }
    }

    return manifest;
}

}  // namespace vyx
