#include "vyx/frontend/ast_printer.hpp"

#include <sstream>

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
    out << "?\n";
}

}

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

}
