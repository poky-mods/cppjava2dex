#pragma once

#include <string>
#include <vector>

#include "compiler/ast.hpp"
#include "compiler/diagnostics.hpp"
#include "compiler/options.hpp"
#include "compiler/source_manager.hpp"
#include "compiler/symbols.hpp"

namespace cj2d {

class Compiler {
public:
    explicit Compiler(DiagnosticEngine& diag);

    // Loads sources from options.sources (or manifest group), parses them with
    // tree-sitter-java and lowers them into typed AST compilation units.
    bool parse(const CompileOptions& options);

    // Builds the symbol table and runs semantic analysis / type checking.
    bool analyze(const CompileOptions& options);

    // Full pipeline entry point (parse -> analyze -> [codegen in M2]).
    bool compile(const CompileOptions& options);

    const std::vector<CompilationUnitAst>& units() const { return units_; }
    const SymbolTable& symbols() const { return symbols_; }
    SymbolTable& mutableSymbols() { return symbols_; }
    const SourceManager& sources() const { return sources_; }

    // Loads a manifest group into CompileOptions (JSON parsed by nlohmann/json).
    static bool loadManifestGroup(const std::string& manifest_path,
                                  const std::string& group_name,
                                  CompileOptions& options,
                                  DiagnosticEngine& diag);

private:
    DiagnosticEngine& diag_;
    SourceManager sources_;
    SymbolTable symbols_;
    std::vector<CompilationUnitAst> units_;
};

}  // namespace cj2d
