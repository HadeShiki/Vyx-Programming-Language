#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace vyx {

struct SourceLocation {
    int line = 1;
    int column = 1;
    int offset = 0;
};

class SourceBuffer {
public:
    SourceBuffer(std::string name, std::string text);

    const std::string& name() const { return name_; }
    std::string_view text() const { return text_; }
    SourceLocation locationAt(int offset) const;
    std::string_view lineText(int line) const;
    bool empty() const { return text_.empty(); }

private:
    std::string name_;
    std::string text_;
    std::vector<int> lineStarts_;
};

}
