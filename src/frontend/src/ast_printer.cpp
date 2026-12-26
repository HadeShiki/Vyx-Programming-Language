#include "vyx/frontend/ast_printer.hpp"

#include <charconv>
#include <sstream>
#include <system_error>

namespace vyx {
namespace {

void indent(std::ostringstream& out, int depth) {
    out << std::string(static_cast<std::size_t>(depth * 2), ' ');
}

void printExpr(const ast::BaseExpr& expr, std::ostringstream& out, int depth) {
    indent(out, depth);
    if (const auto* literal = dynamic_cast<const ast::LiteralExpr*>(&expr)) {
        if (std::holds_alternative<std::monostate>(literal->value)) out << "nil";
        else if (std::holds_alternative<bool>(literal->value)) out << (std::get<bool>(literal->value) ? "true" : "false");
        else if (std::holds_alternative<std::int64_t>(literal->value)) out << std::get<std::int64_t>(literal->value);
        else if (std::holds_alternative<double>(literal->value)) out << std::get<double>(literal->value);
        else out << '"' << std::get<std::string>(literal->value) << '"';
        out << '\n';
        return;
    }
    if (const auto* ident = dynamic_cast<const ast::IdentifierExpr*>(&expr)) {
        out << "ident " << ident->name << '\n';
        return;
    }
    if (const auto* unary = dynamic_cast<const ast::UnaryExpr*>(&expr)) {
        out << "unary " << unary->op << '\n';
        printExpr(*unary->operand, out, depth + 1);
        return;
    }
    if (const auto* binary = dynamic_cast<const ast::BinaryExpr*>(&expr)) {
        out << "binary " << binary->op << '\n';
        printExpr(*binary->left, out, depth + 1);
        printExpr(*binary->right, out, depth + 1);
        return;
    }
    if (const auto* call = dynamic_cast<const ast::CallExpr*>(&expr)) {
        out << "call " << call->callee << '\n';
        for (const auto& arg : call->arguments) printExpr(*arg, out, depth + 1);
        return;
    }
    if (const auto* cond = dynamic_cast<const ast::ConditionalExpr*>(&expr)) {
        out << "cond\n";
        printExpr(*cond->condition, out, depth + 1);
        printExpr(*cond->thenExpr, out, depth + 1);
        printExpr(*cond->elseExpr, out, depth + 1);
        return;
    }
    if (const auto* arr = dynamic_cast<const ast::ArrayLiteralExpr*>(&expr)) {
        out << "array\n";
        for (const auto& el : arr->elements) printExpr(*el, out, depth + 1);
        return;
    }
    if (const auto* idx = dynamic_cast<const ast::ArrayIndexExpr*>(&expr)) {
        out << (idx->isDict ? "dictIndex\n" : "index\n");
        printExpr(*idx->object, out, depth + 1);
        printExpr(*idx->index, out, depth + 1);
        return;
    }
    if (const auto* field = dynamic_cast<const ast::FieldAccessExpr*>(&expr)) {
        out << (field->isEnumAccess ? "enumAccess " : "fieldAccess ") << field->field << '\n';
        printExpr(*field->object, out, depth + 1);
        return;
    }
    out << "?\n";
}

void printStmt(const ast::BaseStmt& stmt, std::ostringstream& out, int depth);

void printBlock(const ast::BlockStmt& block, std::ostringstream& out, int depth) {
    for (const auto& stmt : block.statements) printStmt(*stmt, out, depth);
}

void printStmt(const ast::BaseStmt& stmt, std::ostringstream& out, int depth) {
    indent(out, depth);
    if (const auto* letStmt = dynamic_cast<const ast::LetStmt*>(&stmt)) {
        out << "let " << letStmt->name;
        if (letStmt->annotation) out << ": " << *letStmt->annotation;
        out << '\n';
        if (letStmt->initializer) printExpr(*letStmt->initializer, out, depth + 1);
        return;
    }
    if (const auto* assign = dynamic_cast<const ast::AssignStmt*>(&stmt)) {
        out << "assign " << assign->name << '\n';
        printExpr(*assign->value, out, depth + 1);
        return;
    }
    if (const auto* exprStmt = dynamic_cast<const ast::ExprStmt*>(&stmt)) {
        printExpr(*exprStmt->expression, out, depth);
        return;
    }
    if (const auto* ret = dynamic_cast<const ast::ReturnStmt*>(&stmt)) {
        out << "return\n";
        if (ret->value) printExpr(*ret->value, out, depth + 1);
        return;
    }
    if (const auto* imp = dynamic_cast<const ast::ImportStmt*>(&stmt)) {
        out << "import \"" << imp->path << "\"\n";
        return;
    }
    if (const auto* ifStmt = dynamic_cast<const ast::IfStmt*>(&stmt)) {
        out << "if\n";
        printExpr(*ifStmt->condition, out, depth + 1);
        printBlock(*ifStmt->thenBranch, out, depth + 1);
        if (ifStmt->elseBranch) printBlock(*ifStmt->elseBranch, out, depth + 1);
        return;
    }
    if (const auto* block = dynamic_cast<const ast::BlockStmt*>(&stmt)) {
        out << "block\n";
        printBlock(*block, out, depth + 1);
        return;
    }
    if (const auto* tryStmt = dynamic_cast<const ast::TryStmt*>(&stmt)) {
        out << "try\n";
        printBlock(*tryStmt->tryBody, out, depth + 1);
        out << "catch\n";
        printBlock(*tryStmt->catchBody, out, depth + 1);
        return;
    }
    if (const auto* whileStmt = dynamic_cast<const ast::WhileStmt*>(&stmt)) {
        out << "while\n";
        printExpr(*whileStmt->condition, out, depth + 1);
        printBlock(*whileStmt->body, out, depth + 1);
        return;
    }
    if (const auto* doWhile = dynamic_cast<const ast::DoWhileStmt*>(&stmt)) {
        out << "do\n";
        printBlock(*doWhile->body, out, depth + 1);
        out << "while\n";
        printExpr(*doWhile->condition, out, depth + 1);
        return;
    }
    if (const auto* forStmt = dynamic_cast<const ast::ForStmt*>(&stmt)) {
        out << "for\n";
        if (forStmt->init) printStmt(*forStmt->init, out, depth + 1);
        else out << "nil\n";
        if (forStmt->condition) printExpr(*forStmt->condition, out, depth + 1);
        else out << "nil\n";
        if (forStmt->update) printStmt(*forStmt->update, out, depth + 1);
        else out << "nil\n";
        printBlock(*forStmt->body, out, depth + 1);
        return;
    }
    if (const auto* forIn = dynamic_cast<const ast::ForInStmt*>(&stmt)) {
        out << "forIn " << forIn->varName << '\n';
        printExpr(*forIn->iterable, out, depth + 1);
        printBlock(*forIn->body, out, depth + 1);
        return;
    }
    if (dynamic_cast<const ast::BreakStmt*>(&stmt)) {
        out << "break\n";
        return;
    }
    if (dynamic_cast<const ast::ContinueStmt*>(&stmt)) {
        out << "continue\n";
        return;
    }
    if (const auto* structDecl = dynamic_cast<const ast::StructDecl*>(&stmt)) {
        out << "struct " << structDecl->name << '\n';
        for (const auto& f : structDecl->fields) {
            out << "  field " << f.name;
            if (f.annotation) out << ": " << *f.annotation;
            out << '\n';
        }
        return;
    }
    if (const auto* enumDecl = dynamic_cast<const ast::EnumDecl*>(&stmt)) {
        out << "enum " << enumDecl->name << '\n';
        for (const auto& v : enumDecl->variants) out << "  variant " << v.name << '\n';
        return;
    }
    if (const auto* fieldAssign = dynamic_cast<const ast::FieldAssignStmt*>(&stmt)) {
        out << "fieldAssign\n";
        printExpr(*fieldAssign->object, out, depth + 1);
        out << "  field " << fieldAssign->field << '\n';
        printExpr(*fieldAssign->value, out, depth + 1);
        return;
    }
    if (const auto* arrayAssign = dynamic_cast<const ast::ArrayAssignStmt*>(&stmt)) {
        out << (arrayAssign->isDict ? "dictAssign\n" : "arrayAssign\n");
        printExpr(*arrayAssign->object, out, depth + 1);
        printExpr(*arrayAssign->index, out, depth + 1);
        printExpr(*arrayAssign->value, out, depth + 1);
        return;
    }
    out << "?\n";
}

}  // namespace
std::string printModule(const ast::Module& module) {
    std::ostringstream out;
    for (const ast::FunctionDecl& fn : module.functions) {
        out << "fn " << fn.name << '(';
        for (std::size_t i = 0; i < fn.parameters.size(); ++i) {
            if (i) out << ", ";
            out << fn.parameters[i].name;
        }
        out << ")\n";
        if (fn.body) printBlock(*fn.body, out, 1);
    }
    for (const auto& stmt : module.statements) printStmt(*stmt, out, 0);
    return out.str();
}
}  // namespace vyx
