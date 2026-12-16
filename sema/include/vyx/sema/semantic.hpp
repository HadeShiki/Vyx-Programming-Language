#pragma once

#include "vyx/frontend/ast.hpp"
#include "vyx/sema/symbol_table.hpp"
#include "vyx/support/diagnostic.hpp"

#include <unordered_map>

namespace vyx {

class SemanticAnalyzer {
public:
    explicit SemanticAnalyzer(DiagnosticEngine& diagnostics);

    bool analyze(ast::Module& module);

    void registerExternalFunction(const std::string& name, int index);

private:
    Type typeOf(ast::BaseExpr& expr, SymbolTable& table);
    void analyzeStmt(ast::BaseStmt& stmt, SymbolTable& table, bool inFunction, bool inLoop);
    void analyzeBlock(ast::BlockStmt& block, SymbolTable& table, bool inFunction, bool inLoop);
    Type declaredType(const std::optional<std::string>& annotation, SourceLocation location);
    void checkAssignable(const Type& from, const Type& to, SourceLocation location, const std::string& what);
    int resolveFieldIndex(const std::string& structName, const std::string& fieldName, SourceLocation location);
    Type resolveNamedType(const std::string& name);
    int resolveVariantIndex(const std::string& enumName, const std::string& variantName, SourceLocation location);

    DiagnosticEngine& diagnostics_;
    const ast::Module* currentModule_;
    std::string currentReturnType_;
    std::unordered_map<std::string, int> functions_;
    std::unordered_map<std::string, int> externalFunctions_;
    std::unordered_map<std::string, StructType> structs_;
    std::unordered_map<std::string, EnumType> enums_;
};

}
