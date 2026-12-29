#pragma once

#include "vyx/support/source.hpp"

#include <string_view>

namespace vyx {

enum class TokenKind {
    End,
    Identifier,
    IntLiteral,
    FloatLiteral,
    StringLiteral,
    Let,
    Const,
    Fn,
    Import,
    Return,
    If,
    Else,
    True,
    False,
    Nil,
    Struct,
    While,
    Extern,
    Lib,
    For,
    Break,
    Continue,
    Do,
    Enum,
    Try,
    Catch,
    In,
    Spawn,
    Yield,
    LParen,
    RParen,
    LBrace,
    RBrace,
    Lbracket,
    Rbracket,
    Semi,
    Comma,
    Colon,
    Question,
    Equal,
    EqualEqual,
    BangEqual,
    Lt,
    Gt,
    LtEqual,
    GtEqual,
    PlusEqual,
    MinusEqual,
    StarEqual,
    SlashEqual,
    PercentEqual,
    Plus,
    Minus,
    Star,
    Slash,
    Percent,
    Bang,
    AndAnd,
    OrOr,
    Dot
};

struct Token {
    TokenKind kind = TokenKind::End;
    std::string_view lexeme;
    SourceLocation location;
};

const char* tokenKindName(TokenKind kind);

}
