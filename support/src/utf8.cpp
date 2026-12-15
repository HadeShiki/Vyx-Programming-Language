#include "vyx/support/utf8.hpp"

#include <cstring>

namespace vyx {

std::string utf8Encode(char32_t codepoint) {
    std::string out;
    if (codepoint <= 0x7f) {
        out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7ff) {
        out.push_back(static_cast<char>(0xc0 | (codepoint >> 6)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else if (codepoint <= 0xffff) {
        out.push_back(static_cast<char>(0xe0 | (codepoint >> 12)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    } else {
        out.push_back(static_cast<char>(0xf0 | (codepoint >> 18)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 12) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | ((codepoint >> 6) & 0x3f)));
        out.push_back(static_cast<char>(0x80 | (codepoint & 0x3f)));
    }
    return out;
}

Utf8Char utf8Decode(std::string_view text, std::size_t pos) {
    Utf8Char result{0, 0};
    if (pos >= text.size()) return result;
    unsigned char first = static_cast<unsigned char>(text[pos]);
    int length = utf8SequenceLength(static_cast<char>(first));
    if (length == 0 || pos + length > text.size()) {
        result.codepoint = static_cast<char32_t>(first);
        result.byteLength = 1;
        return result;
    }
    char32_t codepoint = 0;
    switch (length) {
    case 1: codepoint = first; break;
    case 2: codepoint = (first & 0x1f) << 6 | (text[pos + 1] & 0x3f); break;
    case 3: codepoint = (first & 0x0f) << 12 | (text[pos + 1] & 0x3f) << 6 | (text[pos + 2] & 0x3f); break;
    case 4: codepoint = (first & 0x07) << 18 | (text[pos + 1] & 0x3f) << 12 | (text[pos + 2] & 0x3f) << 6 | (text[pos + 3] & 0x3f); break;
    }
    result.codepoint = codepoint;
    result.byteLength = length;
    return result;
}

bool isUtf8Continuation(char ch) {
    unsigned char c = static_cast<unsigned char>(ch);
    return (c & 0xc0) == 0x80;
}

int utf8SequenceLength(char first) {
    unsigned char c = static_cast<unsigned char>(first);
    if (c < 0x80) return 1;
    if ((c & 0xe0) == 0xc0) return 2;
    if ((c & 0xf0) == 0xe0) return 3;
    if ((c & 0xf8) == 0xf0) return 4;
    return 0;
}

}
