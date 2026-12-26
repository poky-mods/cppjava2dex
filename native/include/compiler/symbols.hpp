#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "compiler/ast.hpp"
#include "compiler/diagnostics.hpp"

namespace cj2d {

struct FieldInfo {
    std::string owner;
    std::string name;
    TypeRef type;
    uint32_t access_flags = 0;
    bool deprecated = false;
    const AstNode* decl = nullptr;
    bool is_static() const { return (access_flags & 0x0008) != 0; }
    bool is_final() const { return (access_flags & 0x0010) != 0; }
};

struct MethodInfo {
    std::string owner;
    std::string name;
    TypeRef return_type;
    std::vector<TypeRef> params;
    uint32_t access_flags = 0;
    bool deprecated = false;
    const AstNode* decl = nullptr;
    std::vector<std::string> type_params;
    bool is_static() const { return (access_flags & 0x0008) != 0; }
    bool is_final() const { return (access_flags & 0x0010) != 0; }
    bool is_abstract() const { return (access_flags & 0x0400) != 0; }
    bool is_private() const { return (access_flags & 0x0002) != 0; }
    bool is_public() const { return (access_flags & 0x0001) != 0; }
    bool is_constructor() const { return name == "<init>"; }
    std::string descriptor() const;
    std::string signature() const;
};

struct ClassInfo {
    std::string binary_name;        // e.g. "com.example.Outer$Inner"
    std::string simple_name;        // e.g. "Inner"
    std::string package;
    std::string super_name;         // canonical binary name, empty for java.lang.Object
    std::vector<std::string> interfaces;
    std::vector<std::string> nested_classes;
    std::vector<std::string> type_params;
    std::vector<std::string> permits;
    std::vector<std::string> annotations;
    uint32_t access_flags = 0;
    bool deprecated = false;
    const AstNode* decl = nullptr;
    std::string file;
    std::vector<FieldInfo> fields;
    std::vector<MethodInfo> methods;

    bool is_interface() const { return (access_flags & 0x0200) != 0; }
    bool is_enum() const { return (access_flags & 0x4000) != 0; }
    bool is_annotation() const { return (access_flags & 0x2000) != 0; }
    bool is_record() const { return (access_flags & 0x10000000u) != 0; }
    bool is_abstract() const { return (access_flags & 0x0400) != 0; }
    bool is_final() const { return (access_flags & 0x0010) != 0; }
};

struct LocalInfo {
    std::string name;
    TypeRef type;
    int scope_depth = 0;
};

// Central symbol index for source classes and external API classes.
class SymbolTable {
public:
    void loadCoreApi();
    void loadAndroidJar(const std::string& path, DiagnosticEngine& diag);

    void addClass(ClassInfo info);
    const ClassInfo* findClass(const std::string& binary_name) const;
    ClassInfo* mutableClass(const std::string& binary_name);
    bool hasExternalClass(const std::string& binary_name) const;
    void addExternalClass(const std::string& binary_name);
    void addGenericClass(const std::string& binary_name);
    bool isGenericClass(const std::string& binary_name) const;
    const std::unordered_map<std::string, ClassInfo>& classes() const { return classes_; }
    const std::unordered_set<std::string>& externalClasses() const { return external_classes_; }

    // Built-in external method/field signatures (augmented in M3 by class-file indexing).
    void addExternalMethod(const std::string& owner, MethodInfo m);
    void addExternalField(const std::string& owner, FieldInfo f);
    void addExternalMethod(const std::string& owner, const std::string& name,
                           TypeRef return_type, std::vector<TypeRef> params,
                           uint32_t flags = 0, bool deprecated = false);
    void addExternalField(const std::string& owner, const std::string& name,
                          TypeRef type, uint32_t flags = 0);
    std::vector<MethodInfo> externalMethods(const std::string& owner) const;
    std::vector<FieldInfo> externalFields(const std::string& owner) const;

    // Collect all methods visible on a class, walking superclass and interfaces.
    std::vector<MethodInfo> lookupMethods(const std::string& binary_name,
                                          const std::string& method_name) const;
    std::vector<FieldInfo> lookupFields(const std::string& binary_name,
                                        const std::string& field_name) const;
    bool isAssignable(const TypeRef& from, const TypeRef& to) const;
    bool isSubclassOf(const std::string& derived, const std::string& base) const;

    // Canonicalization of type names using package/import/enclosing context.
    std::string resolveTypeName(const std::string& raw, const std::string& package,
                                const std::vector<std::string>& imports,
                                bool has_wildcard_import,
                                const std::vector<std::string>& enclosing_classes) const;

private:
    std::unordered_map<std::string, ClassInfo> classes_;
    std::unordered_set<std::string> external_classes_;
    std::unordered_set<std::string> generic_classes_;
    std::unordered_map<std::string, std::vector<MethodInfo>> external_methods_;
    std::unordered_map<std::string, std::vector<FieldInfo>> external_fields_;
};

TypeRef makePrimitive(const std::string& name);
TypeRef makeClassType(const std::string& binary_name, int dims = 0,
                      const std::string& generic = "");
std::string descriptorOf(const TypeRef& t);
std::string shortyOf(const TypeRef& ret, const std::vector<TypeRef>& params);

}  // namespace cj2d
