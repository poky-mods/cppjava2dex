#pragma once

#include <string>
#include <vector>

#include "compiler/ast.hpp"
#include "compiler/diagnostics.hpp"
#include "compiler/symbols.hpp"

namespace cj2d {

class TypeChecker {
public:
    TypeChecker(SymbolTable& symbols, DiagnosticEngine& diag);

    // Pass 1: discover all source classes, nested types, fields and methods.
    void collectDeclarations(const std::vector<CompilationUnitAst>& units);

    // Pass 2: check method bodies, overrides, expressions and statements.
    void checkUnits(const std::vector<CompilationUnitAst>& units);

private:
    struct Context {
        const CompilationUnitAst* unit = nullptr;
        std::string class_name;
        std::vector<std::string> enclosing_classes;
        std::vector<std::string> type_params;
        const MethodInfo* method = nullptr;
        std::vector<std::vector<LocalInfo>> scopes;

        const LocalInfo* findLocal(const std::string& name) const;
        void pushScope() { scopes.emplace_back(); }
        void popScope() { if (!scopes.empty()) scopes.pop_back(); }
        void addLocal(LocalInfo info);
    };

    SymbolTable& symbols_;
    DiagnosticEngine& diag_;

    TypeRef resolveType(const AstNode* node, const Context& ctx, bool report);
    std::string resolveClassName(const std::string& raw, const Context& ctx) const;
    void reportUndefinedType(const AstNode* node, const std::string& raw, const Context& ctx);

    void collectTypeDecl(const AstNode* decl, const Context& ctx, const std::string& file);
    void checkTypeDecl(const AstNode* decl, Context& ctx);
    void checkOverrides(const ClassInfo& ci, const AstNode* decl, const Context& ctx);
    void checkBlock(const AstNode* block, Context& ctx);
    void checkStatement(const AstNode* stmt, Context& ctx);
    TypeRef checkExpression(const AstNode* expr, Context& ctx);
    TypeRef inferObjectType(const AstNode* node, Context& ctx);
    bool isIncompatible(const TypeRef& from, const TypeRef& to, const Context& ctx) const;
    void emit(const AstNode* node, const std::string& code, const std::string& message,
              std::vector<std::string> details = {},
              std::vector<Diagnostic> notes = {}) const;
    static Diagnostic declNote(const AstNode* decl, const std::string& message);
    void warn(const AstNode* node, const std::string& code, const std::string& message,
              const std::string& lint = "", std::vector<std::string> details = {}) const;
    void lintWarn(const AstNode* node, const std::string& code, const std::string& message,
                  const std::string& lint, std::vector<std::string> details = {}) const;
    void checkUncheckedAssignment(const AstNode* node, const TypeRef& from,
                                  const TypeRef& to, const Context& ctx) const;
    void checkDeprecatedType(const AstNode* node, const std::string& resolved) const;
    static std::string formatTypes(const std::vector<TypeRef>& types);
    static bool hasDeprecatedAnnotation(const AstNode* mods);
    static bool hasTypeArguments(const AstNode* node);
    bool isTypeVariable(const std::string& name, const Context& ctx) const;
};

}  // namespace cj2d
