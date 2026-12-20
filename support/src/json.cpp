#include "vyx/support/json.hpp"

#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>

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

bool parseString(Cursor& c, std::string& out) {
    if (c.end() || c.peek() != '"') return false;
    c.next(); /* consume opening quote */
    out.clear();
    while (!c.end()) {
        char ch = c.next();
        if (ch == '"') return true;
        if (ch == '\\') {
            if (c.end()) return false;
            char esc = c.next();
            switch (esc) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    /* \uXXXX - only support basic ASCII range */
                    if (c.i + 4 > c.s->size()) return false;
                    std::string hex;
                    for (int k = 0; k < 4; ++k) hex += c.next();
                    unsigned int code = 0;
                    for (char h : hex) {
                        code <<= 4;
                        if (h >= '0' && h <= '9') code += h - '0';
                        else if (h >= 'a' && h <= 'f') code += h - 'a' + 10;
                        else if (h >= 'A' && h <= 'F') code += h - 'A' + 10;
                        else return false;
                    }
                    if (code < 0x80) out += static_cast<char>(code);
                    else if (code < 0x800) {
                        out += static_cast<char>(0xC0 | (code >> 6));
                        out += static_cast<char>(0x80 | (code & 0x3F));
                    } else {
                        out += static_cast<char>(0xE0 | (code >> 12));
                        out += static_cast<char>(0x80 | ((code >> 6) & 0x3F));
                        out += static_cast<char>(0x80 | (code & 0x3F));
                    }
                    break;
                }
                default: return false;
            }
        } else {
            out += ch;
        }
    }
    return false; /* unterminated string */
}

bool parseNumber(Cursor& c, JsonValue& out) {
    std::size_t start = c.i;
    bool isDouble = false;
    if (!c.end() && c.peek() == '-') c.next();
    while (!c.end() && std::isdigit(static_cast<unsigned char>(c.peek()))) c.next();
    if (!c.end() && c.peek() == '.') { isDouble = true; c.next(); while (!c.end() && std::isdigit(static_cast<unsigned char>(c.peek()))) c.next(); }
    if (!c.end() && (c.peek() == 'e' || c.peek() == 'E')) { isDouble = true; c.next(); if (!c.end() && (c.peek() == '+' || c.peek() == '-')) c.next(); while (!c.end() && std::isdigit(static_cast<unsigned char>(c.peek()))) c.next(); }
    std::string num = c.s->substr(start, c.i - start);
    if (isDouble) {
        errno = 0;
        char* end = nullptr;
        double d = std::strtod(num.c_str(), &end);
        if (end != num.c_str() + num.size()) return false;
        out.type = JsonValue::Type::Double;
        out.doubleVal = d;
    } else {
        errno = 0;
        char* end = nullptr;
        long long n = std::strtoll(num.c_str(), &end, 10);
        if (end != num.c_str() + num.size()) return false;
        out.type = JsonValue::Type::Int;
        out.intVal = n;
    }
    return true;
}

bool parseLiteral(Cursor& c, JsonValue& out) {
    std::size_t start = c.i;
    while (!c.end() && std::isalpha(static_cast<unsigned char>(c.peek()))) c.next();
    std::string lit = c.s->substr(start, c.i - start);
    if (lit == "null") { out.type = JsonValue::Type::Null; return true; }
    if (lit == "true") { out.type = JsonValue::Type::Bool; out.boolVal = true; return true; }
    if (lit == "false") { out.type = JsonValue::Type::Bool; out.boolVal = false; return true; }
    return false;
}

bool parseValue(Cursor& c, JsonValue& out) {
    c.skipWs();
    if (c.end()) return false;
    char ch = c.peek();
    if (ch == '"') {
        std::string str;
        if (!parseString(c, str)) return false;
        out = JsonValue::string_(std::move(str));
        return true;
    }
    if (ch == '{') {
        c.next();
        std::map<std::string, JsonValue> obj;
        c.skipWs();
        if (!c.end() && c.peek() == '}') { c.next(); out = JsonValue::object_(std::move(obj)); return true; }
        while (!c.end()) {
            c.skipWs();
            if (c.peek() == '}') { c.next(); break; }
            std::string key;
            if (!parseString(c, key)) return false;
            c.skipWs();
            if (c.end() || c.peek() != ':') return false;
            c.next();
            JsonValue val;
            if (!parseValue(c, val)) return false;
            obj[std::move(key)] = std::move(val);
            c.skipWs();
            if (!c.end() && c.peek() == ',') c.next();
        }
        out = JsonValue::object_(std::move(obj));
        return true;
    }
    if (ch == '[') {
        c.next();
        std::vector<JsonValue> arr;
        c.skipWs();
        if (!c.end() && c.peek() == ']') { c.next(); out = JsonValue::array_(std::move(arr)); return true; }
        while (!c.end()) {
            c.skipWs();
            if (c.peek() == ']') { c.next(); break; }
            JsonValue val;
            if (!parseValue(c, val)) return false;
            arr.push_back(std::move(val));
            c.skipWs();
            if (!c.end() && c.peek() == ',') c.next();
        }
        out = JsonValue::array_(std::move(arr));
        return true;
    }
    if (ch == '-' || std::isdigit(static_cast<unsigned char>(ch))) {
        return parseNumber(c, out);
    }
    if (std::isalpha(static_cast<unsigned char>(ch))) {
        return parseLiteral(c, out);
    }
    return false;
}

std::string escapeJson(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 2);
    for (char ch : s) {
        switch (ch) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (static_cast<unsigned char>(ch) < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned char>(ch));
                    out += buf;
                } else {
                    out += ch;
                }
                break;
        }
    }
    return out;
}

std::string serializeValue(const JsonValue& v) {
    switch (v.type) {
        case JsonValue::Type::Null: return "null";
        case JsonValue::Type::Bool: return v.boolVal ? "true" : "false";
        case JsonValue::Type::Int: return std::to_string(v.intVal);
        case JsonValue::Type::Double: {
            char buf[64];
            std::snprintf(buf, sizeof(buf), "%.17g", v.doubleVal);
            return buf;
        }
        case JsonValue::Type::String: return "\"" + escapeJson(v.stringVal) + "\"";
        case JsonValue::Type::Array: {
            std::string out = "[";
            for (std::size_t i = 0; i < v.arrayVal.size(); ++i) {
                if (i) out += ",";
                out += serializeValue(v.arrayVal[i]);
            }
            out += "]";
            return out;
        }
        case JsonValue::Type::Object: {
            std::string out = "{";
            bool first = true;
            for (const auto& [k, val] : v.objectVal) {
                if (!first) out += ",";
                first = false;
                out += "\"" + escapeJson(k) + "\":" + serializeValue(val);
            }
            out += "}";
            return out;
        }
    }
    return "null";
}

}  // namespace

bool jsonParse(const std::string& text, JsonValue& out, std::string* error) {
    Cursor c;
    c.s = &text;
    if (!parseValue(c, out)) {
        if (error) *error = "failed to parse JSON";
        return false;
    }
    c.skipWs();
    if (!c.end()) {
        if (error) *error = "trailing content after JSON value";
        return false;
    }
    return true;
}

std::string jsonSerialize(const JsonValue& v) {
    return serializeValue(v);
}

}  // namespace vyx
