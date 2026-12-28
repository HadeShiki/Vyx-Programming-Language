#pragma once

#include "vyx/frontend/ast.hpp"
#include "vyx/gc.h"
#include "vyx/ir/ir.hpp"
#include "vyx/ir/passes.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/package.hpp"
#include "vyx/support/source.hpp"
#include "vyx/vm/bytecode.hpp"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vyx {

/* Resolves `import` statements and turns a program into either bytecode for
   the VM or a merged IR module for a native backend.

   Compilation is IR-first: every source module is parsed once, checked, and
   lowered independently, then the per-module IR is concatenated into one
   module and optimised as a whole. Merging at the IR level means call targets
   are ordinary function indices, so cross-module calls need no fixups beyond
   a name table lookup.

   Package resolution: `import "foo"` first searches local search paths. If not
   found, it is treated as a package name: vyx.pkg is located, parsed, and the
   package (plus transitive deps) is stored in the content-addressed store
   (.vyx-store/<hash>/) on first use. There is no separate install step. */
class ModuleResolver {
public:
    explicit ModuleResolver(std::vector<std::string> searchPaths);

    void addSearchPath(std::string path);

    /* Legacy: roots containing installed packages. Kept for backward
       compatibility; new code uses the content-addressed store. */
    void addPackageRoot(std::string path);

    void registerNative(const std::string& name);

    /* Resolve an import path to a source file path. For package imports,
       resolves the package (and deps) into the store and returns the path to
       the package's entry module. Non-const because resolving may write to
       the store. */
    std::string resolveSource(const std::string& importPath,
                              const std::string& importerPath);

    std::string cachePathFor(const std::string& sourcePath) const;

    /* Compile one module on its own; unused imports must be resolvable for
       semantic analysis but their bodies are not compiled. */
    bool loadModule(const std::string& sourcePath, vm::BytecodeModule& out, std::string& error);

    /* Compile Vyx source text (not a file) to bytecode. `filename` is used
       only for diagnostics. No imports are resolved. */
    bool compileSource(const std::string& source, const std::string& filename,
                       vm::BytecodeModule& out, std::string& error);

    /* Parse + sema + lower `source` to an ir::Module (no bytecode emission).
       Returns false on parse/sema/verify error. `filename` is used only for
       diagnostics. No imports are resolved. */
    bool lowerSourceToIr(const std::string& source, const std::string& filename,
                         ir::Module& out, std::string& error);

    /* Compile a whole program, imports included, to bytecode. */
    vm::BytecodeModule loadProgram(const std::string& mainPath, std::string& error);

    /* Compile a whole program to optimised, verified IR. `mainIndex` is set.
       If `gcModeOut` is non-null, it receives the GC mode from ![gc(...)] on the
       main module. When `printTotal` is true a TOTAL line is printed at the end
       (requires VYX_PROFILE_COMPILE=1). */
    bool loadIrProgram(const std::string& mainPath, ir::Module& out, std::string& error,
                       VyxGCMode* gcModeOut = nullptr, bool printTotal = true);

    bool hasCircularImport(const std::string& path) const;
    void markLoading(const std::string& path);
    void unmarkLoading(const std::string& path);

    const ir::PassStats& lastOptimizationStats() const { return lastStats_; }

private:
    /* A parsed source file plus the buffer its diagnostics point into. The
       buffer must outlive every DiagnosticEngine built over it. */
    struct SourceModule {
        std::string path;
        SourceBuffer source{"", ""};
        ast::Module ast;
        std::string parseError;
    };

    /* Resolve a package by name. Looks for vyx.pkg in search paths relative
       to `importerDir`, parses it, stores the package in the content-addressed
       store if not already present, resolves transitive dependencies, and
       returns the store path of the package root. */
    std::string resolvePackage(const std::string& name,
                               const std::string& importerDir);

    /* Resolve all transitive dependencies of a package manifest. Returns
     * false if any dependency cannot be found. onResolve hooks may pin or
     * reject a dependency version. */
    bool resolvePackageDeps(const PackageManifest& manifest,
                            const std::string& packageStorePath,
                            std::string& error);

    /* Find a dependency manifest, trying <name>/<version>/vyx.pkg before the
       flat <name>/vyx.pkg layout. Returns false when no search path holds it. */
    bool findPackageManifest(const std::string& name, const std::string& version,
                             std::string& path, std::string& text) const;

    /* Result of calling a manifest hook function with string arguments. */
    struct HookCallResult {
        bool ok = false;
        bool isBool = false;
        bool boolVal = false;
        std::string strVal;
    };

    /* Compile a manifest source and call one of its hook functions with string
       arguments, capturing a string or bool return. */
    bool callManifestHook(const std::string& source, const std::string& filename,
                          const std::string& fnName,
                          const std::vector<std::string>& strArgs,
                          HookCallResult& out, std::string& error);

    bool sourceNewerThanCache(const std::string& sourcePath,
                              const std::string& cachePath) const;

    bool compileModule(const std::string& sourcePath,
                       const std::unordered_map<std::string, int>& externalFunctions,
                       vm::BytecodeModule& out, std::string& error);

    bool parseSource(const std::string& sourcePath, SourceModule& out) const;

    bool parseSourceFromText(const std::string& source, const std::string& filename,
                             SourceModule& out) const;

    void collectSources(const std::string& path, const std::string& importerPath,
                        std::vector<SourceModule>& out,
                        std::unordered_set<std::string>& visited,
                        std::vector<std::string>& stack, std::string& error,
                        bool isRoot);

    std::string readFileText(const std::string& path) const;

    std::vector<std::string> searchPaths_;
    std::vector<std::string> packageRoots_;

    /* Extern-library helpers: collect AST extern libs into IR form, and the
       set of extern fn names (so sema/lowering treat them as natives). */
    static std::unordered_set<std::string> collectExternFnNames(
        const std::vector<SourceModule>& units);
    static void collectExternLibs(const ast::Module& ast,
                                 std::vector<ir::ExternLib>& out);
    static void collectExternLibs(const std::vector<SourceModule>& units,
                                 std::vector<ir::ExternLib>& out);
    static std::unordered_set<std::string> effectiveNatives(
        const std::unordered_set<std::string>& registered,
        const ast::Module& ast);
    /* Package name -> content hash (store key). */
    std::unordered_map<std::string, std::string> resolvedPackages_;
    /* Error from the most recent package dependency resolution, surfaced to
       the caller when a module fails to resolve. */
    std::string lastError_;
    std::unordered_set<std::string> loading_;
    std::unordered_set<std::string> nativeFunctions_;
    ir::PassStats lastStats_;
};

}  // namespace vyx
