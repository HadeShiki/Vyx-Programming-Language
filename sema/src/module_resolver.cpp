#include "vyx/sema/module_resolver.hpp"

#include "vyx/vm/bytecode_emitter.hpp"
#include "vyx/vm/bundle.hpp"
#include "vyx/frontend/lexer.hpp"
#include "vyx/frontend/parser.hpp"
#include "vyx/ir/lowering.hpp"
#include "vyx/sema/semantic.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include <algorithm>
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
    auto tryOpen = [this](const std::string& candidate) -> bool {
        std::ifstream test(candidate);
        return static_cast<bool>(test);
    };

    if (!importerPath.empty()) {
        std::size_t slash = importerPath.find_last_of("\\/");
        std::string dir = (slash == std::string::npos) ? "" : importerPath.substr(0, slash + 1);
        std::string candidate = dir + importPath;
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

std::string ModuleResolver::readFileText(const std::string& path) const {
    std::ifstream in(path, std::ios::binary);
    if (!in) return "";
    return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

ast::Module ModuleResolver::parseModule(const std::string& sourcePath,
                                        DiagnosticEngine& diagnostics) const {
    std::string text = readFileText(sourcePath);
    SourceBuffer source(sourcePath, std::move(text));
    diagnostics = DiagnosticEngine(&source);
    Lexer lexer(source, diagnostics);
    Parser parser(lexer.scanAll(), diagnostics);
    return parser.parseModule();
}

bool ModuleResolver::compileModule(const std::string& sourcePath,
                                   const std::unordered_map<std::string, int>& externalFunctions,
                                   vm::BytecodeModule& out, std::string& error) {
    DiagnosticEngine diagnostics(nullptr);
    ast::Module module = parseModule(sourcePath, diagnostics);
    if (diagnostics.hasErrors()) {
        error = diagnostics.render();
        return false;
    }
    SemanticAnalyzer analyzer(diagnostics);
    for (const auto& kv : externalFunctions) analyzer.registerExternalFunction(kv.first, kv.second);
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
    }

    if (!compileModule(sourcePath, {}, out, error)) {
        unmarkLoading(sourcePath);
        return false;
    }

    std::string saveError;
    if (!vm::saveBundle(out, cachePath, saveError)) {
        (void)saveError;
    }

    unmarkLoading(sourcePath);
    return true;
}

void ModuleResolver::collectModules(const std::string& path, const std::string& importerPath,
                                    std::vector<std::string>& order,
                                    std::unordered_set<std::string>& visited) const {
    std::string resolved = resolveSource(path, importerPath);
    if (resolved.empty() || !visited.insert(resolved).second) return;

    DiagnosticEngine diagnostics(nullptr);
    ast::Module module = parseModule(resolved, diagnostics);
    if (diagnostics.hasErrors()) return;

    order.push_back(resolved);

    for (const auto& stmt : module.statements) {
        if (const auto* imp = dynamic_cast<const ast::ImportStmt*>(stmt.get())) {
            collectModules(imp->path, resolved, order, visited);
        }
    }
}

vm::BytecodeModule ModuleResolver::loadProgram(const std::string& mainPath, std::string& error) {
    std::vector<std::string> order;
    std::unordered_set<std::string> visited;
    collectModules(mainPath, "", order, visited);

    if (order.empty()) {
        error = "cannot load program from '" + mainPath + "'";
        return {};
    }

    std::string mainResolved = order[0];

    // Pass 1: collect global function indices (main module first).
    std::unordered_map<std::string, int> globalFunctions;
    std::vector<std::vector<int>> moduleGlobalIndices(order.size());
    int nextIndex = 0;

    for (std::size_t i = 0; i < order.size(); ++i) {
        const std::string& path = order[i];
        DiagnosticEngine diagnostics(nullptr);
        ast::Module module = parseModule(path, diagnostics);
        if (diagnostics.hasErrors()) continue;

        bool isMain = (path == mainResolved);

        for (const auto& fn : module.functions) {
            if (!isMain && fn.name == "main") continue; // skip synthetic main of imports
            globalFunctions[fn.name] = nextIndex;
            moduleGlobalIndices[i].push_back(nextIndex);
            nextIndex++;
        }
    }

    // Pass 2: compile each module with external function knowledge.
    int offset = 0;
    std::vector<int> offsets(order.size(), 0);
    std::vector<vm::BytecodeModule> bytecodes(order.size());

    for (std::size_t i = 0; i < order.size(); ++i) {
        const std::string& path = order[i];
        bool isMain = (path == mainResolved);

        std::unordered_map<std::string, int> external;
        for (const auto& kv : globalFunctions) {
            bool definedHere = false;
            DiagnosticEngine diagnostics(nullptr);
            ast::Module module = parseModule(path, diagnostics);
            for (const auto& fn : module.functions) {
                if (fn.name == kv.first) { definedHere = true; break; }
            }
            if (!definedHere && !(kv.first == "main" && !isMain)) {
                external[kv.first] = kv.second;
            }
        }

        if (!compileModule(path, external, bytecodes[i], error)) {
            return {};
        }

        offsets[i] = offset;

        int contributed = 0;
        DiagnosticEngine diagnostics(nullptr);
        ast::Module module = parseModule(path, diagnostics);
        for (const auto& fn : module.functions) {
            if (!isMain && fn.name == "main") continue;
            ++contributed;
        }
        offset += contributed;
    }

    // Build global function index → merged function index mapping.
    std::unordered_map<int, int> globalToMerged;
    {
        int mergedIdx = 0;
        for (std::size_t i = 0; i < order.size(); ++i) {
            bool isMain = (order[i] == mainResolved);
            int localIdx = 0;
            for (const auto& fn : bytecodes[i].functions) {
                if (!isMain && fn.name == "main") continue;
                if (localIdx < static_cast<int>(moduleGlobalIndices[i].size())) {
                    globalToMerged[moduleGlobalIndices[i][localIdx]] = mergedIdx;
                }
                mergedIdx++;
                localIdx++;
            }
        }
    }

    // Merge bytecode with Call index remapping.
    vm::BytecodeModule merged;
    merged.mainIndex = offsets[0]; // main module's synthetic main is at merged index offsets[0]

    for (std::size_t i = 0; i < order.size(); ++i) {
        bool isMain = (order[i] == mainResolved);

        for (const auto& fn : bytecodes[i].functions) {
            if (!isMain && fn.name == "main") continue;
            vm::Proto p = fn;
            for (auto& inst : p.code) {
                if (inst.op == vm::Op::Call) {
                    auto it = globalToMerged.find(inst.b);
                    if (it != globalToMerged.end()) {
                        inst.b = it->second;
                    }
                }
            }
            merged.functions.push_back(std::move(p));
        }
    }

    return merged;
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
