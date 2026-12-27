#include "vyx/driver/driver_core.hpp"
#include "vyx/driver/driver_pkg.hpp"
#include "vyx/support/package.hpp"

#include <cctype>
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

namespace {

bool isGitUrl(const std::string& url) {
    std::string lower = url;
    for (auto& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    if (lower.size() >= 4 && lower.compare(lower.size() - 4, 4, ".git") == 0) return true;
    if (lower.find("github.com") != std::string::npos) return true;
    if (lower.rfind("git@", 0) == 0) return true;
    if (lower.rfind("git://", 0) == 0) return true;
    if (lower.find("gitlab.com") != std::string::npos) return true;
    if (lower.find("bitbucket.org") != std::string::npos) return true;
    /* Local filesystem paths that git can clone from. */
    if (lower.rfind("file://", 0) == 0) return true;
    std::error_code ec;
    if (std::filesystem::is_directory(url, ec)) return true;
    return false;
}

std::string repoNameFromUrl(const std::string& url) {
    std::string name = url;
    auto atPos = name.find_last_of('@');
    if (atPos != std::string::npos) name = name.substr(atPos + 1);
    if (name.size() >= 4 && name.compare(name.size() - 4, 4, ".git") == 0)
        name = name.substr(0, name.size() - 4);
    auto lastSlash = name.find_last_of("\\/");
    if (lastSlash != std::string::npos) name = name.substr(lastSlash + 1);
    return name;
}

int cloneUrlToPackages(const std::string& url, const std::string& packagesDir,
                       std::string& targetDir, std::string& error) {
    std::string dirName = repoNameFromUrl(url);
    if (dirName.empty()) {
        error = "cannot derive directory name from URL '" + url + "'";
        return 1;
    }
    targetDir = packagesDir + "/" + dirName;
    std::string cmd = "git clone --depth 1 \"" + url + "\" \"" + targetDir + "\"";
    if (std::system(cmd.c_str()) != 0) {
        error = "git clone failed for '" + url + "'";
        return 1;
    }
    return 0;
}

}  // namespace

int commandPkgInstallFromUrl(const std::string& url) {
    if (!isGitUrl(url)) {
        reportError("unsupported URL scheme (only git URLs supported): '" + url + "'");
        return 1;
    }

    std::string packagesDir = "packages";
    std::error_code ec;
    if (!std::filesystem::exists(packagesDir, ec)) {
        std::filesystem::create_directories(packagesDir, ec);
    }

    /* Fast path: if the repo already exists under its repo name and is in the
       store, skip cloning entirely. */
    std::string repoDir = packagesDir + "/" + repoNameFromUrl(url);
    std::string existingManifestPath = repoDir + "/vyx.pkg";
    {
        auto existing = loadVyxPkg(existingManifestPath);
        if (existing) {
            std::string hash = pkgHash(existing->name, existing->version, existing->dependencies);
            if (pkgInStore(hash)) {
                std::cout << "already in store " << existing->name << " " << existing->version
                          << " (" << hash << ")\n";
                return 0;
            }
        }
    }

    std::string targetDir;
    std::string cloneError;
    if (cloneUrlToPackages(url, packagesDir, targetDir, cloneError) != 0) {
        reportError(cloneError);
        return 1;
    }

    std::string manifestPath = targetDir + "/vyx.pkg";
    auto manifest = loadVyxPkg(manifestPath);
    if (!manifest) {
        reportError("no vyx.pkg found in '" + url + "'");
        return 1;
    }

    /* Rename the clone to the package's declared name so the resolver can find
       it via <packages>/<name>/vyx.pkg. */
    if (manifest->name != repoNameFromUrl(url)) {
        std::string desiredDir = packagesDir + "/" + manifest->name;
        std::error_code renameEc;
        std::filesystem::rename(targetDir, desiredDir, renameEc);
        if (!renameEc) targetDir = desiredDir;
    }

    std::string hash = pkgHash(manifest->name, manifest->version, manifest->dependencies);
    if (!pkgInStore(hash)) {
        std::string stored = storePackage(hash, targetDir);
        if (stored.empty()) {
            reportError("failed to store package '" + manifest->name + "'");
            return 1;
        }
        std::cout << "installed " << manifest->name << " " << manifest->version
                  << " from " << url << " (" << hash << ")\n";
    } else {
        std::cout << "already in store " << manifest->name << " " << manifest->version
                  << " (" << hash << ")\n";
    }
    return 0;
}

int commandPkg() {
    std::cout << "vyx pkg <init|add|remove|list|install>\n"
              << "  vyx pkg install <url>  install from a git URL (cloned into packages/, "
                 "content-added to .vyx-store)\n"
              << "  vyx pkg install        install deps from vyx.pkg into .vyx-store\n";
    return 0;
}


}  // namespace vyx
