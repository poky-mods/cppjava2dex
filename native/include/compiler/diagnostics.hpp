#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cj2d {

enum class Severity {
    Info,
    Warning,
    Error,
    Fatal,
};

std::string severityToString(Severity s);

struct Diagnostic {
    Severity severity = Severity::Error;
    std::string file;
    uint32_t line = 0;      // 1-based
    uint32_t column = 0;    // 1-based
    std::string code;       // e.g. UNDEFINED_SYMBOL, ARGUMENT_COUNT
    std::string message;
};

class DiagnosticEngine {
public:
    void add(Diagnostic d);
    void error(const std::string& file, uint32_t line, uint32_t column,
               const std::string& code, const std::string& message);
    void warning(const std::string& file, uint32_t line, uint32_t column,
                 const std::string& code, const std::string& message);
    void info(const std::string& file, uint32_t line, uint32_t column,
              const std::string& code, const std::string& message);

    const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }
    bool hasErrors() const;
    size_t errorCount() const;
    size_t warningCount() const;
    void clear();
    std::string toJson() const;
    std::string toString() const;

private:
    std::vector<Diagnostic> diagnostics_;
};

}  // namespace cj2d
