#include "vyx/frontend/lexer.hpp"

#include <cctype>
#include <unordered_map>

namespace vyx {

Lexer::Lexer(const SourceBuffer& source, DiagnosticEngine& diagnostics)
    : source_(source), diagnostics_(diagnostics), text_(source.text()) {}

char Lexer::peek() const {
    if (position_ >= static_cast<int>(text_.size())) return '\0';
    return text_[static_cast<std::size_t>(position_)];
}

char Lexer::peekNext() const {
    if (position_ + 1 >= static_cast<int>(text_.size())) return '\0';
    return text_[static_cast<std::size_t>(position_ + 1)];
}

char Lexer::advance() {
    char ch = peek();
    if (ch != '\0') ++position_;
    return ch;
}

bool Lexer::match(char expected) {
    if (peek() != expected) return false;
    advance();
    return true;
}

Token Lexer::makeToken(TokenKind kind, int start) const {
    return Token{kind, text_.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(position_ - start)), source_.locationAt(start)};
}

void Lexer::skipWhitespaceAndComments() {
    while (true) {
        char ch = peek();
        if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n') {
            advance();
        } else if (ch == '/' && peekNext() == '/') {
            while (peek() != '\n' && peek() != '\0') advance();
        } else if (ch == '/' && peekNext() == '*') {
            int start = position_;
            advance();
            advance();
            while (peek() != '\0' && !(peek() == '*' && peekNext() == '/')) advance();
            if (peek() == '\0') {
                diagnostics_.error(source_.locationAt(start), "unterminated block comment");
                return;
            }
            advance();
            advance();
        } else {
            return;
        }
    }
}

Token Lexer::scanString(int start) {
    advance();
    while (peek() != '"' && peek() != '\0') {
        if (peek() == '\\') advance();
        advance();
    }
    if (peek() == '\0') {
        diagnostics_.error(source_.locationAt(start), "unterminated string");
        return makeToken(TokenKind::StringLiteral, start);
    }
    advance();
    return makeToken(TokenKind::StringLiteral, start);
}

Token Lexer::scanNumber(int start) {
    while (std::isdigit(static_cast<unsigned char>(peek()))) advance();
    bool isFloat = false;
    if (peek() == '.' && std::isdigit(static_cast<unsigned char>(peekNext()))) {
        isFloat = true;
        advance();
        while (std::isdigit(static_cast<unsigned char>(peek()))) advance();
    }
    return makeToken(isFloat ? TokenKind::FloatLiteral : TokenKind::IntLiteral, start);
}

Token Lexer::scanIdentifier(int start) {
    while (std::isalnum(static_cast<unsigned char>(peek())) || peek() == '_') advance();
    std::string_view word = text_.substr(static_cast<std::size_t>(start), static_cast<std::size_t>(position_ - start));
    static const std::unordered_map<std::string_view, TokenKind> keywords = {
        {"let", TokenKind::Let},
        {"const", TokenKind::Const},
        {"fn", TokenKind::Fn},
        {"import", TokenKind::Import},
        {"return", TokenKind::Return},
        {"if", TokenKind::If},
        {"else", TokenKind::Else},
        {"true", TokenKind::True},
        {"false", TokenKind::False},
        {"nil", TokenKind::Nil},
        {"while", TokenKind::While},
        {"for", TokenKind::For},
        {"break", TokenKind::Break},
        {"continue", TokenKind::Continue},
        {"do", TokenKind::Do},
        {"enum", TokenKind::Enum},
        {"try", TokenKind::Try},
        {"catch", TokenKind::Catch},
        {"in", TokenKind::In},
        {"struct", TokenKind::Struct},
        {"extern", TokenKind::Extern},
        {"lib", TokenKind::Lib},
        {"spawn", TokenKind::Spawn},
        {"yield", TokenKind::Yield},
    };
    auto it = keywords.find(word);
    return makeToken(it == keywords.end() ? TokenKind::Identifier : it->second, start);
}

std::vector<Token> Lexer::scanAll() {
    std::vector<Token> tokens;
    while (true) {
        skipWhitespaceAndComments();
        int start = position_;
        char ch = peek();
        if (ch == '\0') {
            tokens.push_back(makeToken(TokenKind::End, start));
            break;
        }
        if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') {
            tokens.push_back(scanIdentifier(start));
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(ch))) {
            tokens.push_back(scanNumber(start));
            continue;
        }
        if (ch == '"') {
            tokens.push_back(scanString(start));
            continue;
        }
        advance();
        switch (ch) {
        case '(': tokens.push_back(makeToken(TokenKind::LParen, start)); break;
        case ')': tokens.push_back(makeToken(TokenKind::RParen, start)); break;
        case '{': tokens.push_back(makeToken(TokenKind::LBrace, start)); break;
        case '}': tokens.push_back(makeToken(TokenKind::RBrace, start)); break;
        case '[': tokens.push_back(makeToken(TokenKind::Lbracket, start)); break;
        case ']': tokens.push_back(makeToken(TokenKind::Rbracket, start)); break;
        case ';': tokens.push_back(makeToken(TokenKind::Semi, start)); break;
        case ',': tokens.push_back(makeToken(TokenKind::Comma, start)); break;
        case ':': tokens.push_back(makeToken(TokenKind::Colon, start)); break;
        case '?': tokens.push_back(makeToken(TokenKind::Question, start)); break;
        case '+': tokens.push_back(makeToken(match('=') ? TokenKind::PlusEqual : TokenKind::Plus, start)); break;
        case '-': tokens.push_back(makeToken(match('=') ? TokenKind::MinusEqual : TokenKind::Minus, start)); break;
        case '*': tokens.push_back(makeToken(match('=') ? TokenKind::StarEqual : TokenKind::Star, start)); break;
        case '%': tokens.push_back(makeToken(match('=') ? TokenKind::PercentEqual : TokenKind::Percent, start)); break;
        case '.': tokens.push_back(makeToken(TokenKind::Dot, start)); break;
        case '/': tokens.push_back(makeToken(match('=') ? TokenKind::SlashEqual : TokenKind::Slash, start)); break;
        case '=': tokens.push_back(makeToken(match('=') ? TokenKind::EqualEqual : TokenKind::Equal, start)); break;
        case '!': tokens.push_back(makeToken(match('=') ? TokenKind::BangEqual : TokenKind::Bang, start)); break;
        case '<': tokens.push_back(makeToken(match('=') ? TokenKind::LtEqual : TokenKind::Lt, start)); break;
        case '>': tokens.push_back(makeToken(match('=') ? TokenKind::GtEqual : TokenKind::Gt, start)); break;
        case '&':
            if (match('&')) tokens.push_back(makeToken(TokenKind::AndAnd, start));
            else diagnostics_.error(source_.locationAt(start), "unexpected character '&', did you mean '&&'?");
            break;
        case '|':
            if (match('|')) tokens.push_back(makeToken(TokenKind::OrOr, start));
            else diagnostics_.error(source_.locationAt(start), "unexpected character '|', did you mean '||'?");
            break;
        default:
            diagnostics_.error(source_.locationAt(start), std::string("unexpected character '") + ch + "'");
            break;
        }
    }
    return tokens;
}

std::string Lexer::decodeString(std::string_view raw) {
    std::string out;
    if (raw.size() >= 2 && raw.front() == '"' && raw.back() == '"') {
        raw = raw.substr(1, raw.size() - 2);
    }
    for (std::size_t i = 0; i < raw.size(); ++i) {
        char ch = raw[i];
        if (ch != '\\' || i + 1 >= raw.size()) {
            out.push_back(ch);
            continue;
        }
        char next = raw[++i];
        switch (next) {
        case 'n': out.push_back('\n'); break;
        case 't': out.push_back('\t'); break;
        case 'r': out.push_back('\r'); break;
        case '"': out.push_back('"'); break;
        case '\\': out.push_back('\\'); break;
        default: out.push_back(next); break;
        }
    }
    return out;
}

}
