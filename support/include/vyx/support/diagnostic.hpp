#pragma once

#include "vyx/support/source.hpp"

#include <string>
#include <vector>

namespace vyx {

enum class Severity {
    Error,
    Warning
};

struct Diagnostic {
    Severity severity = Severity::Error;
    SourceLocation location;
    std::string message;
};

class DiagnosticEngine {
public:
    explicit DiagnosticEngine(const SourceBuffer* source);
    void error(SourceLocation location, std::string message);
    void warning(SourceLocation location, std::string message);
    bool hasErrors() const;
    const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }
    std::string render() const;

private:
    const SourceBuffer* source_;
    std::vector<Diagnostic> diagnostics_;
};

}
