#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vyx {

/* Parsed package manifest (vyx-pkg.toml). */
struct PackageManifest {
    std::string name;
    std::string version;
    std::map<std::string, std::string> dependencies;
    std::vector<std::string> sourcePaths;
};

/* Parse a vyx-pkg.toml text blob. Returns nullopt on parse failure. */
std::optional<PackageManifest> parsePackageManifest(const std::string& text);

}  // namespace vyx
