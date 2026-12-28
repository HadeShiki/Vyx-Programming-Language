#include "vyx/sema/module_resolver.hpp"
#include "vyx/sema/module_cache.hpp"
#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/ir/passes.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/support/package.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/bundle.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>
#include <sys/stat.h>
#include <utility>
#include "vyx/support/arena.hpp"
#include "vyx/vm/vm.hpp"

namespace vyx {

ModuleResolver::ModuleResolver(std::vector<std::string> searchPaths)
    : searchPaths_(std::move(searchPaths)) {}

void ModuleResolver::addSearchPath(std::string path) {
    searchPaths_.push_back(std::move(path));
}

void ModuleResolver::addPackageRoot(std::string path) {
    packageRoots_.push_back(std::move(path));
}

void ModuleResolver::registerNative(const std::string& name) {
    nativeFunctions_.insert(name);
}

std::string ModuleResolver::resolveSource(const std::string& importPath,
                                          const std::string& importerPath) {
    auto resolveOne = [](const std::string& candidate) -> std::string {
        std::ifstream direct(candidate);
        if (static_cast<bool>(direct)) return candidate;
        std::ifstream withExt(candidate + ".vyx");
        if (static_cast<bool>(withExt)) return candidate + ".vyx";
        return "";
    };

    if (!importerPath.empty()) {
        const std::size_t slash = importerPath.find_last_of("\\/");
        const std::string dir = (slash == std::string::npos) ? "" : importerPath.substr(0, slash + 1);
        const std::string resolved = resolveOne(dir + importPath);
        if (!resolved.empty()) return resolved;
    }
    for (const std::string& sp : searchPaths_) {
        std::string candidate;
        if (sp.empty() || sp == ".") {
            candidate = importPath;
        } else {
            candidate = sp;
            if (!candidate.empty() && candidate.back() != '/' && candidate.back() != '\\') {
                candidate += '/';
            }
            candidate += importPath;
        }
        const std::string resolved = resolveOne(candidate);
        if (!resolved.empty()) return resolved;
    }

    /* Package resolution: treat `importPath` as a package name. Resolve the
       package (and transitive deps) into the content-addressed store, then
       return the path to its entry module (<hash>/src/<name>.vyx). */
    if (!importPath.empty() && importPath[0] != '.' &&
        importPath.find(':') == std::string::npos &&
        importPath.find("\\/") == std::string::npos) {
        std::string pkgStore = resolvePackage(importPath,
                                              importerPath.empty() ? "."
                                                                 : importerPath.substr(0,
                                                                                         importerPath.find_last_of("\\/") + 1));
        if (!pkgStore.empty()) {
            std::string entry = pkgStore + "/src/" + importPath + ".vyx";
            std::ifstream test(entry);
            if (static_cast<bool>(test)) return entry;
            entry = pkgStore + "/" + importPath + ".vyx";
            std::ifstream test2(entry);
            if (static_cast<bool>(test2)) return entry;
        }
    }

    for (const std::string& root : packageRoots_) {
        std::error_code ec;
        for (const auto& entry : std::filesystem::directory_iterator(root, ec)) {
            if (!entry.is_directory()) continue;
            if (entry.path().filename().string() != importPath) continue;
            for (const auto& version : std::filesystem::directory_iterator(entry.path(), ec)) {
                if (!version.is_directory()) continue;
                for (const std::string& sub : {"", "src/"}) {
                    const std::string resolved = resolveOne(version.path().string() + "/" + sub + importPath);
                    if (!resolved.empty()) return resolved;
                }
            }
        }
    }
    return "";
}

std::string ModuleResolver::cachePathFor(const std::string& sourcePath) const {
    const std::size_t dot = sourcePath.find_last_of('.');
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

std::string ModuleResolver::readFileText(const std::string& path) const {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool ModuleResolver::parseSource(const std::string& sourcePath, SourceModule& out) const {
    out.path = sourcePath;
    out.source = SourceBuffer(sourcePath, readFileText(sourcePath));

    /* The engine points into `out.source`, so the buffer must outlive it. */
    DiagnosticEngine diagnostics(&out.source);
    Lexer lexer(out.source, diagnostics);
    std::vector<Token> tokens = lexer.scanAll();
    Parser parser(std::move(tokens), diagnostics);
    out.ast = parser.parseModule();

    if (diagnostics.hasErrors()) {
        out.parseError = diagnostics.render();
        return false;
    }
    return true;
}

bool ModuleResolver::parseSourceFromText(const std::string& source, const std::string& filename,
                                         SourceModule& out) const {
    out.path = filename;
    out.source = SourceBuffer(filename, source);

    DiagnosticEngine diagnostics(&out.source);
    Lexer lexer(out.source, diagnostics);
    Parser parser(lexer.scanAll(), diagnostics);
    out.ast = parser.parseModule();

    if (diagnostics.hasErrors()) {
        out.parseError = diagnostics.render();
        return false;
    }
    return true;
}

/* The set of names the compiler must treat as natives (so calls lower to
   CallNative): registered C natives plus every extern-lib function. */
std::unordered_set<std::string> ModuleResolver::effectiveNatives(
    const std::unordered_set<std::string>& registered,
    const ast::Module& ast) {
    auto set = registered;
    for (const auto& lib : ast.externLibs)
        for (const auto& fn : lib.functions) set.insert(fn.name);
    return set;
}

/* Collect extern fn names from every parsed unit into one set. */
std::unordered_set<std::string> ModuleResolver::collectExternFnNames(
    const std::vector<SourceModule>& units) {
    std::unordered_set<std::string> names;
    for (const auto& unit : units)
        for (const auto& lib : unit.ast.externLibs)
            for (const auto& fn : lib.functions) names.insert(fn.name);
    return names;
}

/* Collect extern libs from every parsed unit into one IR list. */
void ModuleResolver::collectExternLibs(const std::vector<SourceModule>& units,
                                       std::vector<ir::ExternLib>& out) {
    for (const auto& unit : units) collectExternLibs(unit.ast, out);
}

/* Collect extern libs from one AST module into the IR list. */
void ModuleResolver::collectExternLibs(const ast::Module& ast,
                                       std::vector<ir::ExternLib>& out) {
    for (const auto& astLib : ast.externLibs) {
        ir::ExternLib lib;
        lib.path = astLib.path;
        for (const auto& fn : astLib.functions) {
            ir::ExternLib::Fn ifn;
            ifn.name = fn.name;
            for (const auto& p : fn.parameters) ifn.paramTypes.push_back(p.annotation.value_or(""));
            ifn.returnType = fn.returnAnnotation;
            lib.functions.push_back(std::move(ifn));
        }
        out.push_back(std::move(lib));
    }
}

bool ModuleResolver::compileSource(const std::string& source, const std::string& filename,
                                   vm::BytecodeModule& out, std::string& error) {
    SourceModule unit;
    if (!parseSourceFromText(source, filename, unit)) {
        error = unit.parseError;
        return false;
    }

    DiagnosticEngine diagnostics(&unit.source);
    SemanticAnalyzer analyzer(diagnostics);
    const auto natives = effectiveNatives(nativeFunctions_, unit.ast);
    for (const std::string& name : natives) analyzer.registerExternalFunction(name, 0);
    if (!analyzer.analyze(unit.ast)) {
        error = diagnostics.render();
        return false;
    }

    ir::Module irModule = lowerToIr(unit.ast, natives, nullptr, unit.path);
    collectExternLibs(unit.ast, irModule.externLibs);

    /* Build a name→index map for this module so calls between its own
       functions can be retargeted. */
    std::unordered_map<std::string, int> indexByName;
    indexByName.reserve(irModule.functions.size());
    for (std::size_t i = 0; i < irModule.functions.size(); ++i) {
        indexByName[irModule.functions[i].name] = static_cast<int>(i);
    }
    if (!retargetCalls(irModule, indexByName, error)) return false;

    lastStats_ = ir::optimizeModule(irModule);

    std::string verifyError;
    if (!ir::verifyModule(irModule, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }

    out = emitBytecode(irModule);
    return true;
}

bool ModuleResolver::lowerSourceToIr(const std::string& source, const std::string& filename,
                                     ir::Module& out, std::string& error) {
    SourceModule unit;
    if (!parseSourceFromText(source, filename, unit)) {
        error = unit.parseError;
        return false;
    }

    DiagnosticEngine diagnostics(&unit.source);
    SemanticAnalyzer analyzer(diagnostics);
    for (const std::string& name : nativeFunctions_) {
        analyzer.registerExternalFunction(name, 0);
    }
    if (!analyzer.analyze(unit.ast)) {
        error = diagnostics.render();
        return false;
    }

    ir::Module irModule = lowerToIr(unit.ast, nativeFunctions_, nullptr, unit.path);

    std::unordered_map<std::string, int> indexByName;
    indexByName.reserve(irModule.functions.size());
    for (std::size_t i = 0; i < irModule.functions.size(); ++i) {
        indexByName[irModule.functions[i].name] = static_cast<int>(i);
    }
    if (!retargetCalls(irModule, indexByName, error)) return false;

    lastStats_ = ir::optimizeModule(irModule);

    std::string verifyError;
    if (!ir::verifyModule(irModule, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }

    out = std::move(irModule);
    return true;
}

bool ModuleResolver::compileModule(const std::string& sourcePath,
                                   const std::unordered_map<std::string, int>& externalFunctions,
                                   vm::BytecodeModule& out, std::string& error) {
    SourceModule unit;
    if (!parseSource(sourcePath, unit)) {
        error = unit.parseError;
        return false;
    }

    DiagnosticEngine diagnostics(&unit.source);
    SemanticAnalyzer analyzer(diagnostics);
    for (const auto& kv : externalFunctions) analyzer.registerExternalFunction(kv.first, kv.second);
    const auto natives = effectiveNatives(nativeFunctions_, unit.ast);
    for (const std::string& name : natives) analyzer.registerExternalFunction(name, 0);
    if (!analyzer.analyze(unit.ast)) {
        error = diagnostics.render();
        return false;
    }

    ir::Module irModule = lowerToIr(unit.ast, natives, nullptr, unit.path);
    collectExternLibs(unit.ast, irModule.externLibs);

    /* Build a name→index map for this module so calls between its own
       functions can be retargeted. */
    std::unordered_map<std::string, int> indexByName;
    indexByName.reserve(irModule.functions.size());
    for (std::size_t i = 0; i < irModule.functions.size(); ++i) {
        indexByName[irModule.functions[i].name] = static_cast<int>(i);
    }
    if (!retargetCalls(irModule, indexByName, error)) return false;

    lastStats_ = ir::optimizeModule(irModule);

    std::string verifyError;
    if (!ir::verifyModule(irModule, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }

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

    const std::string cachePath = cachePathFor(sourcePath);

    if (!sourceNewerThanCache(sourcePath, cachePath)) {
        if (vm::loadBundle(cachePath, out, error)) {
            unmarkLoading(sourcePath);
            return true;
        }
    }

    if (!compileModule(sourcePath, {}, out, error)) {
        unmarkLoading(sourcePath);
        return false;
    }

    std::string saveError;
    (void)vm::saveBundle(out, cachePath, saveError);

    unmarkLoading(sourcePath);
    return true;
}

void ModuleResolver::collectSources(const std::string& path, const std::string& importerPath,
                                    std::vector<SourceModule>& out,
                                    std::unordered_set<std::string>& visited,
                                    std::vector<std::string>& stack, std::string& error,
                                     bool isRoot) {
    std::string resolved;
    if (isRoot) {
        std::ifstream test(path);
        resolved = static_cast<bool>(test) ? path : resolveSource(path, importerPath);
    } else {
        resolved = resolveSource(path, importerPath);
    }
    if (resolved.empty()) {
        error = lastError_.empty() ? ("module '" + path + "' not found") : lastError_;
        return;
    }
    const auto cycleStart = std::find(stack.begin(), stack.end(), resolved);
    if (cycleStart != stack.end()) {
        std::string cycle = resolved;
        for (auto it = std::next(cycleStart); it != stack.end(); ++it) {
            cycle += " -> ";
            cycle += *it;
        }
        cycle += " -> " + resolved;
        error = "circular import detected: " + cycle;
        return;
    }
    if (!visited.insert(resolved).second) return;

    SourceModule unit;
    const bool ok = parseSource(resolved, unit);

    std::vector<std::string> imports;
    if (ok) {
        for (const auto& stmt : unit.ast.statements) {
            if (const auto* imp = dynamic_cast<const ast::ImportStmt*>(stmt.get())) {
                imports.push_back(imp->path);
            }
        }
    }

    out.push_back(std::move(unit));
    stack.push_back(resolved);
    for (const std::string& import : imports) {
        collectSources(import, resolved, out, visited, stack, error, false);
        if (!error.empty()) return;
    }
    stack.pop_back();
}

bool ModuleResolver::loadIrProgram(const std::string& mainPath, ir::Module& out,
                                   std::string& error, VyxGCMode* gcModeOut,
                                   bool printTotal) {
    g_profile.enable();
    std::vector<SourceModule> modules;
    std::unordered_set<std::string> visited;
    std::vector<std::string> stack;
    std::string resolutionError;
    collectSources(mainPath, "", modules, visited, stack, resolutionError, true);

    if (!resolutionError.empty()) {
        error = resolutionError;
        return false;
    }
    if (modules.empty()) {
        error = "cannot load program from '" + mainPath + "'";
        return false;
    }
    for (const SourceModule& unit : modules) {
        if (!unit.parseError.empty()) {
            error = unit.parseError;
            return false;
        }
    }

    const std::string mainResolved = modules[0].path;
    g_profile.mark("collect sources");
    const std::string cacheDir = ensureCacheDir(mainPath);

    /* Extract GC mode from the main module's ![gc(...)] attribute. */
    if (gcModeOut) {
        *gcModeOut = VYX_GC_MODE_TRACING;
        for (const auto& attr : modules[0].ast.attributes) {
            if (attr.name == "gc" && attr.args.size() == 1) {
                if (attr.args[0] == "manual") *gcModeOut = VYX_GC_MODE_MANUAL;
                else if (attr.args[0] == "tracing") *gcModeOut = VYX_GC_MODE_TRACING;
            }
        }
    }

    /* Every function declared anywhere, plus every native function, so a
       module can call into a sibling module or a C native: sema only needs
       to know that the name exists. */
    std::unordered_set<std::string> declared;
    for (const SourceModule& unit : modules) {
        for (const auto& fn : unit.ast.functions) declared.insert(fn.name);
    }
    for (const std::string& name : nativeFunctions_) declared.insert(name);
    /* Extern-lib functions are callable and must resolve in sema. */
    for (const std::string& name : collectExternFnNames(modules)) declared.insert(name);

    /* Merged-program fast path: if the combined source hash matches a cached
       optimized IR, skip parsing/sema/lowering/merge/optimize entirely. */
    auto computeCombinedHash = [&]() {
        std::uint64_t combined = 0;
        for (const SourceModule& unit : modules) {
            std::uint64_t h = fnv1a(unit.path);
            h ^= fnv1a(unit.source.text()) * 1099511628211ull;
            combined ^= h + 0x9e3779b97f4a7c15ull + (combined << 6) + (combined >> 2);
        }
        return combined;
    };
    const std::uint64_t combinedHash = computeCombinedHash();
    g_profile.mark("prepare cache");
    {
        ir::Module merged;
        if (loadModuleCache(cacheDir + "/merged.cache", combinedHash, merged)) {
            out = std::move(merged);
            g_profile.mark("merged cache hit");
            if (printTotal) g_profile.total();
            return true;
        }
    }
    g_profile.mark("cache miss");

    support::Arena arena;
    std::vector<ir::Module, support::ArenaAllocator<ir::Module>> lowered{
        support::ArenaAllocator<ir::Module>(&arena)};
    lowered.reserve(modules.size());
    std::vector<char> fromCache(modules.size(), 0);
    std::uint64_t sema_ns = 0, lower_ns = 0, prep_ns = 0, save_ns = 0;
    AsyncModuleCacheWriter cacheWriter;  // per-module writes off the critical path

    for (std::size_t mi = 0; mi < modules.size(); ++mi) {
        SourceModule& unit = modules[mi];
        const std::uint64_t hash = fnv1a(unit.source.text());
        const std::string moduleCache = cacheDir + "/" + hexEncode(fnv1a(unit.path)) + ".cache";
        ir::Module cached;
        if (loadModuleCache(moduleCache, hash, cached)) {
            lowered.push_back(std::move(cached));
            fromCache[mi] = 1;
            continue;
        }

        const auto prepStart = std::chrono::steady_clock::now();
        std::unordered_set<std::string> localNames;
        localNames.reserve(unit.ast.functions.size());
        for (const auto& fn : unit.ast.functions) localNames.insert(fn.name);

        DiagnosticEngine diagnostics(&unit.source);
        SemanticAnalyzer analyzer(diagnostics);

        for (const std::string& name : declared) {
            if (localNames.find(name) == localNames.end()) {
                analyzer.registerExternalFunction(name, 0);
            }
        }
        prep_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now() - prepStart).count();

const auto semaStart = std::chrono::steady_clock::now();
        if (!analyzer.analyze(unit.ast)) {
            error = diagnostics.render();
            return false;
        }
        sema_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now() - semaStart).count();
        const auto lowerStart = std::chrono::steady_clock::now();
        const auto natives = effectiveNatives(nativeFunctions_, unit.ast);
        ir::Module loweredModule = lowerToIr(unit.ast, natives, nullptr, unit.path);
        collectExternLibs(unit.ast, loweredModule.externLibs);
        lower_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now() - lowerStart).count();
        const auto saveStart = std::chrono::steady_clock::now();
        cacheWriter.submit(moduleCache, serializeModuleToBytes(loweredModule, hash));
        save_ns += std::chrono::duration_cast<std::chrono::nanoseconds>(
                       std::chrono::steady_clock::now() - saveStart).count();
        lowered.push_back(std::move(loweredModule));
    }
    g_profile.mark("per-module sema+lower");
    if (sema_ns || lower_ns || prep_ns || save_ns) {
        g_profile.note("  sema (non-cached modules)", std::chrono::nanoseconds(sema_ns));
        g_profile.note("  lower (non-cached modules)", std::chrono::nanoseconds(lower_ns));
        g_profile.note("  prep: localNames+registerExt", std::chrono::nanoseconds(prep_ns));
        g_profile.note("  serialize per-module (CPU; disk deferred)", std::chrono::nanoseconds(save_ns));
    }

    out = ir::Module{};
    std::unordered_map<std::string, int> indexByName;
    indexByName.reserve(64);

    for (std::size_t i = 0; i < lowered.size(); ++i) {
        const bool isMainModule = (modules[i].path == mainResolved);
        for (ir::Function& fn : lowered[i].functions) {
            if (!isMainModule && fn.name == "main") continue; /* synthetic entry */
            if (indexByName.find(fn.name) != indexByName.end()) {
                error = "duplicate function '" + fn.name + "'";
                return false;
            }
            indexByName[fn.name] = static_cast<int>(out.functions.size());
            out.functions.push_back(std::move(fn));
        }
    }

    const auto mainEntry = indexByName.find("main");
    if (mainEntry == indexByName.end()) {
        error = "program has no 'main' entry point";
        return false;
    }
    out.mainIndex = mainEntry->second;

    /* Carry extern C libraries from every source unit into the merged module. */
    collectExternLibs(modules, out.externLibs);

    g_profile.mark("merge modules");

    if (!retargetCalls(out, indexByName, error)) return false;
    g_profile.mark("retargetCalls");
    lastStats_ = ir::optimizeModule(out);
    g_profile.mark("optimizeModule");

    std::string verifyError;
    if (!ir::verifyModule(out, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }
    g_profile.mark("verifyModule");
    (void)saveModuleCache(cacheDir + "/merged.cache", out, combinedHash);
    if (printTotal) g_profile.total();
    return true;
}

vm::BytecodeModule ModuleResolver::loadProgram(const std::string& mainPath, std::string& error) {
    ir::Module module;
    VyxGCMode gcMode = VYX_GC_MODE_TRACING;
    if (!loadIrProgram(mainPath, module, error, &gcMode, /*printTotal=*/false)) return {};
    vm::BytecodeModule bytecode = emitBytecode(module);
    bytecode.gcMode = gcMode;
    g_profile.mark("emit bytecode");
    g_profile.total();
    return bytecode;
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

std::string ModuleResolver::resolvePackage(const std::string& name,
                                           const std::string& importerDir) {
    /* Cache hit. */
    auto it = resolvedPackages_.find(name);
    if (it != resolvedPackages_.end()) return storePath(it->second);

    /* Look for vyx.pkg in search paths relative to importerDir.
       A package `foo` has its manifest at <searchPath>/foo/vyx.pkg or
       <importerDir>/foo/vyx.pkg. */
    std::string pkgSource;
    for (const std::string& sp : searchPaths_) {
        /* Direct: <sp>/vyx.pkg (for root-level packages) */
        std::string manifestPath = sp + "/vyx.pkg";
        std::ifstream test(manifestPath);
        if (static_cast<bool>(test)) {
            pkgSource = manifestPath;
            break;
        }
        /* Namespaced: <sp>/<name>/vyx.pkg */
        manifestPath = sp + "/" + name + "/vyx.pkg";
        std::ifstream test2(manifestPath);
        if (static_cast<bool>(test2)) {
            pkgSource = manifestPath;
            break;
        }
    }
    if (pkgSource.empty() && !importerDir.empty()) {
        /* Also check relative to the importing file's directory. */
        std::string manifestPath = importerDir + name + "/vyx.pkg";
        std::ifstream test(manifestPath);
        if (static_cast<bool>(test)) {
            pkgSource = manifestPath;
        }
    }
    if (pkgSource.empty()) return "";

    /* Parse the manifest. */
    auto text = readFileText(pkgSource);
    if (text.empty()) return "";
    auto manifest = parseVyxPkg(text, pkgSource);
    if (!manifest) return "";

    /* Compute content hash. */
    std::string hash = pkgHash(manifest->name, manifest->version, manifest->dependencies);
    resolvedPackages_[name] = hash;

    /* If not already in store, copy from source. */
    std::string storePkg = storePath(hash);
    if (!pkgInStore(hash)) {
        /* Determine source directory: the directory containing vyx.pkg. */
        std::string srcDir = pkgSource;
        auto slash = srcDir.find_last_of("\\/");
        if (slash != std::string::npos) srcDir = srcDir.substr(0, slash);

        /* Invoke the package's onCache hook before storing. A bool false opts
           the package out of the content-addressed store. */
        bool shouldCache = true;
        if (manifest->onCache) {
            HookCallResult hookResult;
            std::string hookError;
            if (!callManifestHook(text, pkgSource, *manifest->onCache,
                                  {hash, manifest->name}, hookResult, hookError)) {
                lastError_ = "package '" + name + "' cache hook failed: " + hookError;
                return "";
            }
            if (hookResult.isBool) shouldCache = hookResult.boolVal;
        }
        if (shouldCache) {
            storePackage(hash, srcDir);
        }
    }

    /* Resolve transitive dependencies. */
    std::string err;
    lastError_.clear();
    if (!resolvePackageDeps(*manifest, storePkg, err)) {
        lastError_ = err;
        return "";
    }
    lastError_.clear();

    /* Invoke the package's onBuild hook after dependencies resolve. A bool
       false rejects the package; a string or true proceeds to the store path. */
    if (manifest->onBuild) {
        HookCallResult hookResult;
        std::string hookError;
        if (!callManifestHook(text, pkgSource, *manifest->onBuild,
                              {manifest->name, manifest->version}, hookResult, hookError)) {
            lastError_ = "package '" + name + "' build hook failed: " + hookError;
            return "";
        }
        if (hookResult.isBool && !hookResult.boolVal) {
            lastError_ = "package '" + name + "' rejected by onBuild hook";
            return "";
        }
    }

    return storePkg;
}

bool ModuleResolver::findPackageManifest(const std::string& name,
                                           const std::string& version,
                                           std::string& path, std::string& text) const {
    std::string layouts[2];
    int layoutCount = 0;
    if (version != "*") {
        layouts[layoutCount++] = "/" + name + "/" + version + "/vyx.pkg";
    }
    layouts[layoutCount++] = "/" + name + "/vyx.pkg";

    for (const auto& sp : searchPaths_) {
        for (int i = 0; i < layoutCount; ++i) {
            const std::string candidate = sp + layouts[i];
            std::error_code ec;
            if (!std::filesystem::is_regular_file(candidate, ec)) continue;
            const std::string contents = readFileText(candidate);
            if (contents.empty()) continue;
            path = candidate;
            text = contents;
            return true;
        }
    }
    return false;
}

bool ModuleResolver::callManifestHook(const std::string& source, const std::string& filename,
                                       const std::string& fnName,
                                       const std::vector<std::string>& strArgs,
                                       HookCallResult& out, std::string& error) {
    vm::BytecodeModule module;
    if (!compileSource(source, filename, module, error)) return false;

    int fnIndex = -1;
    for (int i = 0; i < static_cast<int>(module.functions.size()); ++i) {
        if (module.functions[i].name == fnName) {
            fnIndex = i;
            break;
        }
    }
    if (fnIndex < 0) {
        error = "hook function '" + fnName + "' not found in manifest";
        return false;
    }

    std::vector<ir::Constant> args;
    args.reserve(strArgs.size());
    for (const auto& arg : strArgs) args.emplace_back(arg);

    ir::Constant result;
    vm::Vm vm;
    if (!vm.runFunction(module, fnIndex, args, result, error)) return false;

    if (std::holds_alternative<bool>(result)) {
        out.isBool = true;
        out.boolVal = std::get<bool>(result);
    } else if (std::holds_alternative<std::string>(result)) {
        out.strVal = std::get<std::string>(result);
    } else {
        error = "hook '" + fnName + "' must return a string or bool";
        return false;
    }
    out.ok = true;
    return true;
}

bool ModuleResolver::resolvePackageDeps(const PackageManifest& manifest,
                                        const std::string& packageStorePath,
                                        std::string& error) {
    for (const auto& [depName, depVer] : manifest.dependencies) {
        /* Skip if already resolved. */
        if (resolvedPackages_.find(depName) != resolvedPackages_.end()) continue;

        std::string depManifest;
        std::string depText;
        if (!findPackageManifest(depName, depVer, depManifest, depText)) {
            error = "dependency '" + depName + "' not found";
            return false;
        }
        auto depManifestParsed = parseVyxPkg(depText, depManifest);
        if (!depManifestParsed) {
            error = "invalid dependency manifest '" + depManifest + "'";
            return false;
        }

        std::string effectiveVer = depVer;
        if (depManifestParsed->onResolve) {
            HookCallResult hookResult;
            if (!callManifestHook(depText, depManifest, *depManifestParsed->onResolve,
                                  {depManifestParsed->name, depVer}, hookResult, error))
                return false;
            if (hookResult.isBool) {
                if (!hookResult.boolVal) {
                    error = "dependency '" + depName + "' rejected by onResolve hook";
                    return false;
                }
            } else {
                effectiveVer = hookResult.strVal;
            }
            if (effectiveVer != depVer) {
                if (!findPackageManifest(depName, effectiveVer, depManifest, depText)) {
                    error = "dependency '" + depName + "' version '" + effectiveVer +
                            "' requested by onResolve hook not found";
                    return false;
                }
                auto reparsed = parseVyxPkg(depText, depManifest);
                if (!reparsed) {
                    error = "invalid dependency manifest '" + depManifest + "'";
                    return false;
                }
                depManifestParsed = reparsed;
            }
        }

        /* Version check: if a specific version is requested, match it. */
        if (effectiveVer != "*" && depManifestParsed->version != effectiveVer) {
            error = "dependency '" + depName + "' requires version '" + effectiveVer +
                    "', found '" + depManifestParsed->version + "'";
            return false;
        }

        std::string hash = pkgHash(depManifestParsed->name, depManifestParsed->version,
                                   depManifestParsed->dependencies);
        resolvedPackages_[depName] = hash;

        std::string depStorePath = storePath(hash);
        if (!pkgInStore(hash)) {
            /* Invoke the dependency's onCache hook before storing. A bool false
               opts the package out of the content-addressed store. */
            bool shouldCache = true;
            if (depManifestParsed->onCache) {
                HookCallResult hookResult;
                std::string hookError;
                if (!callManifestHook(depText, depManifest,
                                      *depManifestParsed->onCache,
                                      {hash, depManifestParsed->name},
                                      hookResult, hookError)) {
                    error = "dependency '" + depName + "' cache hook failed: " + hookError;
                    return false;
                }
                if (hookResult.isBool) shouldCache = hookResult.boolVal;
            }
            if (shouldCache) {
                auto slash = depManifest.find_last_of("\\/");
                std::string depSrcDir = (slash != std::string::npos)
                                            ? depManifest.substr(0, slash)
                                            : ".";
                storePackage(hash, depSrcDir);
            }
        }

        /* Invoke the dependency's onBuild hook after dependencies resolve. A
           bool false rejects the package. */
        if (depManifestParsed->onBuild) {
            HookCallResult hookResult;
            std::string hookError;
            if (!callManifestHook(depText, depManifest, *depManifestParsed->onBuild,
                                  {depManifestParsed->name, depManifestParsed->version},
                                  hookResult, hookError)) {
                error = "dependency '" + depName + "' build hook failed: " + hookError;
                return false;
            }
            if (hookResult.isBool && !hookResult.boolVal) {
                error = "dependency '" + depName + "' rejected by onBuild hook";
                return false;
            }
        }

        /* Recurse into transitive deps. */
        if (!resolvePackageDeps(*depManifestParsed, depStorePath, error)) return false;
    }
    return true;
}

}  // namespace vyx
