#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace cj2d {

// Generic typed AST node lowered from tree-sitter-java's concrete syntax tree.
// Named fields (e.g. "name", "type", "body", "arguments") are preserved so
// semantic passes can query the tree structurally rather than parsing text.
struct AstNode {
    std::string kind;
    std::string field;              // field name in parent, if any
    std::string text;               // exact source slice
    std::string file;
    uint32_t start_byte = 0;
    uint32_t end_byte = 0;
    uint32_t start_line = 0;        // 1-based
    uint32_t start_column = 0;      // 1-based
    bool has_error = false;
    bool named = false;             // tree-sitter named node
    std::vector<std::unique_ptr<AstNode>> children;

    const AstNode* fieldByName(const std::string& name) const;
    std::vector<const AstNode*> fieldsByName(const std::string& name) const;
    const AstNode* firstChild(const std::string& child_kind) const;
    std::vector<const AstNode*> childrenOfKind(const std::string& child_kind) const;
    std::vector<const AstNode*> namedChildren() const;
    const AstNode* descendant(const std::string& child_kind) const;
    bool isModifier(const std::string& token) const;
    bool hasModifier(const std::string& token) const;
};

// Resolved type reference used by semantic analysis and IR generation.
struct TypeRef {
    std::string name;               // canonical qualified binary name, e.g. "java.lang.String"
    std::string descriptor;         // DEX/JVM descriptor, e.g. "Ljava/lang/String;"
    std::string generic;            // source-level generic text, e.g. "List<String>"
    int dimensions = 0;             // array dimensions
    bool primitive = false;
    bool is_void = false;
    bool unresolved = false;

    bool operator==(const TypeRef& o) const {
        return name == o.name && dimensions == o.dimensions && primitive == o.primitive;
    }
    bool operator!=(const TypeRef& o) const { return !(*this == o); }
    std::string toString() const;
};

struct CompilationUnitAst {
    std::string file;
    std::string package;
    std::vector<std::string> imports;
    std::vector<std::string> static_imports;
    bool has_wildcard_import = false;
    std::unique_ptr<AstNode> root;
    std::vector<const AstNode*> type_decls;  // top-level declarations
};

}  // namespace cj2d
