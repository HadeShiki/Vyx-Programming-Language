#pragma once

#include "vyx/frontend/token.hpp"
#include "vyx/support/diagnostic.hpp"
#include "vyx/support/source.hpp"

#include <string>
#include <vector>

namespace vyx {

class Lexer {
public:
    Lexer(const SourceBuffer& source, DiagnosticEngine& diagnostics);

    std::vector<Token> scanAll();
    static std::string decodeString(std::string_view raw);

private:
    char peek() const;
    char peekNext() const;
    char advance();
    bool match(char expected);
    Token makeToken(TokenKind kind, int start) const;
    void skipWhitespaceAndComments();
    Token scanString(int start);
    Token scanNumber(int start);
    Token scanIdentifier(int start);

    const SourceBuffer& source_;
    DiagnosticEngine& diagnostics_;
    std::string_view text_;
    int position_ = 0;
};

}
