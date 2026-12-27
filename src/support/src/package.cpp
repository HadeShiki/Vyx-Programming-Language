#include "vyx/support/package.hpp"
#include "vyx/support/toml.hpp"

#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/sema/module_cache.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace vyx {

namespace {

/* Extract a string from a LiteralExpr, or nullopt if not a string literal. */
std::optional<std::string> litStr(const ast::BaseExpr* e) {
    if (const auto* lit = dynamic_cast<const ast::LiteralExpr*>(e)) {
        if (std::holds_alternative<std::string>(lit->value)) {
            return std::get<std::string>(lit->value);
        }
    }
    return std::nullopt;
}

/* Extract an int64 from a LiteralExpr. */
std::optional<std::int64_t> litInt(const ast::BaseExpr* e) {
    if (const auto* lit = dynamic_cast<const ast::LiteralExpr*>(e)) {
        if (std::holds_alternative<std::int64_t>(lit->value)) {
            return std::get<std::int64_t>(lit->value);
        }
    }
    return std::nullopt;
}

/* Extract a double from a LiteralExpr. */
std::optional<double> litDouble(const ast::BaseExpr* e) {
    if (const auto* lit = dynamic_cast<const ast::LiteralExpr*>(e)) {
        if (std::holds_alternative<double>(lit->value)) {
            return std::get<double>(lit->value);
        }
    }
    return std::nullopt;
}

/* Extract a bool from a LiteralExpr. */
std::optional<bool> litBool(const ast::BaseExpr* e) {
    if (const auto* lit = dynamic_cast<const ast::LiteralExpr*>(e)) {
        if (std::holds_alternative<bool>(lit->value)) {
            return std::get<bool>(lit->value);
        }
    }
    return std::nullopt;
}

/* Collect array elements as strings (each must be a string literal). */
std::optional<std::vector<std::string>> arrayOfStr(const ast::BaseExpr* e) {
    if (const auto* arr = dynamic_cast<const ast::ArrayLiteralExpr*>(e)) {
        std::vector<std::string> out;
        out.reserve(arr->elements.size());
        for (const auto& elem : arr->elements) {
            auto s = litStr(elem.get());
            if (!s) return std::nullopt;
            out.push_back(*s);
        }
        return out;
    }
    return std::nullopt;
}

/* Collect dict entries as string->string pairs (keys and values must be string
   literals). */
std::optional<std::map<std::string, std::string>> dictOfStrStr(
    const ast::BaseExpr* e) {
    if (const auto* dict = dynamic_cast<const ast::DictLiteralExpr*>(e)) {
        std::map<std::string, std::string> out;
        for (const auto& [k, v] : dict->entries) {
            auto ks = litStr(k.get());
            auto vs = litStr(v.get());
            if (!ks || !vs) return std::nullopt;
            out.emplace(*ks, *vs);
        }
        return out;
    }
    return std::nullopt;
}

}  // namespace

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

std::optional<PackageManifest> parseVyxPkg(const std::string& source,
                                           const std::string& filename) {
    PackageManifest manifest;

    SourceBuffer buf(filename, source);
    DiagnosticEngine diagnostics(&buf);
    Lexer lexer(buf, diagnostics);
    std::vector<Token> tokens = lexer.scanAll();
    Parser parser(std::move(tokens), diagnostics);
    ast::Module mod = parser.parseModule();

    if (diagnostics.hasErrors()) {
        return std::nullopt;
    }

    for (const auto& stmt : mod.statements) {
        if (const auto* letStmt = dynamic_cast<const ast::LetStmt*>(stmt.get())) {
            const std::string& name = letStmt->name;
            const ast::BaseExpr* init = letStmt->initializer.get();
            if (!init) continue;

            if (name == "name") {
                if (auto s = litStr(init)) manifest.name = *s;
            } else if (name == "version") {
                if (auto s = litStr(init)) manifest.version = *s;
                else if (auto i = litInt(init))
                    manifest.version = std::to_string(*i);
            } else if (name == "deps" || name == "dependencies") {
                if (auto d = dictOfStrStr(init)) {
                    manifest.dependencies = *d;
                }
            } else if (name == "sources" || name == "sourcePaths") {
                if (auto a = arrayOfStr(init)) manifest.sourcePaths = *a;
            } else if (name == "onResolve") {
                if (auto s = litStr(init)) manifest.onResolve = *s;
            } else if (name == "onBuild") {
                if (auto s = litStr(init)) manifest.onBuild = *s;
            } else if (name == "onCache") {
                if (auto s = litStr(init)) manifest.onCache = *s;
            }
        }
    }

    if (manifest.name.empty()) return std::nullopt;
    if (manifest.version.empty()) manifest.version = "0.0.1";
    return manifest;
}

/* --- Content-addressed package store --- */

/* Root of the content-addressed store. Respects VYX_PACKAGES_DIR env var,
   falls back to .vyx-store in cwd. */
std::string storeDir() {
    if (const char* env = std::getenv("VYX_PACKAGES_DIR")) return env;
    return ".vyx-store";
}

/* Content hash of a package: name + version + sorted dependency list. */
std::string pkgHash(const std::string& name, const std::string& version,
                           const std::map<std::string, std::string>& deps) {
    std::string s = name + "|" + version + "|";
    for (const auto& [k, v] : deps) s += k + "=" + v + ";";
    return hexEncode(fnv1a(s));
}

/* Path to a package inside the store. */
std::string storePath(const std::string& hash) {
    return storeDir() + "/" + hash;
}

/* Return true if a package with `hash` is already in the store. */
bool pkgInStore(const std::string& hash) {
    std::error_code ec;
    return std::filesystem::exists(storePath(hash) + "/vyx.pkg", ec);
}

/* Copy a package's source directory into the store at `hash`. Returns the
   store path on success, empty on failure. */
std::string storePackage(const std::string& hash, const std::string& sourceDir) {
    std::string dest = storePath(hash);
    std::error_code ec;
    std::filesystem::create_directories(dest, ec);
    if (ec) return "";
    for (const auto& entry :
         std::filesystem::recursive_directory_iterator(sourceDir, ec)) {
        if (ec) break;
        std::string rel = std::filesystem::relative(entry.path(), sourceDir).string();
        std::string dst = dest + "/" + rel;
        if (entry.is_directory()) {
            std::filesystem::create_directories(dst, ec);
        } else {
            std::filesystem::copy_file(entry.path(), dst,
                                       std::filesystem::copy_options::overwrite_existing,
                                       ec);
        }
    }
    return dest;
}

/* Read a file from a package in the store. Returns empty string if not found. */
std::string readStoreFile(const std::string& hash, const std::string& relPath) {
    std::ifstream in(storePath(hash) + "/" + relPath, std::ios::binary);
    if (!in) return "";
    return std::string((std::istreambuf_iterator<char>(in)),
                       std::istreambuf_iterator<char>());
}

}  // namespace vyx

