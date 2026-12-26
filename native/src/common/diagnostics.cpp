#include "compiler/diagnostics.hpp"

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

}  // namespace

void DiagnosticEngine::add(Diagnostic d) {
    diagnostics_.push_back(std::move(d));
}

void DiagnosticEngine::error(const std::string& file, uint32_t line, uint32_t column,
                             const std::string& code, const std::string& message) {
    add({Severity::Error, file, line, column, code, message});
}

void DiagnosticEngine::warning(const std::string& file, uint32_t line, uint32_t column,
                               const std::string& code, const std::string& message) {
    add({Severity::Warning, file, line, column, code, message});
}

void DiagnosticEngine::info(const std::string& file, uint32_t line, uint32_t column,
                            const std::string& code, const std::string& message) {
    add({Severity::Info, file, line, column, code, message});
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

void DiagnosticEngine::clear() { diagnostics_.clear(); }

std::string DiagnosticEngine::toJson() const {
    std::ostringstream os;
    os << "{\"diagnostics\":[";
    for (size_t i = 0; i < diagnostics_.size(); ++i) {
        const auto& d = diagnostics_[i];
        if (i) os << ',';
        os << "{\"severity\":\"" << severityToString(d.severity)
           << "\",\"file\":\"" << jsonEscape(d.file)
           << "\",\"line\":" << d.line
           << ",\"column\":" << d.column
           << ",\"code\":\"" << jsonEscape(d.code)
           << "\",\"message\":\"" << jsonEscape(d.message) << "\"}";
    }
    os << "],\"error_count\":" << errorCount()
       << ",\"warning_count\":" << warningCount() << "}";
    return os.str();
}

std::string DiagnosticEngine::toString() const {
    std::ostringstream os;
    for (const auto& d : diagnostics_) {
        os << d.file << ':' << d.line << ':' << d.column << ": "
           << severityToString(d.severity) << " [" << d.code << "] " << d.message << '\n';
    }
    return os.str();
}

}  // namespace cj2d
