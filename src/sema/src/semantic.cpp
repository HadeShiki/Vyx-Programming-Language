#include "vyx/sema/semantic.hpp"

#include <algorithm>
#include <cctype>
#include <unordered_set>

namespace vyx {

namespace {

struct TypeExpr {
    std::string base;
    std::vector<TypeExpr> args;
    bool optional = false;
};

bool parseTypeExprAt(const std::string& text, std::size_t& pos, TypeExpr& out) {
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos]))) ++pos;
    const std::size_t start = pos;
    while (pos < text.size()) {
        const unsigned char c = static_cast<unsigned char>(text[pos]);
        if (std::isalnum(c) || c == '_') ++pos;
        else break;
    }
    if (pos == start) return false;
    out.base = text.substr(start, pos - start);
    out.args.clear();
    out.optional = false;
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos]))) ++pos;
    if (pos < text.size() && text[pos] == '<') {
        ++pos;
        while (true) {
            TypeExpr arg;
            if (!parseTypeExprAt(text, pos, arg)) return false;
            out.args.push_back(std::move(arg));
            while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos]))) ++pos;
            if (pos < text.size() && text[pos] == ',') {
                ++pos;
                continue;
            }
            break;
        }
        if (pos >= text.size() || text[pos] != '>') return false;
        ++pos;
    }
    while (pos < text.size() && text[pos] == '?') {
        out.optional = true;
        ++pos;
    }
    return true;
}

bool parseTypeExprText(const std::string& text, TypeExpr& out) {
    std::size_t pos = 0;
    if (!parseTypeExprAt(text, pos, out)) return false;
    while (pos < text.size() && std::isspace(static_cast<unsigned char>(text[pos]))) ++pos;
    return pos == text.size();
}

std::string renderTypeExpr(const TypeExpr& node) {
    std::string out = node.base;
    if (!node.args.empty()) {
        out += '<';
        for (std::size_t i = 0; i < node.args.size(); ++i) {
            if (i > 0) out += ',';
            out += renderTypeExpr(node.args[i]);
        }
        out += '>';
    }
    if (node.optional) out += '?';
    return out;
}

TypeExpr substituteTypeExpr(TypeExpr node, const std::unordered_map<std::string, Type>& bindings) {
    if (node.args.empty()) {
        auto binding = bindings.find(node.base);
        if (binding != bindings.end()) {
            TypeExpr replacement;
            if (parseTypeExprText(typeName(binding->second), replacement)) {
                replacement.optional = replacement.optional || node.optional;
                return replacement;
            }
        }
    } else {
        for (TypeExpr& arg : node.args) arg = substituteTypeExpr(std::move(arg), bindings);
    }
    return node;
}

}  // namespace

SemanticAnalyzer::SemanticAnalyzer(DiagnosticEngine& diagnostics)
    : diagnostics_(diagnostics), currentModule_(nullptr) {}

void SemanticAnalyzer::registerExternalFunction(const std::string& name, int index) {
    externalFunctions_[name] = index;
}

Type SemanticAnalyzer::declaredType(const std::optional<std::string>& annotation, SourceLocation location) {
    return declaredTypeIn(annotation, activeTypeBindings_, location);
}

Type SemanticAnalyzer::declaredTypeIn(const std::optional<std::string>& annotation,
                                      const std::unordered_map<std::string, Type>& bindings,
                                      SourceLocation location) {
    if (!annotation) return Type{TypeKind::Unknown, "auto"};
    {
        std::string rawBase = *annotation;
        bool rawOptional = false;
        while (!rawBase.empty() && rawBase.back() == '?') {
            rawOptional = true;
            rawBase.pop_back();
        }
        auto binding = bindings.find(rawBase);
        if (binding != bindings.end()) {
            Type bound = binding->second;
            if (rawOptional) bound.optional = true;
            return bound;
        }
    }
    TypeExpr node;
    if (!parseTypeExprText(*annotation, node)) {
        diagnostics_.error(location, "unknown type '" + *annotation + "'");
        return Type{TypeKind::Unknown, *annotation};
    }
    node = substituteTypeExpr(std::move(node), bindings);
    const bool optional = node.optional;
    node.optional = false;

    if (node.args.empty()) {
        auto genericStruct = genericStructs_.find(node.base);
        if (genericStruct != genericStructs_.end()) {
            diagnostics_.error(location, "generic struct '" + node.base + "' expects " +
                                            std::to_string(genericStruct->second.typeParams.size()) +
                                            " type argument(s)");
            return Type{TypeKind::Unknown, renderTypeExpr(node)};
        }
        auto genericEnum = genericEnums_.find(node.base);
        if (genericEnum != genericEnums_.end()) {
            diagnostics_.error(location, "generic enum '" + node.base + "' expects " +
                                            std::to_string(genericEnum->second.typeParams.size()) +
                                            " type argument(s)");
            return Type{TypeKind::Unknown, renderTypeExpr(node)};
        }
        Type type;
        if (structs_.find(node.base) != structs_.end()) {
            type = Type{TypeKind::Struct, node.base};
        } else if (enums_.find(node.base) != enums_.end()) {
            type = Type{TypeKind::Enum, node.base};
        } else if (!isKnownTypeName(node.base) || node.base.empty()) {
            diagnostics_.error(location, "unknown type '" + *annotation + "'");
            return Type{TypeKind::Unknown, *annotation};
        } else {
            type = typeFromName(node.base);
        }
        type.optional = optional;
        return type;
    }

    const std::string key = renderTypeExpr(node);
    auto stIt = genericStructs_.find(node.base);
    if (stIt != genericStructs_.end()) {
        if (node.args.size() != stIt->second.typeParams.size()) {
            diagnostics_.error(location, "generic struct '" + node.base + "' expects " +
                                            std::to_string(stIt->second.typeParams.size()) +
                                            " type argument(s), got " +
                                            std::to_string(node.args.size()));
            return Type{TypeKind::Unknown, key};
        }
        std::unordered_map<std::string, Type> argBindings;
        for (std::size_t i = 0; i < node.args.size(); ++i) {
            const std::string argText = renderTypeExpr(node.args[i]);
            Type argType = declaredTypeIn(argText, {}, location);
            argBindings[stIt->second.typeParams[i]] = argType;
        }
        if (structs_.find(key) == structs_.end()) {
            StructType placeholder;
            placeholder.name = key;
            structs_[key] = placeholder;
            StructType built;
            built.name = key;
            for (std::size_t i = 0; i < stIt->second.fieldNames.size(); ++i) {
                Type fieldType = declaredTypeIn(stIt->second.fieldAnnotations[i], argBindings,
                                                stIt->second.fieldLocations[i]);
                built.fields.push_back(StructField{stIt->second.fieldNames[i], fieldType,
                                                   static_cast<int>(i)});
            }
            structs_[key] = std::move(built);
        }
        Type result{TypeKind::Struct, key};
        result.optional = optional;
        return result;
    }
    auto enIt = genericEnums_.find(node.base);
    if (enIt != genericEnums_.end()) {
        if (node.args.size() != enIt->second.typeParams.size()) {
            diagnostics_.error(location, "generic enum '" + node.base + "' expects " +
                                            std::to_string(enIt->second.typeParams.size()) +
                                            " type argument(s), got " +
                                            std::to_string(node.args.size()));
            return Type{TypeKind::Unknown, key};
        }
        for (const TypeExpr& arg : node.args) {
            (void)declaredTypeIn(renderTypeExpr(arg), {}, location);
        }
        if (enums_.find(key) == enums_.end()) {
            EnumType et;
            et.name = key;
            for (std::size_t i = 0; i < enIt->second.variants.size(); ++i) {
                et.variants.push_back(EnumVariant{enIt->second.variants[i], static_cast<int>(i)});
            }
            enums_[key] = std::move(et);
        }
        Type result{TypeKind::Enum, key};
        result.optional = optional;
        return result;
    }
    if (structs_.find(node.base) != structs_.end() || enums_.find(node.base) != enums_.end() ||
        isKnownTypeName(node.base)) {
        diagnostics_.error(location, "type '" + node.base + "' is not generic");
    } else {
        diagnostics_.error(location, "unknown type '" + *annotation + "'");
    }
    return Type{TypeKind::Unknown, key};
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

std::unique_ptr<ast::BaseExpr> cloneExpr(const ast::BaseExpr& expr);
std::unique_ptr<ast::BaseStmt> cloneStmt(const ast::BaseStmt& stmt);
std::unique_ptr<ast::BlockStmt> cloneBlock(const ast::BlockStmt& block);

std::unique_ptr<ast::BlockStmt> cloneBlock(const ast::BlockStmt& block) {
    auto copy = std::make_unique<ast::BlockStmt>();
    copy->location = block.location;
    for (const auto& stmt : block.statements) copy->statements.push_back(cloneStmt(*stmt));
    return copy;
}

std::unique_ptr<ast::BaseExpr> cloneExpr(const ast::BaseExpr& expr) {
    if (auto* e = dynamic_cast<const ast::LiteralExpr*>(&expr)) {
        auto copy = std::make_unique<ast::LiteralExpr>();
        copy->location = e->location;
        copy->value = e->value;
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::IdentifierExpr*>(&expr)) {
        auto copy = std::make_unique<ast::IdentifierExpr>();
        copy->location = e->location;
        copy->name = e->name;
        copy->resolvedSlot = e->resolvedSlot;
        copy->resolvedUpvalueIndex = e->resolvedUpvalueIndex;
        copy->resolvedFunction = e->resolvedFunction;
        copy->resolvedFunctionName = e->resolvedFunctionName;
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::UnaryExpr*>(&expr)) {
        auto copy = std::make_unique<ast::UnaryExpr>();
        copy->location = e->location;
        copy->op = e->op;
        copy->operand = cloneExpr(*e->operand);
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::BinaryExpr*>(&expr)) {
        auto copy = std::make_unique<ast::BinaryExpr>();
        copy->location = e->location;
        copy->op = e->op;
        copy->left = cloneExpr(*e->left);
        copy->right = cloneExpr(*e->right);
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::ConditionalExpr*>(&expr)) {
        auto copy = std::make_unique<ast::ConditionalExpr>();
        copy->location = e->location;
        copy->condition = cloneExpr(*e->condition);
        copy->thenExpr = cloneExpr(*e->thenExpr);
        copy->elseExpr = cloneExpr(*e->elseExpr);
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::CallExpr*>(&expr)) {
        auto copy = std::make_unique<ast::CallExpr>();
        copy->location = e->location;
        copy->callee = e->callee;
        for (const auto& arg : e->arguments) copy->arguments.push_back(cloneExpr(*arg));
        copy->resolvedFunction = e->resolvedFunction;
        copy->calleeSlot = e->calleeSlot;
        copy->auxIndexSlot = e->auxIndexSlot;
        copy->auxAccSlot = e->auxAccSlot;
        copy->resolvedElemType = e->resolvedElemType;
        copy->resolvedName = e->resolvedName;
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::ArrayLiteralExpr*>(&expr)) {
        auto copy = std::make_unique<ast::ArrayLiteralExpr>();
        copy->location = e->location;
        for (const auto& element : e->elements) copy->elements.push_back(cloneExpr(*element));
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::DictLiteralExpr*>(&expr)) {
        auto copy = std::make_unique<ast::DictLiteralExpr>();
        copy->location = e->location;
        for (const auto& entry : e->entries)
            copy->entries.emplace_back(cloneExpr(*entry.first), cloneExpr(*entry.second));
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::ArrayIndexExpr*>(&expr)) {
        auto copy = std::make_unique<ast::ArrayIndexExpr>();
        copy->location = e->location;
        copy->object = cloneExpr(*e->object);
        copy->index = cloneExpr(*e->index);
        copy->isDict = e->isDict;
        copy->isStringIndex = e->isStringIndex;
        copy->resolvedElemType = e->resolvedElemType;
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::FieldAccessExpr*>(&expr)) {
        auto copy = std::make_unique<ast::FieldAccessExpr>();
        copy->location = e->location;
        copy->object = cloneExpr(*e->object);
        copy->field = e->field;
        copy->fieldLocation = e->fieldLocation;
        copy->resolvedFieldIndex = e->resolvedFieldIndex;
        copy->isEnumAccess = e->isEnumAccess;
        copy->resolvedElemType = e->resolvedElemType;
        return copy;
    }
    if (auto* e = dynamic_cast<const ast::FnExpr*>(&expr)) {
        auto copy = std::make_unique<ast::FnExpr>();
        copy->location = e->location;
        copy->parameters = e->parameters;
        copy->returnAnnotation = e->returnAnnotation;
        copy->body = e->body ? cloneBlock(*e->body) : nullptr;
        copy->upvalues = e->upvalues;
        copy->resolvedFunction = e->resolvedFunction;
        return copy;
    }
    return nullptr;
}

std::unique_ptr<ast::BaseStmt> cloneStmt(const ast::BaseStmt& stmt) {
    if (auto* s = dynamic_cast<const ast::LetStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::LetStmt>();
        copy->location = s->location;
        copy->name = s->name;
        copy->nameLocation = s->nameLocation;
        copy->annotation = s->annotation;
        copy->initializer = s->initializer ? cloneExpr(*s->initializer) : nullptr;
        copy->slot = s->slot;
        copy->isConst = s->isConst;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::AssignStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::AssignStmt>();
        copy->location = s->location;
        copy->name = s->name;
        copy->nameLocation = s->nameLocation;
        copy->value = cloneExpr(*s->value);
        copy->resolvedSlot = s->resolvedSlot;
        copy->resolvedUpvalueIndex = s->resolvedUpvalueIndex;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::ExprStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::ExprStmt>();
        copy->location = s->location;
        copy->expression = cloneExpr(*s->expression);
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::ReturnStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::ReturnStmt>();
        copy->location = s->location;
        copy->value = s->value ? cloneExpr(*s->value) : nullptr;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::IfStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::IfStmt>();
        copy->location = s->location;
        copy->condition = cloneExpr(*s->condition);
        copy->thenBranch = s->thenBranch ? cloneBlock(*s->thenBranch) : nullptr;
        copy->elseBranch = s->elseBranch ? cloneBlock(*s->elseBranch) : nullptr;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::WhileStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::WhileStmt>();
        copy->location = s->location;
        copy->condition = cloneExpr(*s->condition);
        copy->body = s->body ? cloneBlock(*s->body) : nullptr;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::TryStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::TryStmt>();
        copy->location = s->location;
        copy->tryBody = s->tryBody ? cloneBlock(*s->tryBody) : nullptr;
        copy->catchBody = s->catchBody ? cloneBlock(*s->catchBody) : nullptr;
        copy->errorSlot = s->errorSlot;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::DoWhileStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::DoWhileStmt>();
        copy->location = s->location;
        copy->body = s->body ? cloneBlock(*s->body) : nullptr;
        copy->condition = cloneExpr(*s->condition);
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::ForStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::ForStmt>();
        copy->location = s->location;
        copy->init = s->init ? cloneStmt(*s->init) : nullptr;
        copy->condition = s->condition ? cloneExpr(*s->condition) : nullptr;
        copy->update = s->update ? cloneStmt(*s->update) : nullptr;
        copy->body = s->body ? cloneBlock(*s->body) : nullptr;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::ForInStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::ForInStmt>();
        copy->location = s->location;
        copy->varName = s->varName;
        copy->varLocation = s->varLocation;
        copy->iterable = cloneExpr(*s->iterable);
        copy->body = s->body ? cloneBlock(*s->body) : nullptr;
        copy->indexSlot = s->indexSlot;
        copy->valueSlot = s->valueSlot;
        copy->iterKind = s->iterKind;
        copy->elemType = s->elemType;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::BreakStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::BreakStmt>();
        copy->location = s->location;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::ContinueStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::ContinueStmt>();
        copy->location = s->location;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::StructDecl*>(&stmt)) {
        auto copy = std::make_unique<ast::StructDecl>();
        copy->location = s->location;
        copy->name = s->name;
        copy->typeParameters = s->typeParameters;
        copy->fields = s->fields;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::EnumDecl*>(&stmt)) {
        auto copy = std::make_unique<ast::EnumDecl>();
        copy->location = s->location;
        copy->name = s->name;
        copy->typeParameters = s->typeParameters;
        copy->variants = s->variants;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::FieldAssignStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::FieldAssignStmt>();
        copy->location = s->location;
        copy->object = cloneExpr(*s->object);
        copy->field = s->field;
        copy->fieldLocation = s->fieldLocation;
        copy->value = cloneExpr(*s->value);
        copy->resolvedFieldIndex = s->resolvedFieldIndex;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::ArrayAssignStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::ArrayAssignStmt>();
        copy->location = s->location;
        copy->object = cloneExpr(*s->object);
        copy->index = cloneExpr(*s->index);
        copy->value = cloneExpr(*s->value);
        copy->isDict = s->isDict;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::ImportStmt*>(&stmt)) {
        auto copy = std::make_unique<ast::ImportStmt>();
        copy->location = s->location;
        copy->path = s->path;
        copy->pathLocation = s->pathLocation;
        return copy;
    }
    if (auto* s = dynamic_cast<const ast::BlockStmt*>(&stmt)) return cloneBlock(*s);
    return nullptr;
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
    activeTypeBindings_.clear();

    /* Validate top-of-file ![...] attributes. */
    static const std::unordered_set<std::string> validAttrNames = {
        "allow", "debug", "gc", "optimize", "native"
    };
    for (const auto& attr : module.attributes) {
        if (validAttrNames.find(attr.name) == validAttrNames.end()) {
            diagnostics_.error(attr.location, "unknown attribute '!" + attr.name + "'");
            continue;
        }
        if (attr.name == "gc") {
            if (attr.args.size() != 1 ||
                (attr.args[0] != "tracing" && attr.args[0] != "manual")) {
                diagnostics_.error(attr.location, "!gc expects 'tracing' or 'manual'");
            }
        } else if (attr.name == "optimize") {
            if (attr.args.size() != 1 ||
                (attr.args[0] != "speed" && attr.args[0] != "size" &&
                 attr.args[0] != "off" && attr.args[0] != "0" &&
                 attr.args[0] != "1" && attr.args[0] != "2")) {
                diagnostics_.error(attr.location, "!optimize expects 'speed', 'size', 'off', '0', '1', or '2'");
            }
        } else if (attr.name == "debug") {
            if (attr.args.size() != 1 ||
                (attr.args[0] != "trace" && attr.args[0] != "off" && attr.args[0] != "on")) {
                diagnostics_.error(attr.location, "!debug expects 'trace', 'off', or 'on'");
            }
        } else if (attr.name == "native") {
            if (attr.args.size() != 1 ||
                (attr.args[0] != "cdecl" && attr.args[0] != "stdcall")) {
                diagnostics_.error(attr.location, "!native expects 'cdecl' or 'stdcall'");
            }
        }
        /* !allow takes any identifiers — no further validation needed */
    }

    // Pass 0: collect struct/enum declarations. Generic declarations are
    // stored as templates and instantiated on demand by declaredTypeIn().
    std::unordered_set<std::string> seenStructs;
    std::unordered_set<std::string> seenEnums;
    std::vector<ast::StructDecl*> plainStructs;
    std::vector<ast::EnumDecl*> plainEnums;
    for (auto& stmt : module.statements) {
        if (auto* structDecl = dynamic_cast<ast::StructDecl*>(stmt.get())) {
            if (!seenStructs.insert(structDecl->name).second) {
                diagnostics_.error(structDecl->location, "duplicate struct '" + structDecl->name + "'");
                continue;
            }
            if (!structDecl->typeParameters.empty()) {
                std::unordered_set<std::string> seenParams;
                for (const std::string& param : structDecl->typeParameters) {
                    if (!seenParams.insert(param).second) {
                        diagnostics_.error(structDecl->location,
                                           "duplicate type parameter '" + param + "'");
                    }
                }
                GenericStructInfo info;
                info.typeParams = structDecl->typeParameters;
                for (const auto& field : structDecl->fields) {
                    info.fieldNames.push_back(field.name);
                    info.fieldAnnotations.push_back(field.annotation.value_or(""));
                    info.fieldLocations.push_back(field.location);
                }
                genericStructs_[structDecl->name] = std::move(info);
            } else {
                plainStructs.push_back(structDecl);
            }
        }
        if (auto* enumDecl = dynamic_cast<ast::EnumDecl*>(stmt.get())) {
            if (!seenEnums.insert(enumDecl->name).second) {
                diagnostics_.error(enumDecl->location, "duplicate enum '" + enumDecl->name + "'");
                continue;
            }
            if (!enumDecl->typeParameters.empty()) {
                std::unordered_set<std::string> seenParams;
                for (const std::string& param : enumDecl->typeParameters) {
                    if (!seenParams.insert(param).second) {
                        diagnostics_.error(enumDecl->location,
                                           "duplicate type parameter '" + param + "'");
                    }
                }
                GenericEnumInfo info;
                info.typeParams = enumDecl->typeParameters;
                for (const auto& variant : enumDecl->variants) info.variants.push_back(variant.name);
                genericEnums_[enumDecl->name] = std::move(info);
            } else {
                plainEnums.push_back(enumDecl);
            }
        }
    }
    for (ast::StructDecl* structDecl : plainStructs) {
        StructType st;
        st.name = structDecl->name;
        for (std::size_t i = 0; i < structDecl->fields.size(); ++i) {
            auto& field = structDecl->fields[i];
            Type fieldType = declaredType(field.annotation, field.location);
            st.fields.push_back(StructField{field.name, fieldType, static_cast<int>(i)});
        }
        structs_[structDecl->name] = std::move(st);
    }
    for (ast::EnumDecl* enumDecl : plainEnums) {
        EnumType et;
        et.name = enumDecl->name;
        for (std::size_t i = 0; i < enumDecl->variants.size(); ++i) {
            et.variants.push_back(EnumVariant{enumDecl->variants[i].name, static_cast<int>(i)});
        }
        enums_[enumDecl->name] = std::move(et);
    }

    // Pass 1: collect global function indices (main module first).
    static const std::unordered_set<std::string> validFnAttrs = {
        "inline", "noinline", "pure", "deprecated", "export", "noreturn", "nocapture"
    };
    for (std::size_t i = 0; i < module.functions.size(); ++i) {
        ast::FunctionDecl& fn = module.functions[i];
        fn.index = static_cast<int>(i);
        if (functions_.find(fn.name) != functions_.end() ||
            genericFunctions_.find(fn.name) != genericFunctions_.end()) {
            diagnostics_.error(fn.location, "duplicate function '" + fn.name + "'");
        }

        /* Validate function-level attributes. */
        for (const auto& attr : fn.attributes) {
            if (validFnAttrs.find(attr.name) == validFnAttrs.end()) {
                diagnostics_.error(attr.location, "unknown function attribute '!" + attr.name + "'");
                continue;
            }
            if (attr.name == "deprecated" && attr.args.size() > 1) {
                diagnostics_.error(attr.location, "!deprecated takes at most one message argument");
            }
            if (attr.name == "export" && !attr.args.empty()) {
                diagnostics_.error(attr.location, "!export takes no arguments");
            }
            if (attr.name == "inline" && !attr.args.empty()) {
                diagnostics_.error(attr.location, "!inline takes no arguments");
            }
            if (attr.name == "pure" && !attr.args.empty()) {
                diagnostics_.error(attr.location, "!pure takes no arguments");
            }
            if (attr.name == "deprecated") {
                deprecatedFunctions_.insert(fn.name);
            }
        }

        if (fn.typeParameters.empty()) {
            functions_[fn.name] = static_cast<int>(i);
            continue;
        }
        std::unordered_set<std::string> seenParams;
        for (const std::string& param : fn.typeParameters) {
            if (!seenParams.insert(param).second) {
                diagnostics_.error(fn.location, "duplicate type parameter '" + param + "'");
            }
        }
        auto validateTypeNode = [&](const auto& self, const TypeExpr& node,
                                    SourceLocation location, const std::string& full) -> void {
            if (node.args.empty()) {
                if (seenParams.find(node.base) != seenParams.end()) return;
                if (genericStructs_.find(node.base) != genericStructs_.end()) {
                    diagnostics_.error(location, "generic struct '" + node.base + "' expects " +
                                                    std::to_string(genericStructs_[node.base].typeParams.size()) +
                                                    " type argument(s)");
                    return;
                }
                if (genericEnums_.find(node.base) != genericEnums_.end()) {
                    diagnostics_.error(location, "generic enum '" + node.base + "' expects " +
                                                    std::to_string(genericEnums_[node.base].typeParams.size()) +
                                                    " type argument(s)");
                    return;
                }
                if (structs_.find(node.base) != structs_.end()) return;
                if (enums_.find(node.base) != enums_.end()) return;
                if (isKnownTypeName(node.base) && !node.base.empty()) return;
                diagnostics_.error(location, "unknown type '" + full + "'");
                return;
            }
            if (seenParams.find(node.base) != seenParams.end()) {
                diagnostics_.error(location, "type parameter '" + node.base + "' takes no type arguments");
                return;
            }
            auto gs = genericStructs_.find(node.base);
            auto ge = genericEnums_.find(node.base);
            if (gs != genericStructs_.end()) {
                if (node.args.size() != gs->second.typeParams.size()) {
                    diagnostics_.error(location, "generic struct '" + node.base + "' expects " +
                                                    std::to_string(gs->second.typeParams.size()) +
                                                    " type argument(s), got " +
                                                    std::to_string(node.args.size()));
                    return;
                }
            } else if (ge != genericEnums_.end()) {
                if (node.args.size() != ge->second.typeParams.size()) {
                    diagnostics_.error(location, "generic enum '" + node.base + "' expects " +
                                                    std::to_string(ge->second.typeParams.size()) +
                                                    " type argument(s), got " +
                                                    std::to_string(node.args.size()));
                    return;
                }
            } else if (structs_.find(node.base) != structs_.end() ||
                       enums_.find(node.base) != enums_.end() ||
                       (isKnownTypeName(node.base) && !node.base.empty())) {
                diagnostics_.error(location, "type '" + node.base + "' is not generic");
                return;
            } else {
                diagnostics_.error(location, "unknown type '" + full + "'");
                return;
            }
            for (const TypeExpr& arg : node.args) self(self, arg, location, full);
        };
        auto validateAnnotation = [&](const std::string& annotation, SourceLocation location) {
            TypeExpr node;
            if (!parseTypeExprText(annotation, node)) {
                diagnostics_.error(location, "unknown type '" + annotation + "'");
                return;
            }
            validateTypeNode(validateTypeNode, node, location, annotation);
        };
        for (const ast::Parameter& parameter : fn.parameters) {
            if (parameter.annotation) validateAnnotation(*parameter.annotation, parameter.location);
        }
        if (!fn.returnAnnotation.empty()) validateAnnotation(fn.returnAnnotation, fn.location);
        genericFunctions_[fn.name] = static_cast<int>(i);
    }

    std::unordered_set<std::size_t> analyzed;
    auto drainFunctions = [&]() {
        for (std::size_t i = 0; i < module.functions.size(); ++i) {
            if (analyzed.find(i) != analyzed.end()) continue;
            analyzed.insert(i);
            const std::string& name = module.functions[i].name;
            if (name.rfind("$closure_", 0) == 0) continue;
            if (!module.functions[i].typeParameters.empty()) continue;
            analyzeFunctionAt(i);
        }
    };
    drainFunctions();

    currentReturnType_.clear();
    activeTypeBindings_.clear();
    SymbolTable table;
    table.pushScope();
    for (auto& stmt : module.statements) analyzeStmt(*stmt, table, false, false);
    module.maxSlots = table.maxSlots();
    drainFunctions();
    return !diagnostics_.hasErrors();
}

void SemanticAnalyzer::analyzeFunctionAt(std::size_t index) {
    activeTypeBindings_.clear();
    for (const auto& binding : currentModule_->functions[index].typeBindings) {
        activeTypeBindings_[binding.first] = binding.second;
    }
    currentReturnType_ = currentModule_->functions[index].returnAnnotation;
    SymbolTable table;
    table.pushScope();
    const std::size_t paramCount = currentModule_->functions[index].parameters.size();
    for (std::size_t p = 0; p < paramCount; ++p) {
        const std::optional<std::string> annotation =
            currentModule_->functions[index].parameters[p].annotation;
        const SourceLocation location = currentModule_->functions[index].parameters[p].location;
        Type paramType = declaredType(annotation, location);
        currentModule_->functions[index].parameters[p].annotation =
            typeName(paramType) == "auto" ? std::nullopt : std::optional<std::string>(typeName(paramType));
        table.declare(currentModule_->functions[index].parameters[p].name, paramType, location,
                      false);
    }
    ast::BlockStmt* body = currentModule_->functions[index].body.get();
    if (body) analyzeBlock(*body, table, true, false);
    currentModule_->functions[index].maxSlots = table.maxSlots();
    activeTypeBindings_.clear();
    currentReturnType_.clear();
}

Type SemanticAnalyzer::instantiateGenericCall(ast::CallExpr& call, int templateIndex,
                                              SymbolTable& table) {
    if (templateIndex < 0 || templateIndex >= static_cast<int>(currentModule_->functions.size())) {
        return Type{TypeKind::Unknown, "auto"};
    }
    const std::vector<std::string> typeParams =
        currentModule_->functions[static_cast<std::size_t>(templateIndex)].typeParameters;
    std::vector<std::optional<std::string>> paramAnnotations;
    for (const ast::Parameter& parameter :
         currentModule_->functions[static_cast<std::size_t>(templateIndex)].parameters) {
        paramAnnotations.push_back(parameter.annotation);
    }
    const std::string returnAnnotation =
        currentModule_->functions[static_cast<std::size_t>(templateIndex)].returnAnnotation;
    const std::string templateName = call.callee;
    const SourceLocation templateLocation =
        currentModule_->functions[static_cast<std::size_t>(templateIndex)].location;

    std::vector<Type> argTypes;
    argTypes.reserve(call.arguments.size());
    for (auto& arg : call.arguments) argTypes.push_back(typeOf(*arg, table));

    if (argTypes.size() != paramAnnotations.size()) {
        diagnostics_.error(call.location, "function '" + templateName + "' expects " +
                                              std::to_string(paramAnnotations.size()) +
                                              " arguments, got " + std::to_string(argTypes.size()));
        call.resolvedFunction = -1;
        return Type{TypeKind::Unknown, "auto"};
    }

    auto isTypeParam = [&](const std::string& base) {
        return std::find(typeParams.begin(), typeParams.end(), base) != typeParams.end();
    };

    std::unordered_map<std::string, Type> bindings;
    auto unify = [&](const auto& self, const TypeExpr& param, const Type& arg,
                     bool stripOptional) -> void {
        if (arg.kind == TypeKind::Unknown) return;
        if (param.args.empty() && isTypeParam(param.base)) {
            if (bindings.find(param.base) != bindings.end()) return;
            Type stored = arg;
            if (param.optional || stripOptional) stored.optional = false;
            bindings[param.base] = stored;
            return;
        }
        if (param.args.empty()) return;
        if (arg.kind != TypeKind::Struct && arg.kind != TypeKind::Enum) return;
        TypeExpr argNode;
        if (!parseTypeExprText(arg.name, argNode)) return;
        if (argNode.base != param.base || argNode.args.size() != param.args.size()) return;
        for (std::size_t j = 0; j < param.args.size(); ++j) {
            Type argType = declaredTypeIn(renderTypeExpr(argNode.args[j]), {}, call.location);
            self(self, param.args[j], argType, false);
        }
    };
    for (std::size_t i = 0; i < paramAnnotations.size(); ++i) {
        if (!paramAnnotations[i]) continue;
        TypeExpr paramNode;
        if (!parseTypeExprText(*paramAnnotations[i], paramNode)) continue;
        unify(unify, paramNode, argTypes[i], paramNode.optional);
    }

    bool missingBinding = false;
    for (const std::string& name : typeParams) {
        if (bindings.find(name) == bindings.end()) {
            diagnostics_.error(call.location, "cannot infer type parameter '" + name +
                                                  "' in call to '" + templateName + "'");
            missingBinding = true;
        }
    }
    if (missingBinding) {
        call.resolvedFunction = -1;
        return Type{TypeKind::Unknown, "auto"};
    }

    for (std::size_t i = 0; i < paramAnnotations.size(); ++i) {
        if (!paramAnnotations[i]) continue;
        Type paramType = declaredTypeIn(paramAnnotations[i], bindings, call.arguments[i]->location);
        if (!isAssignableTo(argTypes[i], paramType)) {
            diagnostics_.error(call.arguments[i]->location,
                               "argument " + std::to_string(i + 1) + " to '" + templateName +
                                   "' cannot be " + typeName(argTypes[i]) + " as " +
                                   typeName(paramType));
        }
    }

    std::string key = std::to_string(templateIndex);
    for (const std::string& name : typeParams) key += "|" + typeName(bindings[name]);
    auto existing = genericSpecializations_.find(key);
    int specIndex = -1;
    if (existing != genericSpecializations_.end()) {
        specIndex = existing->second;
    } else {
        std::string mangle;
        for (const std::string& name : typeParams) {
            mangle += '_';
            const std::string text = typeName(bindings[name]);
            for (const char ch : text) {
                const unsigned char c = static_cast<unsigned char>(ch);
                if (std::isalnum(c)) mangle += static_cast<char>(c);
                else if (ch == '?') mangle += "_opt";
                else mangle += '_';
            }
        }
        if (mangle.empty()) mangle = "_spec";
        const ast::FunctionDecl& tmpl =
            currentModule_->functions[static_cast<std::size_t>(templateIndex)];
        ast::FunctionDecl clone;
        clone.name = templateName + "$" + mangle;
        clone.location = templateLocation;
        clone.returnAnnotation = returnAnnotation;
        clone.parameters = tmpl.parameters;
        if (tmpl.body) clone.body = cloneBlock(*tmpl.body);
        for (const std::string& name : typeParams) {
            clone.typeBindings.emplace_back(name, bindings[name]);
        }
        clone.index = static_cast<int>(currentModule_->functions.size());
        specIndex = clone.index;
        currentModule_->functions.push_back(std::move(clone));
        genericSpecializations_[key] = specIndex;
    }
    call.resolvedFunction = specIndex;
    call.calleeSlot = -1;
    call.resolvedName = currentModule_->functions[static_cast<std::size_t>(specIndex)].name;
    if (returnAnnotation.empty()) return Type{TypeKind::Unknown, "auto"};
    return declaredTypeIn(returnAnnotation, bindings, call.location);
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
            auto localFunction = functions_.find(ident->name);
            if (localFunction != functions_.end()) {
                ident->resolvedSlot = -1;
                ident->resolvedFunction = localFunction->second;
                ident->resolvedFunctionName = ident->name;
                return Type{TypeKind::Function, ident->name};
            }
            auto externalFunction = externalFunctions_.find(ident->name);
            if (externalFunction != externalFunctions_.end()) {
                ident->resolvedSlot = -1;
                ident->resolvedFunction = externalFunction->second;
                ident->resolvedFunctionName = ident->name;
                return Type{TypeKind::Function, ident->name};
            }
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
        const bool optional = thenType.optional || elseType.optional;
        thenType.optional = false;
        elseType.optional = false;
        Type result;
        if (thenType == elseType) {
            result = thenType;
        } else if (isNumeric(thenType.kind) && isNumeric(elseType.kind)) {
            result = Type{TypeKind::Float, "f64"};
        } else {
            return Type{TypeKind::Unknown, "auto"};
        }
        result.optional = optional;
        return result;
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
        auto genericFound = genericFunctions_.find(call->callee);
        if (genericFound != genericFunctions_.end()) {
            return instantiateGenericCall(*call, genericFound->second, table);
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
        if (deprecatedFunctions_.find(callee.name) != deprecatedFunctions_.end()) {
            std::string msg = "function '" + callee.name + "' is deprecated";
            for (const auto& attr : callee.attributes) {
                if (attr.name == "deprecated" && attr.args.size() == 1) {
                    msg += ": " + attr.args[0];
                    break;
                }
            }
            diagnostics_.warning(call->location, msg);
        }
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
        // Check if the object is an enum type name (e.g., Color.Red or Maybe<int>.Some)
        if (auto* ident = dynamic_cast<ast::IdentifierExpr*>(fieldAccess->object.get())) {
            auto genericEnumIt = genericEnums_.find(ident->name);
            if (genericEnumIt != genericEnums_.end()) {
                fieldAccess->isEnumAccess = true;
                int variantIdx = -1;
                for (std::size_t i = 0; i < genericEnumIt->second.variants.size(); ++i) {
                    if (genericEnumIt->second.variants[i] == fieldAccess->field) {
                        variantIdx = static_cast<int>(i);
                        break;
                    }
                }
                if (variantIdx < 0) {
                    diagnostics_.error(fieldAccess->fieldLocation,
                                       "enum '" + ident->name + "' has no variant '" +
                                           fieldAccess->field);
                    return Type{TypeKind::Unknown, "auto"};
                }
                fieldAccess->resolvedFieldIndex = variantIdx;
                ident->resolvedSlot = -1;
                return Type{TypeKind::Enum, ident->name};
            }
            if (enums_.find(ident->name) == enums_.end() &&
                ident->name.find('<') != std::string::npos) {
                Type resolved = declaredTypeIn(ident->name, activeTypeBindings_,
                                               fieldAccess->location);
                if (resolved.kind == TypeKind::Enum) {
                    fieldAccess->isEnumAccess = true;
                    int variantIdx = resolveVariantIndex(resolved.name, fieldAccess->field,
                                                         fieldAccess->fieldLocation);
                    fieldAccess->resolvedFieldIndex = variantIdx;
                    if (variantIdx < 0) return Type{TypeKind::Unknown, "auto"};
                    ident->resolvedSlot = -1;
                    resolved.optional = false;
                    return resolved;
                }
            }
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
