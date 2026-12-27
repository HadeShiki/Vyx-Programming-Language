#pragma once

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace vyx {

/* Parsed package manifest. Can come from either vyx-pkg.toml (legacy) or
   vyx.pkg (Vyx-native source). */
struct PackageManifest {
    std::string name;
    std::string version;
    std::map<std::string, std::string> dependencies;
    std::vector<std::string> sourcePaths;
    /* Optional hook function names exported from vyx.pkg. The resolver calls
       these at resolve/build/cache time if present. */
    std::optional<std::string> onResolve;
    std::optional<std::string> onBuild;
    std::optional<std::string> onCache;
};

/* Parse a vyx-pkg.toml text blob. Returns nullopt on parse failure. */
std::optional<PackageManifest> parsePackageManifest(const std::string& text);

/* Parse a vyx.pkg Vyx source blob. Walks top-level `let` bindings with simple
   literal values to extract the manifest. Returns nullopt if no name/version. */
std::optional<PackageManifest> parseVyxPkg(const std::string& source, const std::string& filename);

/* --- Content-addressed package store --- */

/* Root of the store (.vyx-store or VYX_PACKAGES_DIR). */
std::string storeDir();

/* Content hash of a package: name + version + sorted dependency list. */
std::string pkgHash(const std::string& name, const std::string& version,
                    const std::map<std::string, std::string>& deps);

/* Path to a package inside the store. */
std::string storePath(const std::string& hash);

/* Return true if a package with `hash` is already in the store. */
bool pkgInStore(const std::string& hash);

/* Copy a package's source directory into the store at `hash`. Returns the
   store path on success, empty on failure. */
std::string storePackage(const std::string& hash, const std::string& sourceDir);

/* Read a file from a package in the store. Returns empty string if not found. */
std::string readStoreFile(const std::string& hash, const std::string& relPath);

}  // namespace vyx
