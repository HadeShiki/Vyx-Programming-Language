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
    Type analyzeFnExpr(ast::FnExpr& fn, SymbolTable& table);
    void captureUpvalue(ast::FnExpr& fn, const std::string& name, int depth,
                        const Type& type, SourceLocation location, const Symbol* symbol);
    Type declaredType(const std::optional<std::string>& annotation, SourceLocation location);
    Type declaredTypeIn(const std::optional<std::string>& annotation,
                        const std::unordered_map<std::string, Type>& bindings,
                        SourceLocation location);
    void analyzeFunctionAt(std::size_t index);
    Type instantiateGenericCall(ast::CallExpr& call, int templateIndex, SymbolTable& table);
    void checkAssignable(const Type& from, const Type& to, SourceLocation location, const std::string& what);
    int resolveFieldIndex(const std::string& structName, const std::string& fieldName, SourceLocation location);
    Type resolveNamedType(const std::string& name);
    int resolveVariantIndex(const std::string& enumName, const std::string& variantName, SourceLocation location);

    DiagnosticEngine& diagnostics_;
    ast::Module* currentModule_;
    std::string currentReturnType_;
    std::unordered_map<std::string, int> functions_;
    std::unordered_map<std::string, int> externalFunctions_;
    std::unordered_map<std::string, int> genericFunctions_;
    std::unordered_map<std::string, int> genericSpecializations_;
    std::unordered_map<std::string, Type> activeTypeBindings_;
    struct GenericStructInfo {
        std::vector<std::string> typeParams;
        std::vector<std::string> fieldNames;
        std::vector<std::string> fieldAnnotations;
        std::vector<SourceLocation> fieldLocations;
    };
    struct GenericEnumInfo {
        std::vector<std::string> typeParams;
        std::vector<std::string> variants;
    };
    std::unordered_map<std::string, StructType> structs_;
    std::unordered_map<std::string, EnumType> enums_;
    std::unordered_map<std::string, GenericStructInfo> genericStructs_;
    std::unordered_map<std::string, GenericEnumInfo> genericEnums_;
    std::unordered_map<std::string, std::string> instantiatedGenericTypes_;
    /* Closures found while analyzing, in discovery order.  Each gets an
       index into module.functions during lowering. */
    std::vector<const ast::FnExpr*> closures_;
    /* Stack of closures currently being analyzed, so nested identifier
       references know which closure to capture into. */
    std::vector<ast::FnExpr*> fnStack_;
    /* Functions marked #[deprecated], for emitting warnings at call sites. */
    std::unordered_set<std::string> deprecatedFunctions_;
};

}
