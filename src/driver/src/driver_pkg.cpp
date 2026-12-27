#include "vyx/driver/driver_core.hpp"
#include "vyx/driver/driver_pkg.hpp"
#include "vyx/support/package.hpp"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace vyx {

namespace {

bool pkgWriteTextFile(const std::string& path, const std::string& text) {
    std::ofstream out(path, std::ios::binary);
    if (!out) return false;
    out << text;
    return static_cast<bool>(out);
}

std::string manifestToVyxPkg(const PackageManifest& m) {
    std::string out = "let name = \"" + m.name + "\"\n";
    out += "let version = \"" + m.version + "\"\n";
    out += "let deps = {\n";
    for (const auto& [depName, depVer] : m.dependencies) {
        out += "    \"" + depName + "\" = \"" + depVer + "\"\n";
    }
    out += "}\n";
    out += "let sources = [";
    for (std::size_t i = 0; i < m.sourcePaths.size(); ++i) {
        if (i) out += ", ";
        out += "\"" + m.sourcePaths[i] + "\"";
    }
    out += "]\n";
    if (m.onResolve) out += "let onResolve = \"" + *m.onResolve + "\"\n";
    if (m.onBuild) out += "let onBuild = \"" + *m.onBuild + "\"\n";
    if (m.onCache) out += "let onCache = \"" + *m.onCache + "\"\n";
    return out;
}

std::optional<PackageManifest> loadVyxPkg(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return parseVyxPkg(text, path);
}

}  // namespace

int commandPkgInit(const std::string& path) {
    std::string manifestPath = path + "/vyx.pkg";
    std::string manifest = R"""(
let name = "mypackage"
let version = "0.1.0"
let deps = {}
let sources = ["src"]
)""";
    if (!pkgWriteTextFile(manifestPath, manifest)) {
        reportError("cannot write '" + manifestPath + "'");
        return 1;
    }
    std::cout << "wrote " << manifestPath << '\n';
    return 0;
}

int commandPkgAdd(const std::string& name, const std::string& version) {
    std::string manifestPath = "vyx.pkg";
    std::string text;
    {
        std::ifstream in(manifestPath, std::ios::binary);
        if (!in) {
            reportError("no vyx.pkg found (run 'vyx pkg init' first)");
            return 1;
        }
        text = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    auto manifest = parseVyxPkg(text, manifestPath);
    if (!manifest) {
        reportError("invalid vyx.pkg");
        return 1;
    }
    std::string ver = version.empty() ? "*" : version;
    manifest->dependencies[name] = ver;
    if (!pkgWriteTextFile(manifestPath, manifestToVyxPkg(*manifest))) {
        reportError("cannot write '" + manifestPath + "'");
        return 1;
    }
    std::cout << "added " << name << " " << ver << '\n';
    return 0;
}

int commandPkgRemove(const std::string& name) {
    std::string manifestPath = "vyx.pkg";
    std::string text;
    {
        std::ifstream in(manifestPath, std::ios::binary);
        if (!in) {
            reportError("no vyx.pkg found");
            return 1;
        }
        text = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    auto manifest = parseVyxPkg(text, manifestPath);
    if (!manifest) {
        reportError("invalid vyx.pkg");
        return 1;
    }
    if (manifest->dependencies.erase(name) == 0) {
        reportError("dependency '" + name + "' not found");
        return 1;
    }
    if (!pkgWriteTextFile(manifestPath, manifestToVyxPkg(*manifest))) {
        reportError("cannot write '" + manifestPath + "'");
        return 1;
    }
    std::cout << "removed " << name << '\n';
    return 0;
}

int commandPkgList() {
    std::string dir = storeDir();
    std::error_code ec;
    if (!std::filesystem::exists(dir, ec)) {
        std::cout << "(no packages in store)\n";
        return 0;
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec)) {
        if (ec) break;
        if (!entry.is_directory()) continue;
        std::string hash = entry.path().filename().string();
        std::string manifestPath = dir + "/" + hash + "/vyx.pkg";
        auto manifest = loadVyxPkg(manifestPath);
        if (manifest) {
            std::cout << manifest->name << " " << manifest->version << " (" << hash << ")\n";
        } else {
            std::cout << "<unknown> (" << hash << ")\n";
        }
    }
    return 0;
}

int commandPkgInstall() {
    std::string manifestPath = "vyx.pkg";
    std::string text;
    {
        std::ifstream in(manifestPath, std::ios::binary);
        if (!in) {
            reportError("no vyx.pkg found (run 'vyx pkg init' first)");
            return 1;
        }
        text = std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    }
    auto manifest = parseVyxPkg(text, manifestPath);
    if (!manifest) {
        reportError("invalid vyx.pkg");
        return 1;
    }
    for (const auto& [depName, depVer] : manifest->dependencies) {
        if (depVer == "*") continue;
        std::string depManifest;
        for (const std::string& sp : {"."}) {
            std::string path = sp + "/" + depName + "/vyx.pkg";
            std::ifstream test(path);
            if (static_cast<bool>(test)) {
                depManifest = path;
                break;
            }
        }
        if (depManifest.empty()) {
            std::cout << "skipped " << depName << " " << depVer << " (no local source)\n";
            continue;
        }
        std::string depText;
        {
            std::ifstream din(depManifest, std::ios::binary);
            if (!din) continue;
            depText = std::string((std::istreambuf_iterator<char>(din)), std::istreambuf_iterator<char>());
        }
        auto depManifestParsed = parseVyxPkg(depText, depManifest);
        if (!depManifestParsed) continue;
        if (depVer != "*" && depManifestParsed->version != depVer) {
            std::cout << "skipped " << depName << " " << depVer
                      << " (version mismatch: found " << depManifestParsed->version << ")\n";
            continue;
        }
        std::string hash = pkgHash(depManifestParsed->name, depManifestParsed->version,
                                   depManifestParsed->dependencies);
        if (!pkgInStore(hash)) {
            auto slash = depManifest.find_last_of("\\/");
            std::string depSrcDir = (slash != std::string::npos)
                                        ? depManifest.substr(0, slash)
                                        : ".";
            storePackage(hash, depSrcDir);
            std::cout << "stored " << depName << " " << depVer << " (" << hash << ")\n";
        } else {
            std::cout << "already in store " << depName << " " << depVer << " (" << hash << ")\n";
        }
    }
    return 0;
}

int commandPkg() {
    std::cout << "vyx pkg <init|add|remove|list|install>\n";
    return 0;
}


}  // namespace vyx
