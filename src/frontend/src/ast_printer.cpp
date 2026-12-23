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

void fmtIndent(std::ostringstream& out, int depth) {
    out << std::string(static_cast<std::size_t>(depth * 4), ' ');
}

int exprPrecedence(const ast::BaseExpr& expr) {
    if (dynamic_cast<const ast::ConditionalExpr*>(&expr)) return 0;
    if (const auto* binary = dynamic_cast<const ast::BinaryExpr*>(&expr)) {
        const std::string& op = binary->op;
        if (op == "||") return 1;
        if (op == "&&") return 2;
        if (op == "==" || op == "!=") return 3;
        if (op == "<" || op == "<=" || op == ">" || op == ">=") return 4;
        if (op == "+" || op == "-") return 5;
        return 6;
    }
    if (dynamic_cast<const ast::UnaryExpr*>(&expr)) return 7;
    if (dynamic_cast<const ast::CallExpr*>(&expr) ||
        dynamic_cast<const ast::FieldAccessExpr*>(&expr) ||
        dynamic_cast<const ast::ArrayIndexExpr*>(&expr))
        return 8;
    return 9;
}

std::string fmtDouble(double value) {
    char buffer[64];
    auto result = std::to_chars(buffer, buffer + sizeof(buffer), value,
                                std::chars_format::general);
    std::string text(buffer, result.ptr);
    if (result.ec == std::errc{} && text.find_first_of(".eEnN") == std::string::npos)
        text += ".0";
    return text;
}

std::string fmtStringLiteral(const std::string& value) {
    std::string out = "\"";
    for (char c : value) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out.push_back(c); break;
        }
    }
    out.push_back('"');
    return out;
}

void fmtExpr(std::ostringstream& out, const ast::BaseExpr& expr, int parentPrec, bool rightSide);

void fmtExprInner(std::ostringstream& out, const ast::BaseExpr& expr) {
    if (const auto* literal = dynamic_cast<const ast::LiteralExpr*>(&expr)) {
        if (std::holds_alternative<std::monostate>(literal->value)) out << "nil";
        else if (std::holds_alternative<bool>(literal->value)) out << (std::get<bool>(literal->value) ? "true" : "false");
        else if (std::holds_alternative<std::int64_t>(literal->value)) out << std::get<std::int64_t>(literal->value);
        else if (std::holds_alternative<double>(literal->value)) out << fmtDouble(std::get<double>(literal->value));
        else out << fmtStringLiteral(std::get<std::string>(literal->value));
        return;
    }
    if (const auto* ident = dynamic_cast<const ast::IdentifierExpr*>(&expr)) {
        out << ident->name;
        return;
    }
    if (const auto* unary = dynamic_cast<const ast::UnaryExpr*>(&expr)) {
        out << unary->op;
        fmtExpr(out, *unary->operand, 7, false);
        return;
    }
    if (const auto* condExpr = dynamic_cast<const ast::ConditionalExpr*>(&expr)) {
        fmtExpr(out, *condExpr->condition, 1, false);
        out << " ? ";
        fmtExpr(out, *condExpr->thenExpr, 0, false);
        out << " : ";
        fmtExpr(out, *condExpr->elseExpr, 0, true);
        return;
    }
    if (const auto* binary = dynamic_cast<const ast::BinaryExpr*>(&expr)) {
        const int prec = exprPrecedence(expr);
        fmtExpr(out, *binary->left, prec, false);
        out << ' ' << binary->op << ' ';
        fmtExpr(out, *binary->right, prec, true);
        return;
    }
    if (const auto* call = dynamic_cast<const ast::CallExpr*>(&expr)) {
        out << call->callee << '(';
        for (std::size_t i = 0; i < call->arguments.size(); ++i) {
            if (i) out << ", ";
            fmtExpr(out, *call->arguments[i], 0, false);
        }
        out << ')';
        return;
    }
    if (const auto* field = dynamic_cast<const ast::FieldAccessExpr*>(&expr)) {
        fmtExpr(out, *field->object, 8, false);
        out << '.' << field->field;
        return;
    }
    if (const auto* index = dynamic_cast<const ast::ArrayIndexExpr*>(&expr)) {
        fmtExpr(out, *index->object, 8, false);
        out << '[';
        fmtExpr(out, *index->index, 0, false);
        out << ']';
        return;
    }
    if (const auto* array = dynamic_cast<const ast::ArrayLiteralExpr*>(&expr)) {
        out << '[';
        for (std::size_t i = 0; i < array->elements.size(); ++i) {
            if (i) out << ", ";
            fmtExpr(out, *array->elements[i], 0, false);
        }
        out << ']';
        return;
    }
    out << "nil";
}

void fmtExpr(std::ostringstream& out, const ast::BaseExpr& expr, int parentPrec, bool rightSide) {
    const int prec = exprPrecedence(expr);
    const bool parens = prec < parentPrec || (rightSide && prec == parentPrec && prec < 7);
    if (parens) out << '(';
    fmtExprInner(out, expr);
    if (parens) out << ')';
}

void fmtBlock(std::ostringstream& out, const ast::BlockStmt& block, int depth);

void fmtStmt(std::ostringstream& out, const ast::BaseStmt& stmt, int depth) {
    fmtIndent(out, depth);
    if (const auto* letStmt = dynamic_cast<const ast::LetStmt*>(&stmt)) {
        out << "let " << letStmt->name;
        if (letStmt->annotation) out << ": " << *letStmt->annotation;
        if (letStmt->initializer) {
            out << " = ";
            fmtExpr(out, *letStmt->initializer, 0, false);
        }
        out << ";\n";
        return;
    }
    if (const auto* assign = dynamic_cast<const ast::AssignStmt*>(&stmt)) {
        out << assign->name << " = ";
        fmtExpr(out, *assign->value, 0, false);
        out << ";\n";
        return;
    }
    if (const auto* fieldAssign = dynamic_cast<const ast::FieldAssignStmt*>(&stmt)) {
        fmtExpr(out, *fieldAssign->object, 8, false);
        out << '.' << fieldAssign->field << " = ";
        fmtExpr(out, *fieldAssign->value, 0, false);
        out << ";\n";
        return;
    }
    if (const auto* arrayAssign = dynamic_cast<const ast::ArrayAssignStmt*>(&stmt)) {
        fmtExpr(out, *arrayAssign->object, 8, false);
        out << '[';
        fmtExpr(out, *arrayAssign->index, 0, false);
        out << "] = ";
        fmtExpr(out, *arrayAssign->value, 0, false);
        out << ";\n";
        return;
    }
    if (const auto* exprStmt = dynamic_cast<const ast::ExprStmt*>(&stmt)) {
        fmtExpr(out, *exprStmt->expression, 0, false);
        out << ";\n";
        return;
    }
    if (const auto* ret = dynamic_cast<const ast::ReturnStmt*>(&stmt)) {
        out << "return";
        if (ret->value) {
            out << ' ';
            fmtExpr(out, *ret->value, 0, false);
        }
        out << ";\n";
        return;
    }
    if (const auto* imp = dynamic_cast<const ast::ImportStmt*>(&stmt)) {
        out << "import " << fmtStringLiteral(imp->path) << ";\n";
        return;
    }
    if (const auto* ifStmt = dynamic_cast<const ast::IfStmt*>(&stmt)) {
        out << "if (";
        fmtExpr(out, *ifStmt->condition, 0, false);
        out << ") ";
        {
            std::ostringstream tmp;
            fmtBlock(tmp, *ifStmt->thenBranch, depth);
            std::string text = tmp.str();
            while (!text.empty() && text.back() == '\n') text.pop_back();
            out << text;
        }
        if (ifStmt->elseBranch) {
            out << " else ";
            fmtBlock(out, *ifStmt->elseBranch, depth);
        }
        return;
    }
    if (const auto* tryStmt = dynamic_cast<const ast::TryStmt*>(&stmt)) {
        out << "try ";
        {
            std::ostringstream tmp;
            fmtBlock(tmp, *tryStmt->tryBody, depth);
            std::string text = tmp.str();
            while (!text.empty() && text.back() == '\n') text.pop_back();
            out << text;
        }
        out << " catch ";
        fmtBlock(out, *tryStmt->catchBody, depth);
        return;
    }
    if (const auto* whileStmt = dynamic_cast<const ast::WhileStmt*>(&stmt)) {
        out << "while (";
        fmtExpr(out, *whileStmt->condition, 0, false);
        out << ") ";
        fmtBlock(out, *whileStmt->body, depth);
        return;
    }
    if (const auto* doWhile = dynamic_cast<const ast::DoWhileStmt*>(&stmt)) {
        out << "do ";
        {
            std::ostringstream tmp;
            fmtBlock(tmp, *doWhile->body, depth);
            std::string text = tmp.str();
            while (!text.empty() && text.back() == '\n') text.pop_back();
            out << text;
        }
        out << " while (";
        fmtExpr(out, *doWhile->condition, 0, false);
        out << ");\n";
        return;
    }
    if (const auto* forIn = dynamic_cast<const ast::ForInStmt*>(&stmt)) {
        out << "for " << forIn->varName << " in ";
        fmtExpr(out, *forIn->iterable, 0, false);
        out << ' ';
        fmtBlock(out, *forIn->body, depth);
        return;
    }
    if (const auto* forStmt = dynamic_cast<const ast::ForStmt*>(&stmt)) {
        out << "for (";
        auto partStmt = [&](const std::unique_ptr<ast::BaseStmt>& part) {
            if (!part) return;
            std::ostringstream tmp;
            fmtStmt(tmp, *part, 0);
            std::string text = tmp.str();
            while (!text.empty() &&
                   (text.back() == '\n' || text.back() == '\r' || text.back() == ' ' ||
                    text.back() == ';'))
                text.pop_back();
            out << text;
        };
        partStmt(forStmt->init);
        out << "; ";
        if (forStmt->condition) fmtExpr(out, *forStmt->condition, 0, false);
        out << "; ";
        partStmt(forStmt->update);
        out << ") ";
        fmtBlock(out, *forStmt->body, depth);
        return;
    }
    if (dynamic_cast<const ast::BreakStmt*>(&stmt)) {
        out << "break;\n";
        return;
    }
    if (dynamic_cast<const ast::ContinueStmt*>(&stmt)) {
        out << "continue;\n";
        return;
    }
    if (const auto* structDecl = dynamic_cast<const ast::StructDecl*>(&stmt)) {
        out << "struct " << structDecl->name << " {\n";
        for (const auto& field : structDecl->fields) {
            fmtIndent(out, depth + 1);
            out << field.name;
            if (field.annotation) out << ": " << *field.annotation;
            out << ",\n";
        }
        fmtIndent(out, depth);
        out << "};\n";
        return;
    }
    if (const auto* enumDecl = dynamic_cast<const ast::EnumDecl*>(&stmt)) {
        out << "enum " << enumDecl->name << " { ";
        for (std::size_t i = 0; i < enumDecl->variants.size(); ++i) {
            if (i) out << ", ";
            out << enumDecl->variants[i].name;
        }
        out << " };\n";
        return;
    }
    if (const auto* block = dynamic_cast<const ast::BlockStmt*>(&stmt)) {
        fmtBlock(out, *block, depth);
        return;
    }
    out << ";\n";
}

void fmtBlock(std::ostringstream& out, const ast::BlockStmt& block, int depth) {
    if (block.statements.empty()) {
        out << "{}\n";
        return;
    }
    out << "{\n";
    for (const auto& stmt : block.statements) fmtStmt(out, *stmt, depth + 1);
    fmtIndent(out, depth);
    out << "}\n";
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

std::string formatModule(const ast::Module& module) {
    std::ostringstream out;
    for (const ast::FunctionDecl& fn : module.functions) {
        out << "fn " << fn.name << '(';
        for (std::size_t i = 0; i < fn.parameters.size(); ++i) {
            if (i) out << ", ";
            out << fn.parameters[i].name;
            if (fn.parameters[i].annotation) out << ": " << *fn.parameters[i].annotation;
        }
        out << ')';
        if (!fn.returnAnnotation.empty()) out << ": " << fn.returnAnnotation;
        out << ' ';
        if (fn.body) fmtBlock(out, *fn.body, 0);
        else out << "{}\n";
        out << '\n';
    }
    for (const auto& stmt : module.statements) fmtStmt(out, *stmt, 0);
    return out.str();
}

}
