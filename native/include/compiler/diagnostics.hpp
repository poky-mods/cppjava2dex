#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace cj2d {

class SourceManager;

enum class Severity {
    Info,
    Warning,
    Error,
    Fatal,
};

// Mirrors javac -Xdiags: Verbose is the javac default (full detail lines),
// Compact simplifies overload/type messages (with javac's simplified-diags note),
// Legacy is the original one-line "file:line:column: ERROR [CODE] message" format.
enum class DiagnosticMode {
    Verbose,
    Compact,
    Legacy,
};

std::string severityToString(Severity s);

// Modeled on javac's JCDiagnostic: a summary message, optional source position,
// optional lint category, and indented detail lines (symbol/location/required/
// found/reason). Attached notes are rendered as separate `note:` diagnostics.
struct Diagnostic {
    Severity severity = Severity::Error;
    std::string file;
    uint32_t line = 0;      // 1-based; 0 means no source position
    uint32_t column = 0;    // 1-based
    std::string code;       // e.g. UNDEFINED_SYMBOL, ARGUMENT_COUNT
    std::string message;    // summary line; '\n' starts detail lines
    std::vector<std::string> details;
    std::string lint;       // e.g. deprecation, unchecked, rawtypes, fallthrough
    std::vector<Diagnostic> notes;

    static Diagnostic makeNote(const std::string& file, uint32_t line, uint32_t column,
                               const std::string& message);
};

class DiagnosticEngine {
public:
    // Supplies source text for the javac-style source excerpt and caret.
    void setSourceManager(const SourceManager* sources) { sources_ = sources; }
    void setMaxErrors(size_t n) { max_errors_ = n; }
    void setMaxWarnings(size_t n) { max_warnings_ = n; }
    void setShowSource(bool v) { show_source_ = v; }
    void setShowCaret(bool v) { show_caret_ = v; }
    void setNowarn(bool v) { nowarn_ = v; }
    void setDiagsMode(DiagnosticMode mode) { mode_ = mode; }
    // Parses javac -Xdiags: values ("verbose", "standard", "compact", "legacy").
    bool setDiags(const std::string& spec);

    // javac -Xlint syntax: "all", "none", "deprecation,rawtypes", "-unchecked".
    void setLint(const std::string& spec);
    bool lintEnabled(const std::string& category) const;

    void add(Diagnostic d);
    void error(const std::string& file, uint32_t line, uint32_t column,
               const std::string& code, const std::string& message,
               std::vector<std::string> details = {},
               std::vector<Diagnostic> notes = {});
    void warning(const std::string& file, uint32_t line, uint32_t column,
                 const std::string& code, const std::string& message,
                 const std::string& lint = "",
                 std::vector<std::string> details = {});
    // Emits a lint warning when enabled, otherwise records javac's default
    // "unchecked or unsafe operations" note.
    void lintWarning(const std::string& file, uint32_t line, uint32_t column,
                     const std::string& code, const std::string& message,
                     const std::string& lint,
                     std::vector<std::string> details = {});
    void info(const std::string& file, uint32_t line, uint32_t column,
              const std::string& code, const std::string& message,
              std::vector<std::string> details = {});

    const std::vector<Diagnostic>& diagnostics() const { return diagnostics_; }
    bool hasErrors() const;
    size_t errorCount() const;
    size_t warningCount() const;
    size_t suppressedErrorCount() const { return suppressed_errors_; }
    size_t suppressedWarningCount() const { return suppressed_warnings_; }
    void clear();
    std::string toJson() const;
    std::string toString() const;

private:
    std::string formatDiagnostic(const Diagnostic& d, int depth = 0) const;

    std::vector<Diagnostic> diagnostics_;
    const SourceManager* sources_ = nullptr;
    size_t max_errors_ = 100;
    size_t max_warnings_ = 100;
    size_t suppressed_errors_ = 0;
    size_t suppressed_warnings_ = 0;
    size_t unchecked_notes_ = 0;
    bool nowarn_ = false;
    bool show_source_ = true;
    bool show_caret_ = true;
    DiagnosticMode mode_ = DiagnosticMode::Verbose;
    bool lint_all_ = false;
    std::vector<std::string> lint_enabled_;
    std::vector<std::string> lint_disabled_;
};

}  // namespace cj2d
