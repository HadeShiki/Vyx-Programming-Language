#include "vyx/support/source.hpp"

#include <algorithm>

namespace vyx {

SourceBuffer::SourceBuffer(std::string name, std::string text)
    : name_(std::move(name)), text_(std::move(text)) {
    lineStarts_.push_back(0);
    for (int i = 0; i < static_cast<int>(text_.size()); ++i) {
        if (text_[static_cast<std::size_t>(i)] == '\n') {
            lineStarts_.push_back(i + 1);
        }
    }
}

SourceLocation SourceBuffer::locationAt(int offset) const {
    offset = std::clamp(offset, 0, static_cast<int>(text_.size()));
    int lineIndex = static_cast<int>(std::upper_bound(lineStarts_.begin(), lineStarts_.end(), offset) - lineStarts_.begin()) - 1;
    if (lineIndex < 0) lineIndex = 0;
    return SourceLocation{lineIndex + 1, offset - lineStarts_[static_cast<std::size_t>(lineIndex)] + 1, offset};
}

std::string_view SourceBuffer::lineText(int line) const {
    if (line < 1 || line > static_cast<int>(lineStarts_.size())) return {};
    int start = lineStarts_[static_cast<std::size_t>(line - 1)];
    int end = (line < static_cast<int>(lineStarts_.size()))
        ? lineStarts_[static_cast<std::size_t>(line)] - 1
        : static_cast<int>(text_.size());
    if (end > start && text_[static_cast<std::size_t>(end - 1)] == '\r') --end;
    return std::string_view(text_).substr(static_cast<std::size_t>(start), static_cast<std::size_t>(end - start));
}

}
