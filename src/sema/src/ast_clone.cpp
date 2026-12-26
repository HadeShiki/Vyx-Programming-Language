#include "vyx/sema/ast_clone.hpp"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace vyx {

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

}  // namespace vyx