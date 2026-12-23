#include "vyx/sema/module_resolver.hpp"

#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/ir/passes.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/bundle.hpp"

#include <algorithm>
#include <fstream>
#include <sys/stat.h>
#include <utility>

namespace vyx {
namespace {

/* Rewrite every call target from the module-local index the front end
   produced into the index of the same function in the merged module. The
   callee name is the stable key; numeric indices are not comparable across
   modules. */
bool retargetCalls(ir::Module& module, const std::unordered_map<std::string, int>& indexByName,
                   std::string& error) {
    for (ir::Function& fn : module.functions) {
        for (ir::Inst& inst : fn.code) {
            if (inst.opcode != ir::Opcode::Call) continue;
            const auto found = indexByName.find(inst.name);
            if (found == indexByName.end()) {
                error = "undefined function '" + inst.name + "' called from '" + fn.name + "'";
                return false;
            }
            inst.imm = found->second;
        }
    }
    return true;
}

}  // namespace

ModuleResolver::ModuleResolver(std::vector<std::string> searchPaths)
    : searchPaths_(std::move(searchPaths)) {}

void ModuleResolver::addSearchPath(std::string path) {
    searchPaths_.push_back(std::move(path));
}

void ModuleResolver::registerNative(const std::string& name) {
    nativeFunctions_.insert(name);
}

std::string ModuleResolver::resolveSource(const std::string& importPath,
                                          const std::string& importerPath) const {
    auto tryOpen = [](const std::string& candidate) -> bool {
        std::ifstream test(candidate);
        if (static_cast<bool>(test)) return true;
        std::ifstream test2(candidate + ".vyx");
        return static_cast<bool>(test2);
    };

    if (!importerPath.empty()) {
        const std::size_t slash = importerPath.find_last_of("\\/");
        const std::string dir = (slash == std::string::npos) ? "" : importerPath.substr(0, slash + 1);
        const std::string candidate = dir + importPath;
        if (tryOpen(candidate)) return candidate;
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
        if (tryOpen(candidate)) return candidate;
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
    Parser parser(lexer.scanAll(), diagnostics);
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

bool ModuleResolver::compileSource(const std::string& source, const std::string& filename,
                                   vm::BytecodeModule& out, std::string& error) {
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

    ir::Module irModule = lowerToIr(unit.ast, nativeFunctions_);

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

    ir::Module irModule = lowerToIr(unit.ast, nativeFunctions_);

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
    for (const std::string& name : nativeFunctions_) analyzer.registerExternalFunction(name, 0);
    if (!analyzer.analyze(unit.ast)) {
        error = diagnostics.render();
        return false;
    }

    ir::Module irModule = lowerToIr(unit.ast, nativeFunctions_);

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
                                    bool isRoot) const {
    std::string resolved;
    if (isRoot) {
        std::ifstream test(path);
        resolved = static_cast<bool>(test) ? path : resolveSource(path, importerPath);
    } else {
        resolved = resolveSource(path, importerPath);
    }
    if (resolved.empty()) {
        error = "module '" + path + "' not found";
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
                                   std::string& error, VyxGCMode* gcModeOut) {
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

    std::vector<ir::Module> lowered;
    lowered.reserve(modules.size());

    for (SourceModule& unit : modules) {
        std::unordered_set<std::string> localNames;
        localNames.reserve(unit.ast.functions.size());
        for (const auto& fn : unit.ast.functions) localNames.insert(fn.name);

        DiagnosticEngine diagnostics(&unit.source);
        SemanticAnalyzer analyzer(diagnostics);

        /* Names defined in a sibling module are registered as external so sema
           can type-check the call. The index is a placeholder: call targets are
           resolved by name when the modules are merged. */
        for (const std::string& name : declared) {
            if (localNames.find(name) == localNames.end()) {
                analyzer.registerExternalFunction(name, 0);
            }
        }

        if (!analyzer.analyze(unit.ast)) {
            error = diagnostics.render();
            return false;
        }
        lowered.push_back(lowerToIr(unit.ast, nativeFunctions_));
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

    if (!retargetCalls(out, indexByName, error)) return false;

    lastStats_ = ir::optimizeModule(out);

    std::string verifyError;
    if (!ir::verifyModule(out, &verifyError)) {
        error = "internal error: " + verifyError;
        return false;
    }
    return true;
}

vm::BytecodeModule ModuleResolver::loadProgram(const std::string& mainPath, std::string& error) {
    ir::Module module;
    VyxGCMode gcMode = VYX_GC_MODE_TRACING;
    if (!loadIrProgram(mainPath, module, error, &gcMode)) return {};
    vm::BytecodeModule bytecode = emitBytecode(module);
    bytecode.gcMode = gcMode;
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

}  // namespace vyx
