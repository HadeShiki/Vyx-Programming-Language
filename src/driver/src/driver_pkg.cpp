#include "vyx/driver/driver_core.hpp"
#include "vyx/driver/driver_pkg.hpp"
#include "vyx/support/package.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vyx {

namespace {

std::string packagesDir() {
    if (const char* env = std::getenv("VYX_PACKAGES_DIR")) return env;
    if (const char* home = std::getenv("HOME")) return home + std::string("/.vyx/packages");
    return ".vyx-packages";
}

bool ensureDir(const std::string& path) {
    std::error_code ec;
    std::filesystem::create_directories(path, ec);
    return !ec;
}

std::string readTextFile(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool pkgWriteTextFile(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out << text;
    return static_cast<bool>(out);
}

void copyFile(const std::string& from, const std::string& to) {
    std::error_code ec;
    std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
}

void copyDirRecursive(const std::string& from, const std::string& to) {
    std::error_code ec;
    std::filesystem::create_directories(to, ec);
    for (const auto& entry : std::filesystem::recursive_directory_iterator(from, ec)) {
        if (ec) break;
        std::string rel = std::filesystem::relative(entry.path(), from).string();
        std::string dest = to + "/" + rel;
        if (entry.is_directory()) {
            std::filesystem::create_directories(dest, ec);
        } else {
            std::filesystem::copy_file(entry.path(), dest, std::filesystem::copy_options::overwrite_existing, ec);
        }
    }
}

}  // namespace

int commandPkgInit(const std::string& path) {
    std::string manifestPath = path + "/vyx-pkg.toml";
    std::string manifest = R"""(
[package]
name = "mypackage"
version = "0.1.0"

[dependencies]

[sources]
paths = ["src"]
)""";
    if (!pkgWriteTextFile(manifestPath, manifest)) {
        reportError("cannot write '" + manifestPath + "'");
        return 1;
    }
    std::cout << "wrote " << manifestPath << '\n';
    return 0;
}

int commandPkgAdd(const std::string& name, const std::string& version) {
    std::string manifestPath = "vyx-pkg.toml";
    std::string text = readTextFile(manifestPath);
    if (text.empty()) {
        reportError("no vyx-pkg.toml found (run 'vyx pkg init' first)");
        return 1;
    }
    auto manifest = parsePackageManifest(text);
    if (!manifest) {
        reportError("invalid vyx-pkg.toml");
        return 1;
    }
    std::string ver = version.empty() ? "*" : version;
    manifest->dependencies[name] = ver;
    std::string out = "[package]\nname = \"" + manifest->name + "\"\nversion = \"" + manifest->version + "\"\n\n[dependencies]\n";
    for (const auto& [depName, depVer] : manifest->dependencies) {
        out += depName + " = \"" + depVer + "\"\n";
    }
    out += "\n[sources]\npaths = [";
    for (std::size_t i = 0; i < manifest->sourcePaths.size(); ++i) {
        if (i) out += ", ";
        out += "\"" + manifest->sourcePaths[i] + "\"";
    }
    out += "]\n";
    if (!pkgWriteTextFile(manifestPath, out)) {
        reportError("cannot write '" + manifestPath + "'");
        return 1;
    }
    std::cout << "added " << name << " " << ver << '\n';
    return 0;
}

int commandPkgRemove(const std::string& name) {
    std::string manifestPath = "vyx-pkg.toml";
    std::string text = readTextFile(manifestPath);
    if (text.empty()) {
        reportError("no vyx-pkg.toml found");
        return 1;
    }
    auto manifest = parsePackageManifest(text);
    if (!manifest) {
        reportError("invalid vyx-pkg.toml");
        return 1;
    }
    if (manifest->dependencies.erase(name) == 0) {
        reportError("dependency '" + name + "' not found");
        return 1;
    }
    std::string out = "[package]\nname = \"" + manifest->name + "\"\nversion = \"" + manifest->version + "\"\n\n[dependencies]\n";
    for (const auto& [depName, depVer] : manifest->dependencies) {
        out += depName + " = \"" + depVer + "\"\n";
    }
    out += "\n[sources]\npaths = [";
    for (std::size_t i = 0; i < manifest->sourcePaths.size(); ++i) {
        if (i) out += ", ";
        out += "\"" + manifest->sourcePaths[i] + "\"";
    }
    out += "]\n";
    if (!pkgWriteTextFile(manifestPath, out)) {
        reportError("cannot write '" + manifestPath + "'");
        return 1;
    }
    std::cout << "removed " << name << '\n';
    return 0;
}

int commandPkgList() {
    std::string dir = packagesDir();
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) {
        std::cout << "(no packages installed)\n";
        return 0;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_directory()) continue;
        std::string name = entry.path().filename().string();
        for (const auto& verEntry : std::filesystem::directory_iterator(entry.path(), ec)) {
            if (ec) break;
            if (!verEntry.is_directory()) continue;
            std::cout << name << " " << verEntry.path().filename().string() << '\n';
        }
    }
    return 0;
}

int commandPkgInstall() {
    std::string manifestPath = "vyx-pkg.toml";
    std::string text = readTextFile(manifestPath);
    if (text.empty()) {
        reportError("no vyx-pkg.toml found (run 'vyx pkg init' first)");
        return 1;
    }
    auto manifest = parsePackageManifest(text);
    if (!manifest) {
        reportError("invalid vyx-pkg.toml");
        return 1;
    }
    if (!ensureDir(packagesDir())) {
        reportError("cannot create packages directory '" + packagesDir() + "'");
        return 1;
    }
    for (const auto& [depName, depVer] : manifest->dependencies) {
        std::string pkgDir = packagesDir() + "/" + depName + "/" + depVer;
        std::error_code ec;
        if (std::filesystem::exists(pkgDir, ec)) continue;
        std::string localSrc = "packages/" + depName;
        if (std::filesystem::exists(localSrc, ec)) {
            std::filesystem::create_directories(packagesDir() + "/" + depName, ec);
            copyDirRecursive(localSrc, pkgDir);
            std::cout << "installed " << depName << " " << depVer << " (from local)\n";
        } else {
            std::cout << "skipped " << depName << " " << depVer << " (not found locally)\n";
        }
    }
    return 0;
}

int commandPkg() {
    std::cout << "vyx pkg <init|add|remove|list|install>\n";
    return 0;
}


}  // namespace vyx
