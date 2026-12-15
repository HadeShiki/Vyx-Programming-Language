#include "vyx/support/diagnostic.hpp"

#include <sstream>

namespace vyx {

DiagnosticEngine::DiagnosticEngine(const SourceBuffer* source) : source_(source) {}

void DiagnosticEngine::error(SourceLocation location, std::string message) {
    diagnostics_.push_back(Diagnostic{Severity::Error, location, std::move(message)});
}

void DiagnosticEngine::warning(SourceLocation location, std::string message) {
    diagnostics_.push_back(Diagnostic{Severity::Warning, location, std::move(message)});
}

bool DiagnosticEngine::hasErrors() const {
    for (const Diagnostic& item : diagnostics_) {
        if (item.severity == Severity::Error) return true;
    }
    return false;
}

std::string DiagnosticEngine::render() const {
    std::ostringstream out;
    for (const Diagnostic& item : diagnostics_) {
        out << (item.severity == Severity::Error ? "error" : "warning") << ": ";
        if (source_) out << source_->name() << ':' << item.location.line << ':' << item.location.column << ": ";
        out << item.message << '\n';
        if (source_) {
            std::string_view line = source_->lineText(item.location.line);
            out << line << '\n';
            for (int i = 1; i < item.location.column; ++i) out << ' ';
            out << "^\n";
        }
    }
    return out.str();
}

}
