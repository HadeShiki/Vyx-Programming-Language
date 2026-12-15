#pragma once

#include <string>
#include <string_view>

namespace vyx {

struct Utf8Char {
    char32_t codepoint;
    int byteLength;
};

std::string utf8Encode(char32_t codepoint);
Utf8Char utf8Decode(std::string_view text, std::size_t pos);
bool isUtf8Continuation(char ch);
int utf8SequenceLength(char first);

}
