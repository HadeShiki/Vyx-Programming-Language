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
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

namespace vyx {

namespace {

/* Value a manifest binding can hold while being evaluated. */
using PkgValue = std::variant<std::monostate, bool, std::int64_t, double, std::string,
                             std::vector<std::string>, std::map<std::string, std::string>>;

const PkgValue* envFind(const std::unordered_map<std::string, PkgValue>& env,
                        const std::string& name) {
    auto it = env.find(name);
    return it == env.end() ? nullptr : &it->second;
}

bool valueToString(const PkgValue& value, std::string& out) {
    return std::visit([&](const auto& v) -> bool {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::monostate>) {
            out = "";
            return true;
        } else if constexpr (std::is_same_v<T, bool>) {
            out = v ? "true" : "false";
            return true;
        } else if constexpr (std::is_same_v<T, std::int64_t>) {
            out = std::to_string(v);
            return true;
        } else if constexpr (std::is_same_v<T, double>) {
            std::ostringstream oss;
            oss << v;
            out = oss.str();
            return true;
        } else if constexpr (std::is_same_v<T, std::string>) {
            out = v;
            return true;
        } else {
            return false;
        }
    }, value);
}

bool valueToNumber(const PkgValue& value, double& out) {
    return std::visit([&](const auto& v) -> bool {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, std::int64_t>) {
            out = static_cast<double>(v);
            return true;
        } else if constexpr (std::is_same_v<T, double>) {
            out = v;
            return true;
        } else {
            return false;
        }
    }, value);
}

bool valueToBool(const PkgValue& value, bool& out) {
    return std::visit([&](const auto& v) -> bool {
        using T = std::decay_t<decltype(v)>;
        if constexpr (std::is_same_v<T, bool>) {
            out = v;
            return true;
        } else if constexpr (std::is_same_v<T, std::int64_t>) {
            out = v != 0;
            return true;
        } else if constexpr (std::is_same_v<T, double>) {
            out = v != 0;
            return true;
        } else {
            return false;
        }
    }, value);
}

bool evalBinary(const std::string& op, const PkgValue& lhs, const PkgValue& rhs,
                PkgValue& out, std::string& error);

bool evalExpr(const ast::BaseExpr* expr,
              const std::unordered_map<std::string, PkgValue>& env, PkgValue& out,
              std::string& error) {
    if (const auto* lit = dynamic_cast<const ast::LiteralExpr*>(expr)) {
        return std::visit([&](const auto& v) -> bool {
            using T = std::decay_t<decltype(v)>;
            if constexpr (std::is_same_v<T, std::monostate>) {
                out = PkgValue{std::string{}};
                return true;
            } else if constexpr (std::is_same_v<T, bool>) {
                out = PkgValue{v};
                return true;
            } else if constexpr (std::is_same_v<T, std::int64_t>) {
                out = PkgValue{v};
                return true;
            } else if constexpr (std::is_same_v<T, double>) {
                out = PkgValue{v};
                return true;
            } else if constexpr (std::is_same_v<T, std::string>) {
                out = PkgValue{v};
                return true;
            } else {
                return false;
            }
        }, lit->value);
    }
    if (const auto* id = dynamic_cast<const ast::IdentifierExpr*>(expr)) {
        const PkgValue* value = envFind(env, id->name);
        if (!value) {
            error = "unknown name '" + id->name + "' in manifest";
            return false;
        }
        out = *value;
        return true;
    }
    if (const auto* unary = dynamic_cast<const ast::UnaryExpr*>(expr)) {
        PkgValue operand;
        if (!evalExpr(unary->operand.get(), env, operand, error)) return false;
        if (unary->op == "-") {
            double n;
            if (!valueToNumber(operand, n)) {
                error = "cannot negate a non-numeric manifest value";
                return false;
            }
            out = PkgValue{-n};
            return true;
        }
        if (unary->op == "!") {
            bool b;
            if (!valueToBool(operand, b)) {
                error = "cannot negate a non-boolean manifest value";
                return false;
            }
            out = PkgValue{!b};
            return true;
        }
        error = "unsupported unary operator '" + unary->op + "' in manifest";
        return false;
    }
    if (const auto* binary = dynamic_cast<const ast::BinaryExpr*>(expr)) {
        PkgValue lhs, rhs;
        if (!evalExpr(binary->left.get(), env, lhs, error)) return false;
        if (!evalExpr(binary->right.get(), env, rhs, error)) return false;
        return evalBinary(binary->op, lhs, rhs, out, error);
    }
    if (const auto* conditional = dynamic_cast<const ast::ConditionalExpr*>(expr)) {
        PkgValue condition;
        if (!evalExpr(conditional->condition.get(), env, condition, error)) return false;
        bool b = false;
        if (!valueToBool(condition, b)) {
            error = "manifest conditional condition is not boolean";
            return false;
        }
        const ast::BaseExpr* pick = b ? conditional->thenExpr.get() : conditional->elseExpr.get();
        return evalExpr(pick, env, out, error);
    }
    if (const auto* array = dynamic_cast<const ast::ArrayLiteralExpr*>(expr)) {
        std::vector<std::string> values;
        values.reserve(array->elements.size());
        for (const auto& element : array->elements) {
            PkgValue item;
            if (!evalExpr(element.get(), env, item, error)) return false;
            std::string text;
            if (!valueToString(item, text)) {
                error = "manifest array elements must be scalars";
                return false;
            }
            values.push_back(text);
        }
        out = PkgValue{std::move(values)};
        return true;
    }
    if (const auto* dict = dynamic_cast<const ast::DictLiteralExpr*>(expr)) {
        std::map<std::string, std::string> entries;
        for (const auto& [key, value] : dict->entries) {
            PkgValue keyValue, valueValue;
            if (!evalExpr(key.get(), env, keyValue, error)) return false;
            if (!evalExpr(value.get(), env, valueValue, error)) return false;
            std::string keyText, valueText;
            if (!valueToString(keyValue, keyText) || !valueToString(valueValue, valueText)) {
                error = "manifest dict entries must be scalar";
                return false;
            }
            entries.emplace(std::move(keyText), std::move(valueText));
        }
        out = PkgValue{std::move(entries)};
        return true;
    }
    error = "unsupported expression in manifest";
    return false;
}

bool evalBinary(const std::string& op, const PkgValue& lhs, const PkgValue& rhs,
                PkgValue& out, std::string& error) {
    if (op == "+") {
        double ln, rn;
        if (valueToNumber(lhs, ln) && valueToNumber(rhs, rn)) {
            out = PkgValue{ln + rn};
            return true;
        }
        std::string ls, rs;
        if (valueToString(lhs, ls) && valueToString(rhs, rs)) {
            out = PkgValue{ls + rs};
            return true;
        }
        error = "cannot add manifest operands";
        return false;
    }
    double ln = 0, rn = 0;
    if (valueToNumber(lhs, ln) && valueToNumber(rhs, rn)) {
        if (op == "-") out = PkgValue{ln - rn};
        else if (op == "*") out = PkgValue{ln * rn};
        else if (op == "/") {
            if (rn == 0) {
                error = "division by zero in manifest";
                return false;
            }
            out = PkgValue{ln / rn};
        } else if (op == "==") out = PkgValue{ln == rn};
        else if (op == "!=") out = PkgValue{ln != rn};
        else if (op == "<") out = PkgValue{ln < rn};
        else if (op == ">") out = PkgValue{ln > rn};
        else if (op == "<=") out = PkgValue{ln <= rn};
        else if (op == ">=") out = PkgValue{ln >= rn};
        else if (op == "&&") out = PkgValue{ln != 0 && rn != 0};
        else if (op == "||") out = PkgValue{ln != 0 || rn != 0};
        else {
            error = "unsupported operator '" + op + "' in manifest";
            return false;
        }
        return true;
    }
    std::string ls, rs;
    if (valueToString(lhs, ls) && valueToString(rhs, rs)) {
        if (op == "==") out = PkgValue{ls == rs};
        else if (op == "!=") out = PkgValue{ls != rs};
        else if (op == "<") out = PkgValue{ls < rs};
        else if (op == ">") out = PkgValue{ls > rs};
        else if (op == "<=") out = PkgValue{ls <= rs};
        else if (op == ">=") out = PkgValue{ls >= rs};
        else {
            error = "unsupported operator '" + op + "' for strings in manifest";
            return false;
        }
        return true;
    }
    error = "operator '" + op + "' type mismatch in manifest";
    return false;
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

    /* Evaluate top-level bindings in order so computed fields work, while
       staying lenient about irrelevant bindings that cannot be evaluated. */
    std::unordered_map<std::string, PkgValue> env;
    const std::set<std::string> fieldNames = {
        "name", "version", "deps", "dependencies", "sources", "sourcePaths"};
    for (const auto& stmt : mod.statements) {
        const auto* letStmt = dynamic_cast<const ast::LetStmt*>(stmt.get());
        if (!letStmt || !letStmt->initializer) continue;
        PkgValue value;
        std::string error;
        if (!evalExpr(letStmt->initializer.get(), env, value, error)) {
            if (fieldNames.count(letStmt->name)) return std::nullopt;
            continue;
        }
        env.emplace(letStmt->name, std::move(value));
    }

    auto nameIt = env.find("name");
    if (nameIt == env.end()) return std::nullopt;
    if (!valueToString(nameIt->second, manifest.name) || manifest.name.empty())
        return std::nullopt;

    manifest.version = "0.0.1";
    if (auto verIt = env.find("version"); verIt != env.end()) {
        std::string version;
        if (valueToString(verIt->second, version)) manifest.version = version;
    }

    if (auto depsIt = env.find("deps"); depsIt != env.end()) {
        if (std::holds_alternative<std::map<std::string, std::string>>(depsIt->second))
            manifest.dependencies =
                std::get<std::map<std::string, std::string>>(depsIt->second);
    } else if (auto depIt = env.find("dependencies"); depIt != env.end()) {
        if (std::holds_alternative<std::map<std::string, std::string>>(depIt->second))
            manifest.dependencies =
                std::get<std::map<std::string, std::string>>(depIt->second);
    }

    if (auto sourcesIt = env.find("sources"); sourcesIt != env.end()) {
        if (std::holds_alternative<std::vector<std::string>>(sourcesIt->second))
            manifest.sourcePaths =
                std::get<std::vector<std::string>>(sourcesIt->second);
    } else if (auto pathIt = env.find("sourcePaths"); pathIt != env.end()) {
        if (std::holds_alternative<std::vector<std::string>>(pathIt->second))
            manifest.sourcePaths =
                std::get<std::vector<std::string>>(pathIt->second);
    }

    for (const auto& fn : mod.functions) {
        if (fn.name == "onResolve") manifest.onResolve = fn.name;
        else if (fn.name == "onBuild") manifest.onBuild = fn.name;
        else if (fn.name == "onCache") manifest.onCache = fn.name;
    }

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

