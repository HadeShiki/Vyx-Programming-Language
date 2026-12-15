#pragma once

#include "backend/vm/bytecode.hpp"

#include <string>
#include <unordered_set>
#include <vector>

namespace vyx {

class ModuleResolver {
public:
    explicit ModuleResolver(std::vector<std::string> searchPaths);

    void addSearchPath(std::string path);

    // Resolve an import path relative to the importer's file path.
    // Returns the resolved .vyx source path, or empty if not found.
    std::string resolveSource(const std::string& importPath,
                              const std::string& importerPath) const;

    // Resolve and return the .vxx cache path for a source file.
    std::string cachePathFor(const std::string& sourcePath) const;

    // Load or compile a module into bytecode.
    // Returns true on success, fills out and error on failure.
    bool loadModule(const std::string& sourcePath, vm::BytecodeModule& out, std::string& error);

    bool hasCircularImport(const std::string& path) const;
    void markLoading(const std::string& path);
    void unmarkLoading(const std::string& path);

private:
    bool sourceNewerThanCache(const std::string& sourcePath,
                              const std::string& cachePath) const;
    bool compileModule(const std::string& sourcePath, vm::BytecodeModule& out,
                       std::string& error);

    std::vector<std::string> searchPaths_;
    std::unordered_set<std::string> loading_;
};

}
