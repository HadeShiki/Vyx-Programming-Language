#include "vyx/frontend/token.hpp"

namespace vyx {

const char* tokenKindName(TokenKind kind) {
    switch (kind) {
    case TokenKind::End: return "end";
    case TokenKind::Identifier: return "identifier";
    case TokenKind::IntLiteral: return "int";
    case TokenKind::FloatLiteral: return "float";
    case TokenKind::StringLiteral: return "string";
    case TokenKind::Let: return "let";
    case TokenKind::Fn: return "fn";
    case TokenKind::Import: return "import";
    case TokenKind::Return: return "return";
    case TokenKind::If: return "if";
    case TokenKind::Else: return "else";
    case TokenKind::True: return "true";
    case TokenKind::False: return "false";
    case TokenKind::Nil: return "nil";
    case TokenKind::Struct: return "struct";
    case TokenKind::While: return "while";
    case TokenKind::For: return "for";
    case TokenKind::Break: return "break";
    case TokenKind::Continue: return "continue";
    case TokenKind::Do: return "do";
    case TokenKind::Enum: return "enum";
    case TokenKind::Try: return "try";
    case TokenKind::Catch: return "catch";
    case TokenKind::In: return "in";
    case TokenKind::LParen: return "(";
    case TokenKind::RParen: return ")";
    case TokenKind::LBrace: return "{";
    case TokenKind::RBrace: return "}";
    case TokenKind::Lbracket: return "[";
    case TokenKind::Rbracket: return "]";
    case TokenKind::Semi: return ";";
    case TokenKind::Comma: return ",";
    case TokenKind::Colon: return ":";
    case TokenKind::Question: return "?";
    case TokenKind::Equal: return "=";
    case TokenKind::EqualEqual: return "==";
    case TokenKind::BangEqual: return "!=";
    case TokenKind::Lt: return "<";
    case TokenKind::Gt: return ">";
    case TokenKind::LtEqual: return "<=";
    case TokenKind::GtEqual: return ">=";
    case TokenKind::PlusEqual: return "+=";
    case TokenKind::MinusEqual: return "-=";
    case TokenKind::StarEqual: return "*=";
    case TokenKind::SlashEqual: return "/=";
    case TokenKind::PercentEqual: return "%=";
    case TokenKind::Plus: return "+";
    case TokenKind::Minus: return "-";
    case TokenKind::Star: return "*";
    case TokenKind::Slash: return "/";
    case TokenKind::Percent: return "%";
    case TokenKind::Bang: return "!";
    case TokenKind::AndAnd: return "&&";
    case TokenKind::OrOr: return "||";
    case TokenKind::Dot: return ".";
    }
    return "?";
}

}
