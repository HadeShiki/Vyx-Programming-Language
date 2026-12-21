#include "vyx/support/toml.hpp"

#include <cctype>

namespace vyx {

namespace {

struct Cursor {
    const std::string* s = nullptr;
    std::size_t i = 0;

    bool end() const { return i >= s->size(); }
    char peek() const { return end() ? '\0' : (*s)[i]; }
    char next() { return end() ? '\0' : (*s)[i++]; }
    void skipWs() {
        while (!end() && std::isspace(static_cast<unsigned char>(peek()))) next();
    }
};

std::string trim(const std::string& v) {
    std::size_t a = 0;
    while (a < v.size() && std::isspace(static_cast<unsigned char>(v[a]))) ++a;
    std::size_t b = v.size();
    while (b > a && std::isspace(static_cast<unsigned char>(v[b - 1]))) --b;
    return v.substr(a, b - a);
}

std::string unquote(const std::string& v) {
    std::string t = trim(v);
    if (t.size() >= 2 && t.front() == '"' && t.back() == '"') {
        std::string out;
        out.reserve(t.size() - 2);
        for (std::size_t i = 1; i < t.size() - 1; ++i) {
            char c = t[i];
            if (c == '\\' && i + 1 < t.size() - 1) {
                char n = t[++i];
                switch (n) {
                    case 'n': out += '\n'; break;
                    case 't': out += '\t'; break;
                    case 'r': out += '\r'; break;
                    case '"': out += '"'; break;
                    case '\\': out += '\\'; break;
                    default: out += n; break;
                }
            } else {
                out += c;
            }
        }
        return out;
    }
    return t;
}

bool parseValue(Cursor& c, TomlValue& out) {
    c.skipWs();
    if (c.end()) return false;

    char ch = c.peek();
    if (ch == '"') {
        c.next();
        std::string str;
        while (!c.end() && c.peek() != '"') {
            char ch2 = c.next();
            if (ch2 == '\\' && !c.end()) {
                char n = c.next();
                switch (n) {
                    case 'n': str += '\n'; break;
                    case 't': str += '\t'; break;
                    case 'r': str += '\r'; break;
                    case '"': str += '"'; break;
                    case '\\': str += '\\'; break;
                    default: str += n; break;
                }
            } else {
                str += ch2;
            }
        }
        if (!c.end()) c.next();
        out.type = TomlValue::Type::String;
        out.str = str;
        return true;
    }
    if (ch == '{') {
        c.next();
        c.skipWs();
        if (!c.end() && c.peek() == '}') { c.next(); return true; }
        while (!c.end()) {
            c.skipWs();
            if (c.peek() == '}') { c.next(); break; }
            std::string key;
            while (!c.end() && c.peek() != '=' && !std::isspace(static_cast<unsigned char>(c.peek()))) key += c.next();
            c.skipWs();
            if (c.end() || c.peek() != '=') return false;
            c.next();
            TomlValue val;
            if (!parseValue(c, val)) return false;
            out.table[key] = val;
            c.skipWs();
            if (!c.end() && c.peek() == ',') c.next();
        }
        out.type = TomlValue::Type::Table;
        return true;
    }
    /* Bare string */
    std::string lit;
    while (!c.end() && c.peek() != '=' && c.peek() != ',' && c.peek() != '\n' &&
           c.peek() != '\r' && c.peek() != ']' && c.peek() != '}' &&
           !std::isspace(static_cast<unsigned char>(c.peek()))) {
        lit += c.next();
    }
    if (!lit.empty()) {
        out.type = TomlValue::Type::String;
        out.str = unquote(lit);
        return true;
    }
    return false;
}

}  // namespace

TomlTable parseToml(const std::string& text) {
    TomlTable root;
    Cursor c;
    c.s = &text;

    std::string currentSection;

    while (!c.end()) {
        c.skipWs();
        if (c.end()) break;
        char ch = c.peek();

        if (ch == '#' || ch == '\n' || ch == '\r') {
            while (!c.end() && c.peek() != '\n') c.next();
            if (!c.end() && c.peek() == '\n') c.next();
            continue;
        }

        if (ch == '[') {
            c.next();
            std::string section;
            while (!c.end() && c.peek() != ']') section += c.next();
            if (!c.end()) c.next();
            currentSection = trim(section);
            continue;
        }

        std::string key;
        while (!c.end() && c.peek() != '=' && !std::isspace(static_cast<unsigned char>(c.peek()))) key += c.next();
        if (key.empty()) break;
        c.skipWs();
        if (c.end() || c.peek() != '=') break;
        c.next();

        TomlValue val;
        if (!parseValue(c, val)) break;

        if (!currentSection.empty()) {
            TomlValue& section = root[currentSection];
            section.type = TomlValue::Type::Table;
            section.table[key] = val;
        } else {
            root[key] = val;
        }

        c.skipWs();
        if (!c.end() && c.peek() == '\n') c.next();
    }

    return root;
}

}  // namespace vyx
