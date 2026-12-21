#include "vyx/sema/semantic.hpp"

namespace vyx {

SemanticAnalyzer::SemanticAnalyzer(DiagnosticEngine& diagnostics)
    : diagnostics_(diagnostics), currentModule_(nullptr) {}

void SemanticAnalyzer::registerExternalFunction(const std::string& name, int index) {
    externalFunctions_[name] = index;
}

Type SemanticAnalyzer::declaredType(const std::optional<std::string>& annotation, SourceLocation location) {
    if (!annotation) return Type{TypeKind::Unknown, "auto"};
    auto structIt = structs_.find(*annotation);
    if (structIt != structs_.end()) {
        return Type{TypeKind::Struct, *annotation};
    }
    auto enumIt = enums_.find(*annotation);
    if (enumIt != enums_.end()) {
        return Type{TypeKind::Enum, *annotation};
    }
    if (!isKnownTypeName(*annotation)) {
        diagnostics_.error(location, "unknown type '" + *annotation + "'");
        return Type{TypeKind::Unknown, *annotation};
    }
    return typeFromName(*annotation);
}

void SemanticAnalyzer::checkAssignable(const Type& from, const Type& to, SourceLocation location, const std::string& what) {
    if (!isAssignableTo(from, to)) {
        diagnostics_.error(location, "cannot assign " + typeName(from) + " to " + what + " of type " + typeName(to));
    }
}

Type SemanticAnalyzer::resolveNamedType(const std::string& name) {
    if (structs_.find(name) != structs_.end()) return Type{TypeKind::Struct, name};
    if (enums_.find(name) != enums_.end()) return Type{TypeKind::Enum, name};
    return typeFromName(name);
}

namespace {

std::string encodeDictPart(const Type& type) {
    switch (type.kind) {
    case TypeKind::Int: return "i64";
    case TypeKind::Float: return "f64";
    case TypeKind::Bool: return "bool";
    case TypeKind::String: return "string";
    case TypeKind::Struct:
    case TypeKind::Enum: return type.name;
    case TypeKind::Array: return "array";
    case TypeKind::Dict: return "dict";
    default: return "";
    }
}

std::pair<std::string, std::string> dictTypeParts(const Type& dictType) {
    if (dictType.kind != TypeKind::Dict || dictType.name == "dict") return {"", ""};
    const std::size_t colon = dictType.name.find(':');
    if (colon == std::string::npos) return {"", dictType.name};
    return {dictType.name.substr(0, colon), dictType.name.substr(colon + 1)};
}

}  // namespace

int SemanticAnalyzer::resolveFieldIndex(const std::string& structName, const std::string& fieldName, SourceLocation location) {
    auto it = structs_.find(structName);
    if (it == structs_.end()) {
        diagnostics_.error(location, "unknown struct '" + structName + "'");
        return -1;
    }
    for (const auto& field : it->second.fields) {
        if (field.name == fieldName) return field.index;
    }
    diagnostics_.error(location, "struct '" + structName + "' has no field '" + fieldName + "'");
    return -1;
}

int SemanticAnalyzer::resolveVariantIndex(const std::string& enumName, const std::string& variantName, SourceLocation location) {
    auto it = enums_.find(enumName);
    if (it == enums_.end()) {
        diagnostics_.error(location, "unknown enum '" + enumName + "'");
        return -1;
    }
    for (const auto& variant : it->second.variants) {
        if (variant.name == variantName) return variant.index;
    }
    diagnostics_.error(location, "enum '" + enumName + "' has no variant '" + variantName + "'");
    return -1;
}

bool SemanticAnalyzer::analyze(ast::Module& module) {
    currentModule_ = &module;

    // Pass 0: collect struct declarations.
    for (auto& stmt : module.statements) {
        if (auto* structDecl = dynamic_cast<ast::StructDecl*>(stmt.get())) {
            if (structs_.find(structDecl->name) != structs_.end()) {
                diagnostics_.error(structDecl->location, "duplicate struct '" + structDecl->name + "'");
                continue;
            }
            StructType st;
            st.name = structDecl->name;
            for (std::size_t i = 0; i < structDecl->fields.size(); ++i) {
                auto& field = structDecl->fields[i];
                Type fieldType = declaredType(field.annotation, field.location);
                st.fields.push_back(StructField{field.name, fieldType, static_cast<int>(i)});
            }
            structs_[structDecl->name] = std::move(st);
        }
        if (auto* enumDecl = dynamic_cast<ast::EnumDecl*>(stmt.get())) {
            if (enums_.find(enumDecl->name) != enums_.end()) {
                diagnostics_.error(enumDecl->location, "duplicate enum '" + enumDecl->name + "'");
                continue;
            }
            EnumType et;
            et.name = enumDecl->name;
            for (std::size_t i = 0; i < enumDecl->variants.size(); ++i) {
                auto& variant = enumDecl->variants[i];
                et.variants.push_back(EnumVariant{variant.name, static_cast<int>(i)});
            }
            enums_[enumDecl->name] = std::move(et);
        }
    }

    // Pass 1: collect global function indices (main module first).
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        ast::FunctionDecl& fn = module.functions[i];
        fn.index = static_cast<int>(i);
        if (functions_.find(fn.name) != functions_.end()) {
            diagnostics_.error(fn.location, "duplicate function '" + fn.name + "'");
        }
        functions_[fn.name] = static_cast<int>(i);
    }

    for (ast::FunctionDecl& fn : module.functions) {
        currentReturnType_ = fn.returnAnnotation;
        SymbolTable table;
        table.pushScope();
        for (ast::Parameter& parameter : fn.parameters) {
            Type paramType = declaredType(parameter.annotation, parameter.location);
            parameter.annotation = typeName(paramType) == "auto" ? std::nullopt : std::optional<std::string>(typeName(paramType));
            table.declare(parameter.name, paramType, parameter.location, false);
        }
        if (fn.body) analyzeBlock(*fn.body, table, true, false);
        fn.maxSlots = table.maxSlots();
        currentReturnType_.clear();
    }

    currentReturnType_.clear();
    SymbolTable table;
    table.pushScope();
    for (auto& stmt : module.statements) analyzeStmt(*stmt, table, false, false);
    module.maxSlots = table.maxSlots();
    return !diagnostics_.hasErrors();
}

void SemanticAnalyzer::analyzeBlock(ast::BlockStmt& block, SymbolTable& table, bool inFunction, bool inLoop) {
    table.pushScope();
    for (auto& stmt : block.statements) analyzeStmt(*stmt, table, inFunction, inLoop);
    table.popScope();
}

void SemanticAnalyzer::analyzeStmt(ast::BaseStmt& stmt, SymbolTable& table, bool inFunction, bool inLoop) {
    if (auto* letStmt = dynamic_cast<ast::LetStmt*>(&stmt)) {
        Type declared = declaredType(letStmt->annotation, letStmt->nameLocation);
        Type initType = letStmt->initializer ? typeOf(*letStmt->initializer, table) : Type{TypeKind::Nil, "nil"};
        if (letStmt->annotation) checkAssignable(initType, declared, letStmt->location, "variable '" + letStmt->name + "'");
        Type varType = declared.kind == TypeKind::Unknown ? initType : declared;
        if (auto depth = table.lookupDepth(letStmt->name); depth && *depth == 0) {
            diagnostics_.error(letStmt->nameLocation, "variable '" + letStmt->name + "' already declared in this scope");
            letStmt->slot = table.declare(letStmt->name, varType, letStmt->nameLocation, letStmt->isConst);
            return;
        }
        if (table.lookup(letStmt->name)) {
            diagnostics_.warning(letStmt->nameLocation, "variable '" + letStmt->name + "' shadows an earlier declaration");
        }
        letStmt->slot = table.declare(letStmt->name, varType, letStmt->nameLocation, letStmt->isConst);
        return;
    }
    if (auto* assign = dynamic_cast<ast::AssignStmt*>(&stmt)) {
        Type valueType = typeOf(*assign->value, table);
        auto symbol = table.lookup(assign->name);
        if (!symbol) {
            diagnostics_.error(assign->nameLocation, "undefined variable '" + assign->name + "'");
            assign->resolvedSlot = -1;
            return;
        }
        if (symbol->isConst) {
            diagnostics_.error(assign->nameLocation, "cannot assign to const variable '" + assign->name + "'");
            assign->resolvedSlot = -1;
            return;
        }
        int depth = table.lookupDepth(assign->name).value_or(0);
        if (depth > 1 && !fnStack_.empty()) {
            /* Assigning to a variable captured by the enclosing closure:
               write through the upvalue cell instead of a local slot. */
            auto* closureFn = fnStack_.back();
            int uvIndex = -1;
            for (std::size_t i = 0; i < closureFn->upvalues.size(); ++i) {
                if (closureFn->upvalues[i].name == assign->name) {
                    uvIndex = static_cast<int>(i);
                    break;
                }
            }
            if (uvIndex < 0) {
                captureUpvalue(*closureFn, assign->name, depth, symbol->type, assign->nameLocation, &*symbol);
                uvIndex = static_cast<int>(closureFn->upvalues.size()) - 1;
            }
            assign->resolvedSlot = -1;
            assign->resolvedUpvalueIndex = uvIndex;
        } else {
            assign->resolvedSlot = symbol->slot;
        }
        checkAssignable(valueType, symbol->type, assign->location, "variable '" + assign->name + "'");
        return;
    }
    if (auto* exprStmt = dynamic_cast<ast::ExprStmt*>(&stmt)) {
        (void)typeOf(*exprStmt->expression, table);
        return;
    }
    if (auto* ret = dynamic_cast<ast::ReturnStmt*>(&stmt)) {
        if (!inFunction) diagnostics_.error(ret->location, "'return' outside a function");
        if (ret->value) {
            Type valueType = typeOf(*ret->value, table);
            if (!currentReturnType_.empty() && currentReturnType_ != "void" && currentReturnType_ != "auto") {
                Type expected = declaredType(currentReturnType_, ret->location);
                if (!isAssignableTo(valueType, expected)) {
                    diagnostics_.error(ret->location, "cannot return " + typeName(valueType) + " as " + typeName(expected));
                }
            } else if (currentReturnType_ == "void") {
                diagnostics_.error(ret->location, "cannot return a value from a void function");
            }
        } else if (!currentReturnType_.empty() && currentReturnType_ != "void" && currentReturnType_ != "auto") {
            Type expected = declaredType(currentReturnType_, ret->location);
            diagnostics_.error(ret->location, "missing return value of type " + typeName(expected));
        }
        return;
    }
    if (auto* ifStmt = dynamic_cast<ast::IfStmt*>(&stmt)) {
        Type cond = typeOf(*ifStmt->condition, table);
        if (cond.kind != TypeKind::Unknown && cond.kind != TypeKind::Bool) {
            diagnostics_.error(ifStmt->condition->location, "if condition must be bool, got " + typeName(cond));
        }
        if (ifStmt->thenBranch) analyzeBlock(*ifStmt->thenBranch, table, inFunction, inLoop);
        if (ifStmt->elseBranch) analyzeBlock(*ifStmt->elseBranch, table, inFunction, inLoop);
        return;
    }
    if (auto* whileStmt = dynamic_cast<ast::WhileStmt*>(&stmt)) {
        Type cond = typeOf(*whileStmt->condition, table);
        if (cond.kind != TypeKind::Unknown && cond.kind != TypeKind::Bool) {
            diagnostics_.error(whileStmt->condition->location, "while condition must be bool, got " + typeName(cond));
        }
        if (whileStmt->body) analyzeBlock(*whileStmt->body, table, inFunction, true);
        return;
    }
    if (auto* tryStmt = dynamic_cast<ast::TryStmt*>(&stmt)) {
        if (tryStmt->tryBody) analyzeBlock(*tryStmt->tryBody, table, inFunction, inLoop);
        if (tryStmt->catchBody) {
            table.pushScope();
            tryStmt->errorSlot = table.declare(
                "error", Type{TypeKind::String, "string"}, tryStmt->location, false);
            for (auto& inner : tryStmt->catchBody->statements)
                analyzeStmt(*inner, table, inFunction, inLoop);
            table.popScope();
        }
        return;
    }
    if (auto* doWhileStmt = dynamic_cast<ast::DoWhileStmt*>(&stmt)) {
        if (doWhileStmt->body) analyzeBlock(*doWhileStmt->body, table, inFunction, true);
        Type cond = typeOf(*doWhileStmt->condition, table);
        if (cond.kind != TypeKind::Unknown && cond.kind != TypeKind::Bool) {
            diagnostics_.error(doWhileStmt->condition->location, "do-while condition must be bool, got " + typeName(cond));
        }
        return;
    }
    if (auto* forIn = dynamic_cast<ast::ForInStmt*>(&stmt)) {
        Type iterType = typeOf(*forIn->iterable, table);
        Type elemType{TypeKind::Unknown, "auto"};
        if (iterType.kind == TypeKind::Dict) {
            forIn->iterKind = 2;
            const std::string keyPart = dictTypeParts(iterType).first;
            elemType = keyPart.empty() ? Type{TypeKind::String, "string"}
                                       : resolveNamedType(keyPart);
        } else if (iterType.kind == TypeKind::String) {
            forIn->iterKind = 1;
            elemType = Type{TypeKind::String, "string"};
        } else if (iterType.kind == TypeKind::Array || iterType.kind == TypeKind::Unknown) {
            forIn->iterKind = 0;
            if (iterType.kind == TypeKind::Array && iterType.name != "array" &&
                !iterType.name.empty()) {
                if (structs_.find(iterType.name) != structs_.end())
                    elemType = Type{TypeKind::Struct, iterType.name};
                else if (enums_.find(iterType.name) != enums_.end())
                    elemType = Type{TypeKind::Enum, iterType.name};
                else
                    elemType = typeFromName(iterType.name);
            }
        } else {
            diagnostics_.error(forIn->iterable->location,
                               "for-in expects an array, string or dict, got " +
                                   typeName(iterType));
        }
        forIn->elemType = elemType.name;
        table.pushScope();
        forIn->valueSlot = table.declare(forIn->varName, elemType, forIn->varLocation, false);
        forIn->indexSlot = table.declare(
            "$hidden" + std::to_string(table.nextSlot()),
            Type{TypeKind::Int, "i64"}, forIn->location, false);
        if (forIn->body) {
            for (auto& inner : forIn->body->statements)
                analyzeStmt(*inner, table, inFunction, true);
        }
        table.popScope();
        return;
    }
    if (auto* forStmt = dynamic_cast<ast::ForStmt*>(&stmt)) {
        if (forStmt->init) analyzeStmt(*forStmt->init, table, inFunction, false);
        if (forStmt->condition) {
            Type cond = typeOf(*forStmt->condition, table);
            if (cond.kind != TypeKind::Unknown && cond.kind != TypeKind::Bool) {
                diagnostics_.error(forStmt->condition->location, "for condition must be bool, got " + typeName(cond));
            }
        }
        if (forStmt->update) analyzeStmt(*forStmt->update, table, inFunction, false);
        if (forStmt->body) analyzeBlock(*forStmt->body, table, inFunction, true);
        return;
    }
    if (auto* structDecl = dynamic_cast<ast::StructDecl*>(&stmt)) {
        // Struct declarations are resolved in Pass 0 of analyze().
        (void)structDecl;
        return;
    }
    if (auto* enumDecl = dynamic_cast<ast::EnumDecl*>(&stmt)) {
        // Enum declarations are resolved in Pass 0 of analyze().
        (void)enumDecl;
        return;
    }
    if (auto* fieldAssign = dynamic_cast<ast::FieldAssignStmt*>(&stmt)) {
        Type objType = typeOf(*fieldAssign->object, table);
        if (objType.kind == TypeKind::Unknown || objType.kind != TypeKind::Struct) {
            diagnostics_.error(fieldAssign->location, "cannot assign field of non-struct value");
            return;
        }
        int fieldIdx = resolveFieldIndex(objType.name, fieldAssign->field, fieldAssign->fieldLocation);
        if (fieldIdx < 0) return;
        fieldAssign->resolvedFieldIndex = fieldIdx;
        Type valueType = typeOf(*fieldAssign->value, table);
        auto it = structs_.find(objType.name);
        if (it != structs_.end() && fieldIdx < static_cast<int>(it->second.fields.size())) {
            checkAssignable(valueType, it->second.fields[fieldIdx].type, fieldAssign->location, "field '" + fieldAssign->field + "'");
        }
        return;
    }
    if (auto* arrayAssign = dynamic_cast<ast::ArrayAssignStmt*>(&stmt)) {
        Type objType = typeOf(*arrayAssign->object, table);
        if (objType.kind == TypeKind::Dict) {
            arrayAssign->isDict = true;
            Type keyType = typeOf(*arrayAssign->index, table);
            if (keyType.kind == TypeKind::Array || keyType.kind == TypeKind::Dict ||
                keyType.kind == TypeKind::Struct) {
                diagnostics_.error(arrayAssign->index->location, "dictionary key must be a scalar value");
            }
            Type valueType = typeOf(*arrayAssign->value, table);
            if (auto* ident =
                    dynamic_cast<ast::IdentifierExpr*>(arrayAssign->object.get())) {
                auto [curKey, curVal] = dictTypeParts(objType);
                const std::string newKey = encodeDictPart(keyType);
                const std::string newVal = encodeDictPart(valueType);
                const bool conflict =
                    (!curKey.empty() && !newKey.empty() && curKey != newKey) ||
                    (!curVal.empty() && !newVal.empty() && curVal != newVal);
                if (conflict) {
                    table.updateType(ident->name, Type{TypeKind::Dict, "dict"});
                } else {
                    if (curKey.empty()) curKey = newKey;
                    if (curVal.empty()) curVal = newVal;
                    if (!curKey.empty() || !curVal.empty()) {
                        table.updateType(ident->name,
                                         Type{TypeKind::Dict, curKey + ":" + curVal});
                    }
                }
            }
            return;
        }
        if (objType.kind != TypeKind::Unknown && objType.kind != TypeKind::Array) {
            diagnostics_.error(arrayAssign->location, "index assignment on non-array value");
        }
        Type idxType = typeOf(*arrayAssign->index, table);
        if (!isNumeric(idxType.kind) && idxType.kind != TypeKind::Unknown) {
            diagnostics_.error(arrayAssign->index->location, "array index must be numeric");
        }
        (void)typeOf(*arrayAssign->value, table);
        return;
    }
    if (auto* brk = dynamic_cast<ast::BreakStmt*>(&stmt)) {
        if (!inLoop) diagnostics_.error(brk->location, "'break' outside a loop");
        return;
    }
    if (auto* cont = dynamic_cast<ast::ContinueStmt*>(&stmt)) {
        if (!inLoop) diagnostics_.error(cont->location, "'continue' outside a loop");
        return;
    }
    if (auto* imp = dynamic_cast<ast::ImportStmt*>(&stmt)) {
        (void)imp;
        return;
    }
    if (auto* block = dynamic_cast<ast::BlockStmt*>(&stmt)) {
        analyzeBlock(*block, table, inFunction, inLoop);
        return;
    }
}

void SemanticAnalyzer::captureUpvalue(ast::FnExpr& fn, const std::string& name,
                                      int depth, const Type& type, SourceLocation location,
                                      const Symbol* symbol) {
    for (auto& uv : fn.upvalues) {
        if (uv.name == name) return; /* already captured */
    }
    ast::Capture uv;
    uv.name = name;
    uv.type = type;
    uv.index = static_cast<int>(fn.upvalues.size());
    /* If an enclosing closure already captured this name, chain through its
       upvalue cell; otherwise capture the enclosing frame's local register. */
    bool isLocal = true;
    int regOrSlot = 0;
    for (auto it = fnStack_.rbegin(); it != fnStack_.rend(); ++it) {
        if (*it == &fn) continue; /* current closure is on top of the stack */
        for (std::size_t i = 0; i < (*it)->upvalues.size(); ++i) {
            if ((*it)->upvalues[i].name == name) {
                isLocal = false;
                regOrSlot = static_cast<int>(i);
                break;
            }
        }
        if (!isLocal) break;
    }
    if (isLocal && symbol) {
        uv.regOrSlot = symbol->slot; /* register of the enclosing frame */
    } else {
        uv.regOrSlot = regOrSlot;
    }
    uv.isLocal = isLocal;
    fn.upvalues.push_back(uv);
    closures_.push_back(&fn);
}

Type SemanticAnalyzer::analyzeFnExpr(ast::FnExpr& fn, SymbolTable& table) {
    fnStack_.push_back(&fn);
    table.pushScope();
    for (ast::Parameter& parameter : fn.parameters) {
        Type paramType = declaredType(parameter.annotation, parameter.location);
        table.declare(parameter.name, paramType, parameter.location, false);
    }
    for (std::size_t i = 0; i < fn.parameters.size(); ++i) {
        table.setSlot(fn.parameters[i].name, static_cast<int>(i));
    }
    if (fn.body) analyzeBlock(*fn.body, table, true, false);
    table.popScope();
    fnStack_.pop_back();

    /* Register as a global function so lowering can reference it by index. */
    ast::FunctionDecl decl;
    decl.name = "$closure_" + std::to_string(currentModule_->functions.size());
    decl.parameters = fn.parameters;
    decl.returnAnnotation = fn.returnAnnotation;
    decl.body = std::move(fn.body);
    decl.index = static_cast<int>(currentModule_->functions.size());
    decl.maxSlots = table.maxSlots();
    fn.resolvedFunction = decl.index;
    decl.upvalues = fn.upvalues;
    currentModule_->functions.push_back(std::move(decl));
    closures_.push_back(&fn);
    return Type{TypeKind::Unknown, "auto"};
}

Type SemanticAnalyzer::typeOf(ast::BaseExpr& expr, SymbolTable& table) {
    if (auto* literal = dynamic_cast<ast::LiteralExpr*>(&expr)) {
        if (std::holds_alternative<std::monostate>(literal->value)) return Type{TypeKind::Nil, "nil"};
        if (std::holds_alternative<bool>(literal->value)) return Type{TypeKind::Bool, "bool"};
        if (std::holds_alternative<std::int64_t>(literal->value)) return Type{TypeKind::Int, "i64"};
        if (std::holds_alternative<double>(literal->value)) return Type{TypeKind::Float, "f64"};
        return Type{TypeKind::String, "string"};
    }
    if (auto* ident = dynamic_cast<ast::IdentifierExpr*>(&expr)) {
        auto symbol = table.lookup(ident->name);
        if (!symbol) {
            diagnostics_.error(ident->location, "undefined variable '" + ident->name + "'");
            ident->resolvedSlot = -1;
            return Type{TypeKind::Unknown, "auto"};
        }
        int depth = table.lookupDepth(ident->name).value_or(0);
        if (depth > 1 && !fnStack_.empty()) {
            captureUpvalue(*fnStack_.back(), ident->name, depth, symbol->type, ident->location, &*symbol);
            ident->resolvedSlot = -1;
            ident->resolvedUpvalueIndex = static_cast<int>(fnStack_.back()->upvalues.size()) - 1;
        } else {
            ident->resolvedSlot = symbol->slot;
        }
        return symbol->type;
    }
    if (auto* unary = dynamic_cast<ast::UnaryExpr*>(&expr)) {
        Type operand = typeOf(*unary->operand, table);
        if (unary->op == "!") {
            if (operand.kind != TypeKind::Unknown && operand.kind != TypeKind::Bool) {
                diagnostics_.error(unary->location, "operator '!' needs a bool operand");
            }
            return Type{TypeKind::Bool, "bool"};
        }
        if (!isNumeric(operand.kind) && operand.kind != TypeKind::Unknown) {
            diagnostics_.error(unary->location, "unary '-' needs a numeric operand");
        }
        return operand;
    }
    if (auto* condExpr = dynamic_cast<ast::ConditionalExpr*>(&expr)) {
        Type cond = typeOf(*condExpr->condition, table);
        if (cond.kind != TypeKind::Unknown && cond.kind != TypeKind::Bool) {
            diagnostics_.error(condExpr->condition->location,
                               "conditional condition must be bool, got " + typeName(cond));
        }
        Type thenType = typeOf(*condExpr->thenExpr, table);
        Type elseType = typeOf(*condExpr->elseExpr, table);
        if (thenType.kind == TypeKind::Unknown) return elseType;
        if (elseType.kind == TypeKind::Unknown) return thenType;
        if (thenType == elseType) return thenType;
        if (isNumeric(thenType.kind) && isNumeric(elseType.kind))
            return Type{TypeKind::Float, "f64"};
        return Type{TypeKind::Unknown, "auto"};
    }
    if (auto* binary = dynamic_cast<ast::BinaryExpr*>(&expr)) {
        Type left = typeOf(*binary->left, table);
        Type right = typeOf(*binary->right, table);
        const std::string& op = binary->op;
        if (op == "&&" || op == "||") {
            if ((left.kind != TypeKind::Unknown && left.kind != TypeKind::Bool) || (right.kind != TypeKind::Unknown && right.kind != TypeKind::Bool)) {
                diagnostics_.error(binary->location, "operator '" + op + "' needs bool operands");
            }
            return Type{TypeKind::Bool, "bool"};
        }
        if (op == "==" || op == "!=") return Type{TypeKind::Bool, "bool"};
        if (op == "<" || op == ">" || op == "<=" || op == ">=") {
            if (!isNumeric(left.kind) && !isNumeric(right.kind) && left.kind != TypeKind::Unknown && right.kind != TypeKind::Unknown) {
                diagnostics_.error(binary->location, "operator '" + op + "' needs numeric operands");
            }
            return Type{TypeKind::Bool, "bool"};
        }
        if (op == "+" && left.kind == TypeKind::String && right.kind == TypeKind::String) {
            return Type{TypeKind::String, "string"};
        }
        if (isNumeric(left.kind) && isNumeric(right.kind)) {
            if (left.kind == TypeKind::Float || right.kind == TypeKind::Float) return Type{TypeKind::Float, "f64"};
            return Type{TypeKind::Int, "i64"};
        }
        if (left.kind == TypeKind::Unknown || right.kind == TypeKind::Unknown) return Type{TypeKind::Unknown, "auto"};
        diagnostics_.error(binary->location, "operator '" + op + "' cannot be used on " + typeName(left) + " and " + typeName(right));
        return Type{TypeKind::Unknown, "auto"};
    }
    if (auto* call = dynamic_cast<ast::CallExpr*>(&expr)) {
        if (call->callee == "map" || call->callee == "filter" || call->callee == "reduce" ||
            call->callee == "every" || call->callee == "some") {
            const std::size_t expected = call->callee == "reduce" ? 3 : 2;
            if (call->arguments.size() != expected) {
                diagnostics_.error(call->location,
                                   "'" + call->callee + "' expects " +
                                       std::to_string(expected) + " argument(s)");
                call->resolvedFunction = -1;
                return Type{TypeKind::Unknown, "auto"};
            }
            Type arrType = typeOf(*call->arguments[0], table);
            if (arrType.kind != TypeKind::Unknown && arrType.kind != TypeKind::Array) {
                diagnostics_.error(call->arguments[0]->location,
                                   "'" + call->callee + "' expects an array as first argument");
            }
            auto* fnIdent = dynamic_cast<ast::IdentifierExpr*>(call->arguments[1].get());
            if (!fnIdent) {
                diagnostics_.error(call->arguments[1]->location,
                                   "'" + call->callee + "' expects a function name as second argument");
                call->resolvedFunction = -1;
                return Type{TypeKind::Unknown, "auto"};
            }
            auto fnFound = functions_.find(fnIdent->name);
            if (fnFound != functions_.end()) {
                call->resolvedFunction = fnFound->second;
            } else {
                auto extFound = externalFunctions_.find(fnIdent->name);
                if (extFound == externalFunctions_.end()) {
                    diagnostics_.error(call->arguments[1]->location,
                                       "undefined function '" + fnIdent->name + "'");
                    call->resolvedFunction = -1;
                    return Type{TypeKind::Unknown, "auto"};
                }
                call->resolvedFunction = extFound->second;
            }
            call->auxIndexSlot = table.declare(
                "$hidden" + std::to_string(table.nextSlot()),
                Type{TypeKind::Int, "i64"}, call->location, false);
            if (call->callee == "filter" || call->callee == "reduce") {
                call->auxAccSlot = table.declare(
                    "$hidden" + std::to_string(table.nextSlot()),
                    Type{TypeKind::Int, "i64"}, call->location, false);
            }
            if (call->callee == "reduce") {
                (void)typeOf(*call->arguments[2], table);
                return Type{TypeKind::Unknown, "auto"};
            }
            if (call->callee == "every" || call->callee == "some") {
                return Type{TypeKind::Bool, "bool"};
            }
            return Type{TypeKind::Array, "array"};
        }
        for (auto& arg : call->arguments) (void)typeOf(*arg, table);
        if (call->callee == "print") {
            if (call->arguments.empty()) {
                diagnostics_.error(call->location, "print expects at least one argument");
            }
            call->resolvedFunction = -1;
            return Type{TypeKind::Void, "void"};
        }
        if (call->callee == "exit") {
            if (call->arguments.size() != 1) {
                diagnostics_.error(call->location, "exit expects exactly one argument");
            }
            call->resolvedFunction = -1;
            return Type{TypeKind::Void, "void"};
        }
        if (call->callee == "newArray") {
            if (call->arguments.size() != 1) {
                diagnostics_.error(call->location, "newArray expects exactly one argument");
            }
            call->resolvedFunction = -1;
            return Type{TypeKind::Array, "array"};
        }
        if (call->callee == "readFile" || call->callee == "writeFile") {
            const std::size_t expected = call->callee == "readFile" ? 1 : 2;
            if (call->arguments.size() != expected) {
                diagnostics_.error(call->location,
                                   "'" + call->callee + "' expects " +
                                       std::to_string(expected) + " argument(s)");
            }
            call->resolvedFunction = -1;
            if (call->callee == "readFile") return Type{TypeKind::String, "string"};
            return Type{TypeKind::Bool, "bool"};
        }
        if (call->callee == "readLine" || call->callee == "readInt" ||
            call->callee == "readDouble") {
            if (!call->arguments.empty()) {
                diagnostics_.error(call->location, "'" + call->callee + "' expects no arguments");
            }
            call->resolvedFunction = -1;
            if (call->callee == "readLine") return Type{TypeKind::String, "string"};
            if (call->callee == "readInt") return Type{TypeKind::Int, "i64"};
            return Type{TypeKind::Float, "f64"};
        }
        if (call->callee == "strLen" || call->callee == "strCharAt" ||
            call->callee == "strSubstr" || call->callee == "strContains" ||
            call->callee == "strIndexOf" || call->callee == "strSplit") {
            const std::size_t expected = (call->callee == "strLen") ? 1
                                       : (call->callee == "strSubstr") ? 3 : 2;
            if (call->arguments.size() != expected) {
                diagnostics_.error(call->location,
                                   "'" + call->callee + "' expects " +
                                       std::to_string(expected) + " argument(s)");
            }
            call->resolvedFunction = -1;
            if (call->callee == "strLen") return Type{TypeKind::Int, "i64"};
            if (call->callee == "strCharAt" || call->callee == "strSubstr")
                return Type{TypeKind::String, "string"};
            if (call->callee == "strContains") return Type{TypeKind::Bool, "bool"};
            if (call->callee == "strIndexOf") return Type{TypeKind::Int, "i64"};
            return Type{TypeKind::Array, "string"};
        }
        if (call->callee == "len") {
            if (call->arguments.size() != 1) {
                diagnostics_.error(call->location, "len expects exactly one argument");
                call->resolvedFunction = -2;
                return Type{TypeKind::Int, "i64"};
            }
            Type argType = typeOf(*call->arguments[0], table);
            if (argType.kind == TypeKind::String) {
                call->resolvedFunction = -3;
            } else if (argType.kind == TypeKind::Dict) {
                call->resolvedFunction = -4;
            } else if (argType.kind == TypeKind::Array) {
                call->resolvedFunction = -2;
            } else if (argType.kind == TypeKind::Unknown) {
                call->resolvedFunction = -5;
            } else {
                diagnostics_.error(call->arguments[0]->location, "len expects an array, string, or dict");
                call->resolvedFunction = -2;
            }
            return Type{TypeKind::Int, "i64"};
        }
        if (call->callee == "dict" || call->callee == "dictGet" ||
            call->callee == "dictHas" || call->callee == "dictLen" ||
            call->callee == "dictKeys") {
            const std::size_t expected = call->callee == "dict" ? 0
                                       : (call->callee == "dictLen" ||
                                              call->callee == "dictKeys")
                                           ? 1
                                           : 2;
            if (call->arguments.size() != expected) {
                diagnostics_.error(call->location,
                                   "'" + call->callee + "' expects " +
                                       std::to_string(expected) + " argument(s)");
            }
            call->resolvedFunction = -1;
            if (call->callee == "dict") return Type{TypeKind::Dict, "dict"};
            if (call->callee == "dictGet") {
                if (!call->arguments.empty()) {
                    Type dictArg = typeOf(*call->arguments[0], table);
                    const std::string valuePart = dictTypeParts(dictArg).second;
                    call->resolvedElemType = valuePart;
                    if (!valuePart.empty()) return resolveNamedType(valuePart);
                }
                return Type{TypeKind::Unknown, "auto"};
            }
            if (call->callee == "dictHas") return Type{TypeKind::Bool, "bool"};
            if (call->callee == "dictLen") return Type{TypeKind::Int, "i64"};
            if (!call->arguments.empty()) {
                Type dictArg = typeOf(*call->arguments[0], table);
                const std::string keyPart = dictTypeParts(dictArg).first;
                if (!keyPart.empty()) return Type{TypeKind::Array, keyPart};
            }
            return Type{TypeKind::Array, "array"};
        }
        auto found = functions_.find(call->callee);
        if (found == functions_.end()) {
            auto ext = externalFunctions_.find(call->callee);
            if (ext == externalFunctions_.end()) {
                /* Might be a closure call: a variable holding a closure value. */
                if (auto sym = table.lookup(call->callee)) {
                    call->calleeSlot = sym->slot;
                    call->resolvedFunction = -1;
                    return Type{TypeKind::Unknown, "auto"};
                }
                diagnostics_.error(call->location, "undefined function '" + call->callee + "'");
                call->resolvedFunction = -1;
                return Type{TypeKind::Unknown, "auto"};
            }
            call->resolvedFunction = ext->second;
            return Type{TypeKind::Unknown, "auto"};
        }
        const auto& callee = currentModule_->functions[static_cast<std::size_t>(found->second)];
        if (call->arguments.size() != callee.parameters.size()) {
            diagnostics_.error(call->location, "function '" + callee.name + "' expects " +
                std::to_string(callee.parameters.size()) + " arguments, got " +
                std::to_string(call->arguments.size()));
        } else {
            for (std::size_t i = 0; i < call->arguments.size(); ++i) {
                Type argType = typeOf(*call->arguments[i], table);
                const Type& paramType = callee.parameters[i].annotation ?
                    declaredType(callee.parameters[i].annotation, call->arguments[i]->location) :
                    Type{TypeKind::Unknown, "auto"};
                if (!isAssignableTo(argType, paramType)) {
                    diagnostics_.error(call->arguments[i]->location,
                        "argument " + std::to_string(i + 1) + " to '" + callee.name +
                        "' cannot be " + typeName(argType) + " as " + typeName(paramType));
                }
            }
        }
        call->resolvedFunction = found->second;
        return Type{TypeKind::Unknown, "auto"};
    }
    if (auto* fieldAccess = dynamic_cast<ast::FieldAccessExpr*>(&expr)) {
        // Check if the object is an enum type name (e.g., Color.Red)
        if (auto* ident = dynamic_cast<ast::IdentifierExpr*>(fieldAccess->object.get())) {
            auto enumIt = enums_.find(ident->name);
            if (enumIt != enums_.end()) {
                fieldAccess->isEnumAccess = true;
                int variantIdx = resolveVariantIndex(enumIt->first, fieldAccess->field, fieldAccess->fieldLocation);
                fieldAccess->resolvedFieldIndex = variantIdx;
                if (variantIdx < 0) return Type{TypeKind::Unknown, "auto"};
                ident->resolvedSlot = -1; // type name, not a variable
                return Type{TypeKind::Enum, enumIt->first};
            }
        }
        Type objType = typeOf(*fieldAccess->object, table);
        if (objType.kind == TypeKind::Enum) {
            fieldAccess->isEnumAccess = true;
            int variantIdx = resolveVariantIndex(objType.name, fieldAccess->field, fieldAccess->fieldLocation);
            fieldAccess->resolvedFieldIndex = variantIdx;
            if (variantIdx < 0) return Type{TypeKind::Unknown, "auto"};
            return Type{TypeKind::Enum, objType.name};
        }
        if (objType.kind == TypeKind::Unknown || objType.kind != TypeKind::Struct) {
            diagnostics_.error(fieldAccess->location, "cannot access field of non-struct value");
            fieldAccess->resolvedFieldIndex = -1;
            return Type{TypeKind::Unknown, "auto"};
        }
        int fieldIdx = resolveFieldIndex(objType.name, fieldAccess->field, fieldAccess->fieldLocation);
        fieldAccess->resolvedFieldIndex = fieldIdx;
        if (fieldIdx < 0) return Type{TypeKind::Unknown, "auto"};
        auto it = structs_.find(objType.name);
        if (it != structs_.end() && fieldIdx < static_cast<int>(it->second.fields.size())) {
            fieldAccess->resolvedElemType = it->second.fields[fieldIdx].type.name;
            return it->second.fields[fieldIdx].type;
        }
        return Type{TypeKind::Unknown, "auto"};
    }
    if (auto* arrayLit = dynamic_cast<ast::ArrayLiteralExpr*>(&expr)) {
        Type elementType{TypeKind::Unknown, "auto"};
        for (auto& element : arrayLit->elements) {
            Type elemType = typeOf(*element, table);
            if (elementType.kind == TypeKind::Unknown) {
                elementType = elemType;
            } else if (elemType.kind != TypeKind::Unknown && elemType.kind != elementType.kind) {
                diagnostics_.error(arrayLit->location, "array elements must all have the same type");
                return Type{TypeKind::Unknown, "auto"};
            }
        }
        return Type{TypeKind::Array,
                    (elementType.kind == TypeKind::Unknown ||
                     elementType.kind == TypeKind::Array ||
                     elementType.kind == TypeKind::Dict)
                        ? "array"
                        : elementType.name};
    }
    if (auto* dictLit = dynamic_cast<ast::DictLiteralExpr*>(&expr)) {
        Type keyType{TypeKind::Unknown, "auto"};
        Type valueType{TypeKind::Unknown, "auto"};
        for (auto& [key, value] : dictLit->entries) {
            Type k = typeOf(*key, table);
            Type v = typeOf(*value, table);
            if (keyType.kind == TypeKind::Unknown) {
                keyType = k;
            } else if (k.kind != TypeKind::Unknown && k.kind != keyType.kind) {
                diagnostics_.error(dictLit->location, "dict keys must all have the same type");
                return Type{TypeKind::Unknown, "auto"};
            }
            if (valueType.kind == TypeKind::Unknown) {
                valueType = v;
            } else if (v.kind != TypeKind::Unknown && v.kind != valueType.kind) {
                diagnostics_.error(dictLit->location, "dict values must all have the same type");
                return Type{TypeKind::Unknown, "auto"};
            }
        }
        return Type{TypeKind::Dict, "dict"};
    }
    if (auto* indexExpr = dynamic_cast<ast::ArrayIndexExpr*>(&expr)) {
        Type objType = typeOf(*indexExpr->object, table);
        if (objType.kind == TypeKind::Dict) {
            indexExpr->isDict = true;
            Type keyType = typeOf(*indexExpr->index, table);
            if (keyType.kind == TypeKind::Array || keyType.kind == TypeKind::Dict ||
                keyType.kind == TypeKind::Struct) {
                diagnostics_.error(indexExpr->index->location, "dictionary key must be a scalar value");
            }
            const std::string valuePart = dictTypeParts(objType).second;
            if (!valuePart.empty()) {
                indexExpr->resolvedElemType = valuePart;
                return resolveNamedType(valuePart);
            }
            return Type{TypeKind::Unknown, "auto"};
        }
        if (objType.kind == TypeKind::String) {
            indexExpr->isStringIndex = true;
            Type strIdxType = typeOf(*indexExpr->index, table);
            if (!isNumeric(strIdxType.kind) && strIdxType.kind != TypeKind::Unknown) {
                diagnostics_.error(indexExpr->index->location, "string index must be numeric");
            }
            indexExpr->resolvedElemType = "string";
            return Type{TypeKind::String, "string"};
        }
        if (objType.kind != TypeKind::Unknown && objType.kind != TypeKind::Array) {
            diagnostics_.error(indexExpr->location, "cannot index non-array value");
            return Type{TypeKind::Unknown, "auto"};
        }
        Type idxType = typeOf(*indexExpr->index, table);
        if (!isNumeric(idxType.kind) && idxType.kind != TypeKind::Unknown) {
            diagnostics_.error(indexExpr->index->location, "array index must be numeric");
        }
        if (objType.kind == TypeKind::Array && objType.name != "array" && !objType.name.empty()) {
            indexExpr->resolvedElemType = objType.name;
            if (structs_.find(objType.name) != structs_.end())
                return Type{TypeKind::Struct, objType.name};
            if (enums_.find(objType.name) != enums_.end())
                return Type{TypeKind::Enum, objType.name};
            return typeFromName(objType.name);
        }
        return Type{TypeKind::Unknown, "auto"};
    }
    if (auto* fn = dynamic_cast<ast::FnExpr*>(&expr)) {
        return analyzeFnExpr(*fn, table);
    }
    return Type{TypeKind::Unknown, "auto"};
}

}
