#include "sema/module_resolver.hpp"

#include "backend/vm/bytecode_emitter.hpp"
#include "backend/vm/bundle.hpp"
#include "frontend/lexer.hpp"
#include "frontend/parser.hpp"
#include "ir/lowering.hpp"
#include "sema/semantic.hpp"
#include "support/diagnostic.hpp"
#include "support/source.hpp"

#include <fstream>
#include <sys/stat.h>

namespace vyx {

ModuleResolver::ModuleResolver(std::vector<std::string> searchPaths)
    : searchPaths_(std::move(searchPaths)) {}

void ModuleResolver::addSearchPath(std::string path) {
    searchPaths_.push_back(std::move(path));
}

std::string ModuleResolver::resolveSource(const std::string& importPath,
                                          const std::string& importerPath) const {
    // Try relative to importer's directory first.
    if (!importerPath.empty()) {
        std::size_t slash = importerPath.find_last_of("\\/");
        std::string dir = (slash == std::string::npos) ? "" : importerPath.substr(0, slash + 1);
        std::string candidate = dir + importPath;
        std::ifstream test(candidate);
        if (test) return candidate;
    }
    // Then search paths.
    for (const std::string& sp : searchPaths_) {
        std::string candidate = sp + importPath;
        std::ifstream test(candidate);
        if (test) return candidate;
    }
    return "";
}

std::string ModuleResolver::cachePathFor(const std::string& sourcePath) const {
    std::size_t dot = sourcePath.find_last_of('.');
    if (dot == std::string::npos) return sourcePath + ".vxx";
    return sourcePath.substr(0, dot) + ".vxx";
}

bool ModuleResolver::sourceNewerThanCache(const std::string& sourcePath,
                                          const std::string& cachePath) const {
    struct stat sourceStat = {};
    struct stat cacheStat = {};
    if (stat(sourcePath.c_str(), &sourceStat) != 0) return true;
    if (stat(cachePath.c_str(), &cacheStat) != 0) return true;
    return sourceStat.st_mtime > cacheStat.st_mtime;
}

bool ModuleResolver::compileModule(const std::string& sourcePath, vm::BytecodeModule& out,
                                   std::string& error) {
    std::ifstream in(sourcePath, std::ios::binary);
    if (!in) {
        error = "cannot open '" + sourcePath + "'";
        return false;
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());

    SourceBuffer source(sourcePath, std::move(text));
    DiagnosticEngine diagnostics(&source);
    Lexer lexer(source, diagnostics);
    Parser parser(lexer.scanAll(), diagnostics);
    ast::Module module = parser.parseModule();
    if (diagnostics.hasErrors()) {
        error = diagnostics.render();
        return false;
    }
    SemanticAnalyzer analyzer(diagnostics);
    if (!analyzer.analyze(module)) {
        error = diagnostics.render();
        return false;
    }
    ir::Module irModule = lowerToIr(module);
    out = emitBytecode(irModule);
    return true;
}

bool ModuleResolver::loadModule(const std::string& sourcePath, vm::BytecodeModule& out,
                                std::string& error) {
    if (hasCircularImport(sourcePath)) {
        error = "circular import detected: '" + sourcePath + "'";
        return false;
    }
    markLoading(sourcePath);

    std::string cachePath = cachePathFor(sourcePath);

    if (!sourceNewerThanCache(sourcePath, cachePath)) {
        if (vm::loadBundle(cachePath, out, error)) {
            unmarkLoading(sourcePath);
            return true;
        }
        // Cache invalid or unreadable; fall through to recompile.
    }

    if (!compileModule(sourcePath, out, error)) {
        unmarkLoading(sourcePath);
        return false;
    }

    std::string saveError;
    if (!vm::saveBundle(out, cachePath, saveError)) {
        // Non-fatal: cache write failure shouldn't stop compilation.
        (void)saveError;
    }

    unmarkLoading(sourcePath);
    return true;
}

bool ModuleResolver::hasCircularImport(const std::string& path) const {
    return loading_.find(path) != loading_.end();
}

void ModuleResolver::markLoading(const std::string& path) {
    loading_.insert(path);
}

void ModuleResolver::unmarkLoading(const std::string& path) {
    loading_.erase(path);
}

}
