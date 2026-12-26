#include "compiler/diagnostics.hpp"

#include "compiler/source_manager.hpp"

#include <algorithm>
#include <cstdio>
#include <sstream>

namespace cj2d {

std::string severityToString(Severity s) {
    switch (s) {
        case Severity::Info: return "INFO";
        case Severity::Warning: return "WARNING";
        case Severity::Error: return "ERROR";
        case Severity::Fatal: return "FATAL";
    }
    return "ERROR";
}

Diagnostic Diagnostic::makeNote(const std::string& file, uint32_t line, uint32_t column,
                                const std::string& message) {
    Diagnostic d;
    d.severity = Severity::Info;
    d.file = file;
    d.line = line;
    d.column = column;
    d.code = "NOTE";
    d.message = message;
    return d;
}

namespace {

std::string jsonEscape(const std::string& s) {
    std::string out;
    out.reserve(s.size() + 8);
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", static_cast<unsigned>(c));
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

std::string prefixFor(Severity s) {
    switch (s) {
        case Severity::Info: return "note: ";
        case Severity::Warning: return "warning: ";
        case Severity::Error: return "error: ";
        case Severity::Fatal: return "fatal error: ";
    }
    return "error: ";
}

bool contains(const std::vector<std::string>& v, const std::string& s) {
    return std::find(v.begin(), v.end(), s) != v.end();
}

std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t");
    return s.substr(a, b - a + 1);
}

std::string detailValue(const std::vector<std::string>& details, const std::string& key) {
    for (const auto& d : details) {
        if (d.compare(0, key.size(), key) == 0) return trim(d.substr(key.size()));
    }
    return "";
}

// Mirrors AbstractDiagnosticFormatter.formatSourceLine: tabs are preserved so
// the caret lines up with the source, and UTF-8 continuation bytes do not add
// extra columns.
std::string caretLine(const std::string& line, uint32_t column) {
    size_t limit = column > 0 ? static_cast<size_t>(column - 1) : 0;
    std::string pad;
    for (size_t i = 0; i < line.size() && i < limit; ++i) {
        unsigned char c = static_cast<unsigned char>(line[i]);
        if (c == '\t') pad += '\t';
        else if ((c & 0xC0) != 0x80) pad += ' ';
    }
    return pad + "^";
}

std::string jsonForDiagnostic(const Diagnostic& d) {
    std::ostringstream os;
    os << "{\"severity\":\"" << severityToString(d.severity)
       << "\",\"file\":\"" << jsonEscape(d.file)
       << "\",\"line\":" << d.line
       << ",\"column\":" << d.column
       << ",\"code\":\"" << jsonEscape(d.code)
       << "\",\"message\":\"" << jsonEscape(d.message) << '"';
    if (!d.lint.empty()) os << ",\"lint\":\"" << jsonEscape(d.lint) << '"';
    if (!d.details.empty()) {
        os << ",\"details\":[";
        for (size_t j = 0; j < d.details.size(); ++j) {
            if (j) os << ',';
            os << '"' << jsonEscape(d.details[j]) << '"';
        }
        os << ']';
    }
    if (!d.notes.empty()) {
        os << ",\"notes\":[";
        for (size_t j = 0; j < d.notes.size(); ++j) {
            if (j) os << ',';
            os << jsonForDiagnostic(d.notes[j]);
        }
        os << ']';
    }
    os << '}';
    return os.str();
}

}  // namespace

bool DiagnosticEngine::setDiags(const std::string& spec) {
    if (spec == "verbose" || spec == "standard") {
        mode_ = DiagnosticMode::Verbose;
        return true;
    }
    if (spec == "compact") {
        mode_ = DiagnosticMode::Compact;
        return true;
    }
    if (spec == "legacy") {
        mode_ = DiagnosticMode::Legacy;
        return true;
    }
    return false;
}

void DiagnosticEngine::setLint(const std::string& spec) {
    lint_all_ = false;
    lint_enabled_.clear();
    lint_disabled_.clear();
    if (spec.empty() || spec == "all") {
        lint_all_ = true;
        return;
    }
    if (spec == "none") return;
    size_t start = 0;
    while (start <= spec.size()) {
        size_t comma = spec.find(',', start);
        std::string token = spec.substr(start, comma == std::string::npos
                                                  ? std::string::npos : comma - start);
        if (!token.empty()) {
            if (token[0] == '-') {
                lint_disabled_.push_back(token.substr(1));
            } else if (token == "all") {
                lint_all_ = true;
            } else {
                lint_enabled_.push_back(token);
            }
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
}

bool DiagnosticEngine::lintEnabled(const std::string& category) const {
    if (nowarn_) return false;
    if (contains(lint_disabled_, category)) return false;
    if (lint_all_ || contains(lint_enabled_, category)) return true;
    // javac enables these categories by default.
    return category == "deprecation" || category == "fallthrough";
}

void DiagnosticEngine::add(Diagnostic d) {
    bool is_error = d.severity == Severity::Error || d.severity == Severity::Fatal;
    if (is_error && errorCount() >= max_errors_) {
        ++suppressed_errors_;
        return;
    }
    if (d.severity == Severity::Warning && warningCount() >= max_warnings_) {
        ++suppressed_warnings_;
        return;
    }
    diagnostics_.push_back(std::move(d));
}

void DiagnosticEngine::error(const std::string& file, uint32_t line, uint32_t column,
                             const std::string& code, const std::string& message,
                             std::vector<std::string> details,
                             std::vector<Diagnostic> notes) {
    Diagnostic d;
    d.severity = Severity::Error;
    d.file = file;
    d.line = line;
    d.column = column;
    d.code = code;
    d.message = message;
    d.details = std::move(details);
    d.notes = std::move(notes);
    add(std::move(d));
}

void DiagnosticEngine::warning(const std::string& file, uint32_t line, uint32_t column,
                               const std::string& code, const std::string& message,
                               const std::string& lint, std::vector<std::string> details) {
    if (nowarn_) return;
    Diagnostic d;
    d.severity = Severity::Warning;
    d.file = file;
    d.line = line;
    d.column = column;
    d.code = code;
    d.message = message;
    d.lint = lint;
    d.details = std::move(details);
    add(std::move(d));
}

void DiagnosticEngine::lintWarning(const std::string& file, uint32_t line, uint32_t column,
                                   const std::string& code, const std::string& message,
                                   const std::string& lint, std::vector<std::string> details) {
    if (!lintEnabled(lint)) {
        // javac's default summary note for unchecked/rawtypes diagnostics.
        if (!nowarn_ && (lint == "unchecked" || lint == "rawtypes")) ++unchecked_notes_;
        return;
    }
    warning(file, line, column, code, message, lint, std::move(details));
}

void DiagnosticEngine::info(const std::string& file, uint32_t line, uint32_t column,
                            const std::string& code, const std::string& message,
                            std::vector<std::string> details) {
    Diagnostic d;
    d.severity = Severity::Info;
    d.file = file;
    d.line = line;
    d.column = column;
    d.code = code;
    d.message = message;
    d.details = std::move(details);
    add(std::move(d));
}

bool DiagnosticEngine::hasErrors() const {
    return std::any_of(diagnostics_.begin(), diagnostics_.end(), [](const Diagnostic& d) {
        return d.severity == Severity::Error || d.severity == Severity::Fatal;
    });
}

size_t DiagnosticEngine::errorCount() const {
    return static_cast<size_t>(std::count_if(diagnostics_.begin(), diagnostics_.end(),
        [](const Diagnostic& d) { return d.severity == Severity::Error || d.severity == Severity::Fatal; }));
}

size_t DiagnosticEngine::warningCount() const {
    return static_cast<size_t>(std::count_if(diagnostics_.begin(), diagnostics_.end(),
        [](const Diagnostic& d) { return d.severity == Severity::Warning; }));
}

void DiagnosticEngine::clear() {
    diagnostics_.clear();
    suppressed_errors_ = 0;
    suppressed_warnings_ = 0;
    unchecked_notes_ = 0;
}

std::string DiagnosticEngine::toJson() const {
    std::ostringstream os;
    os << "{\"diagnostics\":[";
    for (size_t i = 0; i < diagnostics_.size(); ++i) {
        if (i) os << ',';
        os << jsonForDiagnostic(diagnostics_[i]);
    }
    os << "],\"error_count\":" << errorCount()
       << ",\"warning_count\":" << warningCount() << "}";
    return os.str();
}

std::string DiagnosticEngine::formatDiagnostic(const Diagnostic& d, int depth) const {
    const bool has_pos = !d.file.empty() && d.line > 0;
    const size_t nl = d.message.find('\n');
    const std::string summary = nl == std::string::npos ? d.message : d.message.substr(0, nl);

    if (mode_ == DiagnosticMode::Legacy) {
        const std::string loc = d.file + ':' + std::to_string(d.line) + ':' +
                                std::to_string(d.column) + ": ";
        const std::string lint = d.lint.empty() ? "" : "[" + d.lint + "] ";
        std::string out = loc + severityToString(d.severity) + " [" + d.code + "] " +
                          lint + summary + '\n';
        if (nl != std::string::npos) {
            std::string rest = d.message.substr(nl + 1);
            size_t pos = 0;
            while (pos <= rest.size()) {
                size_t end = rest.find('\n', pos);
                out += "  " + rest.substr(pos, end == std::string::npos
                                                   ? std::string::npos : end - pos) + '\n';
                if (end == std::string::npos) break;
                pos = end + 1;
            }
        }
        for (const auto& detail : d.details) out += "  " + detail + '\n';
        if (depth < 4) {
            for (const auto& note : d.notes) out += formatDiagnostic(note, depth + 1);
        }
        return out;
    }

    const std::string loc = has_pos ? d.file + ':' + std::to_string(d.line) + ": " : "";
    const std::string lint = d.lint.empty() ? "" : "[" + d.lint + "] ";

    // javac BasicDiagnosticFormatter: "%f:%l:%_%p%L%m", with the source excerpt
    // inserted right after the first line of the message (AFTER_SUMMARY).
    std::string out = loc + prefixFor(d.severity) + lint + summary + '\n';
    if (show_source_ && has_pos && sources_) {
        std::string line;
        if (sources_->lineText(d.file, d.line, line)) {
            out += line + '\n';
            if (show_caret_ && d.column > 0) out += caretLine(line, d.column) + '\n';
        }
    }
    if (nl != std::string::npos) {
        std::string rest = d.message.substr(nl + 1);
        size_t pos = 0;
        while (pos <= rest.size()) {
            size_t end = rest.find('\n', pos);
            std::string l = rest.substr(pos, end == std::string::npos
                                                ? std::string::npos : end - pos);
            out += "  " + l + '\n';
            if (end == std::string::npos) break;
            pos = end + 1;
        }
    }
    for (const auto& detail : d.details) {
        out += "  " + detail + '\n';
    }
    if (depth < 4) {
        for (const auto& note : d.notes) {
            out += formatDiagnostic(note, depth + 1);
        }
    }
    return out;
}

std::string DiagnosticEngine::toString() const {
    std::ostringstream os;
    bool compressed = false;
    for (const auto& orig : diagnostics_) {
        Diagnostic d = orig;
        if (mode_ == DiagnosticMode::Compact) {
            const std::string required = detailValue(orig.details, "required:");
            const std::string found = detailValue(orig.details, "found:    ");
            const std::string reason = detailValue(orig.details, "reason: ");
            const bool type_mismatch = orig.code == "TYPE_MISMATCH" ||
                (orig.code == "ARGUMENT_COUNT" && reason.find("argument mismatch") != std::string::npos);
            if (type_mismatch && !required.empty() && !found.empty()) {
                d.message = "incompatible types: " + found + " cannot be converted to " + required;
                compressed = true;
            }
            std::vector<std::string> kept;
            for (const auto& detail : orig.details) {
                if (detail.compare(0, 8, "symbol: ") == 0 ||
                    detail.compare(0, 10, "location: ") == 0) {
                    kept.push_back(detail);
                } else {
                    compressed = true;
                }
            }
            d.details = std::move(kept);
            if (!orig.notes.empty()) {
                compressed = true;
                d.notes.clear();
            }
        }
        os << formatDiagnostic(d);
    }
    if (errorCount()) {
        os << errorCount() << (errorCount() == 1 ? " error\n" : " errors\n");
    }
    if (warningCount()) {
        os << warningCount() << (warningCount() == 1 ? " warning\n" : " warnings\n");
    }
    if (suppressed_errors_) {
        os << "Only showing the first " << errorCount() << " errors, of "
           << (errorCount() + suppressed_errors_)
           << " total; use -Xmaxerrs if you would like to see more.\n";
    }
    if (suppressed_warnings_) {
        os << "Only showing the first " << warningCount() << " warnings, of "
           << (warningCount() + suppressed_warnings_)
           << " total; use -Xmaxwarns if you would like to see more.\n";
    }
    if (unchecked_notes_) {
        os << "Note: Some input files use unchecked or unsafe operations.\n"
           << "Note: Recompile with -Xlint:unchecked for details.\n";
    }
    if (compressed) {
        os << "Note: Some messages have been simplified; recompile with "
              "-Xdiags:verbose to get full output\n";
    }
    return os.str();
}

}  // namespace cj2d
