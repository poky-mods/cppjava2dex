#pragma once

#include <string>

#include "compiler/ast.hpp"
#include "compiler/diagnostics.hpp"

namespace cj2d {
namespace frontend {

// Parses Java source text via tree-sitter-java, lowering the concrete syntax
// tree into our AstNode representation. Syntax errors are reported through diag.
// Returns false if the tree contains ERROR or MISSING nodes.
bool parseSource(const std::string& file_id, const std::string& text,
                 AstNode& out, DiagnosticEngine& diag);

// Extracts package and import declarations from the lowered AST.
void collectHeader(const AstNode& root, CompilationUnitAst& unit);

}  // namespace frontend
}  // namespace cj2d
