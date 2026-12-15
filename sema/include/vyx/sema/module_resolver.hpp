#pragma once

#include "vyx/vm/bytecode.hpp"
#include "vyx/frontend/ast.hpp"
#include "vyx/support/diagnostic.hpp"

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace vyx {

class ModuleResolver {
public:
    explicit ModuleResolver(std::vector<std::string> searchPaths);

    void addSearchPath(std::string path);

    std::string resolveSource(const std::string& importPath,
                              const std::string& importerPath) const;

    std::string cachePathFor(const std::string& sourcePath) const;

    bool loadModule(const std::string& sourcePath, vm::BytecodeModule& out, std::string& error);

    vm::BytecodeModule loadProgram(const std::string& mainPath, std::string& error);

    bool hasCircularImport(const std::string& path) const;
    void markLoading(const std::string& path);
    void unmarkLoading(const std::string& path);

private:
    bool sourceNewerThanCache(const std::string& sourcePath,
                              const std::string& cachePath) const;
    bool compileModule(const std::string& sourcePath,
                       const std::unordered_map<std::string, int>& externalFunctions,
                       vm::BytecodeModule& out, std::string& error);

    ast::Module parseModule(const std::string& sourcePath,
                            DiagnosticEngine& diagnostics) const;

    std::string readFileText(const std::string& path) const;

    void collectModules(const std::string& path, const std::string& importerPath,
                        std::vector<std::string>& order,
                        std::unordered_set<std::string>& visited) const;

    std::vector<std::string> searchPaths_;
    std::unordered_set<std::string> loading_;
};

}
