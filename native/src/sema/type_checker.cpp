#include "type_checker.hpp"

#include "compiler/access_flags.hpp"

#include <algorithm>
#include <iostream>
#include <sstream>

namespace cj2d {
namespace {

const AstNode* findNamed(const AstNode* node, const std::string& kind) {
    if (!node) return nullptr;
    for (const auto& c : node->children) {
        if (c->named && c->kind == kind) return c.get();
    }
    return nullptr;
}

const AstNode* findDescendant(const AstNode* node, const std::string& kind) {
    if (!node) return nullptr;
    if (node->kind == kind) return node;
    for (const auto& c : node->children) {
        if (const AstNode* f = findDescendant(c.get(), kind)) return f;
    }
    return nullptr;
}

std::string typeText(const AstNode* node) {
    if (!node) return "";
    if (node->kind == "annotated_type") {
        for (const auto& c : node->children) {
            if (c->named && c->kind != "marker_annotation" && c->kind != "annotation") {
                return typeText(c.get());
            }
        }
    }
    if (node->kind == "array_type") {
        return typeText(node->fieldByName("element")) + "[]";
    }
    if (node->kind == "generic_type") {
        for (const auto& c : node->children) {
            if (c->named && c->kind != "type_arguments") return typeText(c.get());
        }
    }
    if (node->kind == "scoped_type_identifier") {
        std::string scope = typeText(node->fieldByName("scope"));
        std::string name = node->fieldByName("name")
                         ? node->fieldByName("name")->text : "";
        return scope.empty() ? name : scope + "." + name;
    }
    if (node->kind == "type_identifier" || node->kind == "identifier") return node->text;
    return node->text;
}

int arrayDims(const AstNode* node) {
    int dims = 0;
    if (!node) return 0;
    if (node->kind == "array_type") {
        dims += 1;
        if (const AstNode* d = node->fieldByName("dimensions")) {
            for (char c : d->text) if (c == '[') dims++;
        }
        return dims;
    }
    if (const AstNode* d = node->fieldByName("dimensions")) {
        for (char c : d->text) if (c == '[') dims++;
    }
    return dims;
}

std::string baseTypeName(const AstNode* node) {
    if (!node) return "";
    if (node->kind == "array_type") return baseTypeName(node->fieldByName("element"));
    return typeText(node);
}

bool isPrimitiveKeyword(const std::string& s) {
    return s == "boolean" || s == "byte" || s == "char" || s == "short" ||
           s == "int" || s == "long" || s == "float" || s == "double" || s == "void";
}

std::string stripGenerics(const std::string& name) {
    size_t lt = name.find('<');
    return lt == std::string::npos ? name : name.substr(0, lt);
}

const char* boxedName(const std::string& prim) {
    if (prim == "boolean") return "java.lang.Boolean";
    if (prim == "byte") return "java.lang.Byte";
    if (prim == "char") return "java.lang.Character";
    if (prim == "short") return "java.lang.Short";
    if (prim == "int") return "java.lang.Integer";
    if (prim == "long") return "java.lang.Long";
    if (prim == "float") return "java.lang.Float";
    if (prim == "double") return "java.lang.Double";
    return nullptr;
}

int primRank(const std::string& p) {
    if (p == "byte") return 1;
    if (p == "short" || p == "char") return 2;
    if (p == "int") return 3;
    if (p == "long") return 4;
    if (p == "float") return 5;
    if (p == "double") return 6;
    return 0;
}

bool isTypeDeclKind(const std::string& k) {
    return k == "class_declaration" || k == "interface_declaration" ||
           k == "enum_declaration" || k == "annotation_type_declaration" ||
           k == "record_declaration";
}

}  // namespace

const LocalInfo* TypeChecker::Context::findLocal(const std::string& name) const {
    for (auto it = scopes.rbegin(); it != scopes.rend(); ++it) {
        for (auto lit = it->rbegin(); lit != it->rend(); ++lit) {
            if (lit->name == name) return &(*lit);
        }
    }
    return nullptr;
}

void TypeChecker::Context::addLocal(LocalInfo info) {
    if (scopes.empty()) pushScope();
    scopes.back().push_back(std::move(info));
}

TypeChecker::TypeChecker(SymbolTable& symbols, DiagnosticEngine& diag)
    : symbols_(symbols), diag_(diag) {}

void TypeChecker::emit(const AstNode* node, const std::string& code,
                       const std::string& message,
                       std::vector<std::string> details,
                       std::vector<Diagnostic> notes) const {
    std::vector<Diagnostic> valid_notes;
    for (auto& n : notes) {
        if (!n.file.empty() && !n.message.empty()) valid_notes.push_back(std::move(n));
    }
    diag_.error(node ? node->file : "<unknown>",
                node ? node->start_line : 1,
                node ? node->start_column : 1, code, message,
                std::move(details), std::move(valid_notes));
}

Diagnostic TypeChecker::declNote(const AstNode* decl, const std::string& message) {
    if (!decl) return {};
    return Diagnostic::makeNote(decl->file, decl->start_line, decl->start_column, message);
}

void TypeChecker::warn(const AstNode* node, const std::string& code,
                       const std::string& message, const std::string& lint,
                       std::vector<std::string> details) const {
    const std::string file = node ? node->file : "<unknown>";
    const uint32_t line = node ? node->start_line : 1;
    const uint32_t col = node ? node->start_column : 1;
    if (lint.empty()) diag_.warning(file, line, col, code, message, "", std::move(details));
    else diag_.lintWarning(file, line, col, code, message, lint, std::move(details));
}

void TypeChecker::lintWarn(const AstNode* node, const std::string& code,
                           const std::string& message, const std::string& lint,
                           std::vector<std::string> details) const {
    diag_.lintWarning(node ? node->file : "<unknown>",
                      node ? node->start_line : 1,
                      node ? node->start_column : 1, code, message, lint, std::move(details));
}

std::string TypeChecker::formatTypes(const std::vector<TypeRef>& types) {
    std::string out;
    for (size_t i = 0; i < types.size(); ++i) {
        if (i) out += ", ";
        out += types[i].toString();
    }
    return out;
}

namespace {
// javac prints method/constructor declaration notes without spaces after commas.
std::string signatureTypes(const std::vector<TypeRef>& types) {
    std::string out;
    for (size_t i = 0; i < types.size(); ++i) {
        if (i) out += ',';
        out += types[i].toString();
    }
    return out;
}
}  // namespace

bool TypeChecker::hasDeprecatedAnnotation(const AstNode* mods) {
    if (!mods) return false;
    for (const auto& c : mods->children) {
        if (c->kind != "marker_annotation" && c->kind != "annotation") continue;
        const AstNode* name = c->fieldByName("name");
        std::string n = name ? name->text : "";
        size_t dot = n.rfind('.');
        if (dot != std::string::npos) n = n.substr(dot + 1);
        if (n == "Deprecated") return true;
    }
    return false;
}

bool TypeChecker::hasTypeArguments(const AstNode* node) {
    if (!node) return false;
    if (node->kind == "generic_type" || node->kind == "type_arguments") return true;
    for (const auto& c : node->children) {
        if (c->named && hasTypeArguments(c.get())) return true;
    }
    return false;
}

void TypeChecker::checkDeprecatedType(const AstNode* node, const std::string& resolved) const {
    const ClassInfo* ci = symbols_.findClass(resolved);
    if (!ci || !ci->deprecated) return;
    std::string where = ci->package.empty() ? "<default package>" : ci->package;
    warn(node, "DEPRECATION", ci->simple_name + " in " + where + " has been deprecated",
         "deprecation");
}

void TypeChecker::checkUncheckedAssignment(const AstNode* node, const TypeRef& from,
                                           const TypeRef& to, const Context& ctx) const {
    (void)ctx;
    if (!node || from.unresolved || to.unresolved || from.dimensions || to.dimensions) return;
    if (to.generic.empty() || !from.generic.empty()) return;
    if (!symbols_.isGenericClass(from.name)) return;
    lintWarn(node, "UNCHECKED", "unchecked conversion", "unchecked",
             {"required: " + to.toString(), "found:    " + from.name});
}

bool TypeChecker::isTypeVariable(const std::string& name, const Context& ctx) const {
    return std::find(ctx.type_params.begin(), ctx.type_params.end(), name) != ctx.type_params.end();
}

std::string TypeChecker::resolveClassName(const std::string& raw, const Context& ctx) const {
    std::string base = stripGenerics(raw);
    if (base.empty() || isPrimitiveKeyword(base)) return base;
    return symbols_.resolveTypeName(base, ctx.unit ? ctx.unit->package : "",
                                    ctx.unit ? ctx.unit->imports : std::vector<std::string>{},
                                    ctx.unit ? ctx.unit->has_wildcard_import : false,
                                    ctx.enclosing_classes);
}

void TypeChecker::reportUndefinedType(const AstNode* node, const std::string& raw,
                                      const Context& ctx) {
    std::string base = stripGenerics(raw);
    if (base.empty() || isPrimitiveKeyword(base) || base == "var" ||
        isTypeVariable(base, ctx)) return;
    if (symbols_.hasExternalClass(base) || symbols_.findClass(base)) return;
    emit(node, "UNDEFINED_SYMBOL", "cannot find symbol",
         {"symbol: class " + raw,
          "location: " + (ctx.class_name.empty() ? "<default package>"
                                                 : "class " + ctx.class_name)});
}

TypeRef TypeChecker::resolveType(const AstNode* node, const Context& ctx, bool report) {
    TypeRef result;
    if (!node) {
        result.unresolved = true;
        return result;
    }
    int dims = arrayDims(node);
    std::string raw = baseTypeName(node);
    if (raw.empty()) {
        result.unresolved = true;
        return result;
    }
    if (isPrimitiveKeyword(raw)) {
        result = makePrimitive(raw);
        result.dimensions = dims;
        result.descriptor = descriptorOf(result);
        return result;
    }
    std::string resolved = resolveClassName(raw, ctx);
    if (report && !symbols_.hasExternalClass(resolved) && !symbols_.findClass(resolved) &&
        !isTypeVariable(stripGenerics(raw), ctx) && stripGenerics(raw) != "var") {
        reportUndefinedType(node, raw, ctx);
        result.unresolved = true;
        result.name = resolved;
        result.dimensions = dims;
        return result;
    }
    const bool parameterized = hasTypeArguments(node);
    if (report && raw.find("java.util") != std::string::npos) {
        std::cerr << "RESOLVE DEBUG: raw=" << raw << " resolved=" << resolved
                  << " node=" << node->kind << " parameterized=" << parameterized
                  << " dims=" << dims << " generic=" << symbols_.isGenericClass(resolved)
                  << std::endl;
    }
    if (report) {
        checkDeprecatedType(node, resolved);
        if (!parameterized && dims == 0 &&
            !isTypeVariable(stripGenerics(raw), ctx) && symbols_.isGenericClass(resolved)) {
            lintWarn(node, "RAWTYPES", "found raw type: " + raw, "rawtypes",
                     {"missing type parameters for generic class " + resolved});
        }
    }
    std::string generic;
    if (parameterized) {
        if (const AstNode* ta = node->descendant("type_arguments")) {
            generic = ta->text;
            if (!generic.empty() && generic.front() == '<') generic.erase(generic.begin());
            if (!generic.empty() && generic.back() == '>') generic.pop_back();
        }
    }
    result = makeClassType(resolved, dims, generic);
    return result;
}

void TypeChecker::collectDeclarations(const std::vector<CompilationUnitAst>& units) {
    for (const auto& unit : units) {
        Context ctx;
        ctx.unit = &unit;
        for (const AstNode* decl : unit.type_decls) {
            collectTypeDecl(decl, ctx, unit.file);
        }
    }
    // Resolve superclass / interface names after all classes are registered.
    for (auto& entry : symbols_.classes()) {
        ClassInfo* ci = symbols_.mutableClass(entry.first);
        if (!ci) continue;
        Context ctx;
        ctx.unit = nullptr;
        if (ci->decl) {
            for (const auto& u : units) {
                if (u.file == ci->file) {
                    ctx.unit = &u;
                    break;
                }
            }
        }
        // Populate enclosing class prefixes so nested superclass/interface names
        // (e.g. Outer$Base referenced as Base) resolve correctly.
        ctx.enclosing_classes.clear();
        size_t dollar = ci->binary_name.find('$');
        while (dollar != std::string::npos) {
            ctx.enclosing_classes.push_back(ci->binary_name.substr(0, dollar));
            dollar = ci->binary_name.find('$', dollar + 1);
        }
        if (ci->decl) {
            if (const AstNode* sup = ci->decl->fieldByName("superclass")) {
                const AstNode* type_node = findDescendant(sup, "type_identifier");
                if (!type_node) type_node = findDescendant(sup, "scoped_type_identifier");
                if (!type_node) type_node = findDescendant(sup, "generic_type");
                std::string raw = typeText(type_node);
                std::string resolved = resolveClassName(raw, ctx);
                ci->super_name = (resolved == ci->binary_name) ? "" : resolved;
            }
        }
        if (ci->super_name.empty() && ci->binary_name != "java.lang.Object") {
            ci->super_name = "java.lang.Object";
        }
        for (auto& iface : ci->interfaces) {
            iface = resolveClassName(iface, ctx);
        }
    }
}

void TypeChecker::collectTypeDecl(const AstNode* decl, const Context& parent,
                                  const std::string& file) {
    if (!decl || !isTypeDeclKind(decl->kind)) return;
    const AstNode* name_node = decl->fieldByName("name");
    std::string simple = name_node ? name_node->text : "";
    if (simple.empty()) return;
    std::string pkg = parent.unit ? parent.unit->package : "";
    std::string binary = parent.class_name.empty()
        ? (pkg.empty() ? simple : pkg + "." + simple)
        : parent.class_name + "$" + simple;

    ClassInfo ci;
    ci.binary_name = binary;
    ci.simple_name = simple;
    ci.package = pkg;
    ci.decl = decl;
    ci.file = file;
    // DEX class_def_item only permits visibility/final/interface/abstract and
    // synthetic/annotation/enum flags; Java modifiers like static are ignored.
    constexpr uint32_t CLASS_DEX_FLAGS = 0x0001 | 0x0010 | 0x0200 | 0x0400 |
                                         0x1000 | 0x2000 | 0x4000;
    ci.access_flags = flags::fromModifiers(decl->firstChild("modifiers")) & CLASS_DEX_FLAGS;
    ci.deprecated = hasDeprecatedAnnotation(decl->firstChild("modifiers"));
    if (decl->kind == "interface_declaration") ci.access_flags |= 0x0200 | 0x0400;
    if (decl->kind == "annotation_type_declaration") ci.access_flags |= 0x0200 | 0x2000 | 0x0400;
    if (decl->kind == "enum_declaration") ci.access_flags |= 0x4000;
    if (decl->kind == "record_declaration") {
        ci.access_flags |= 0x0010;
        ci.record = true;
    }

    if (const AstNode* tp = decl->fieldByName("type_parameters")) {
        for (const auto& c : tp->children) {
            if (c->kind == "type_parameter") {
                const AstNode* tn = findDescendant(c.get(), "type_identifier");
                if (tn) ci.type_params.push_back(tn->text);
            }
        }
    }
    if (const AstNode* ifaces = decl->fieldByName("interfaces")) {
        if (const AstNode* list = findDescendant(ifaces, "type_list")) {
            for (const auto& c : list->children) {
                if (c->named) ci.interfaces.push_back(typeText(c.get()));
            }
        }
    }
    if (const AstNode* ext = decl->firstChild("extends_interfaces")) {
        if (const AstNode* list = findDescendant(ext, "type_list")) {
            for (const auto& c : list->children) {
                if (c->named) ci.interfaces.push_back(typeText(c.get()));
            }
        }
    }
    if (const AstNode* permits = decl->fieldByName("permits")) {
        if (const AstNode* list = findDescendant(permits, "type_list")) {
            for (const auto& c : list->children) {
                if (c->named) ci.permits.push_back(typeText(c.get()));
            }
        }
    }

    Context ctx = parent;
    ctx.class_name = binary;
    ctx.enclosing_classes.push_back(binary);
    ctx.type_params.insert(ctx.type_params.end(), ci.type_params.begin(), ci.type_params.end());

    const AstNode* body = decl->fieldByName("body");
    if (body) {
        for (const auto& member : body->namedChildren()) {
            const std::string& k = member->kind;
            if (k == "field_declaration" || k == "constant_declaration") {
                TypeRef ft = resolveType(member->fieldByName("type"), ctx, false);
                uint32_t fflags = flags::fromModifiers(member->firstChild("modifiers"));
                if (k == "constant_declaration") fflags |= 0x0008 | 0x0010;
                for (const AstNode* vd : member->fieldsByName("declarator")) {
                    FieldInfo fi;
                    fi.owner = binary;
                    fi.name = vd->fieldByName("name") ? vd->fieldByName("name")->text : "";
                    fi.type = ft;
                    fi.type.dimensions += arrayDims(vd);
                    fi.type.descriptor = descriptorOf(fi.type);
                    fi.access_flags = fflags;
                    fi.decl = vd;
                    fi.deprecated = hasDeprecatedAnnotation(member->firstChild("modifiers"));
                    if (!fi.name.empty()) ci.fields.push_back(fi);
                }
            } else if (k == "method_declaration") {
                MethodInfo mi;
                mi.owner = binary;
                mi.name = member->fieldByName("name") ? member->fieldByName("name")->text : "";
                mi.return_type = resolveType(member->fieldByName("type"), ctx, false);
                mi.return_type.dimensions += arrayDims(member->fieldByName("dimensions"));
                mi.return_type.descriptor = descriptorOf(mi.return_type);
                mi.access_flags = flags::fromModifiers(member->firstChild("modifiers"));
                if (ci.is_interface() && !(mi.access_flags & (0x0002 | 0x0008))) {
                    mi.access_flags |= 0x0401;  // public abstract
                }
                if (const AstNode* params = member->fieldByName("parameters")) {
                    for (const auto& p : params->children) {
                        if (p->kind == "formal_parameter" || p->kind == "spread_parameter") {
                            TypeRef pt = resolveType(p->fieldByName("type"), ctx, false);
                            const AstNode* vd = p->firstChild("variable_declarator");
                            pt.dimensions += arrayDims(vd ? vd->fieldByName("dimensions") : p.get());
                            if (p->kind == "spread_parameter") pt.dimensions += 1;
                            pt.descriptor = descriptorOf(pt);
                            mi.params.push_back(pt);
                        }
                    }
                }
                if (const AstNode* tp = member->fieldByName("type_parameters")) {
                    for (const auto& c : tp->children) {
                        if (c->kind == "type_parameter") {
                            const AstNode* tn = findDescendant(c.get(), "type_identifier");
                            if (tn) mi.type_params.push_back(tn->text);
                        }
                    }
                }
                mi.decl = member;
                mi.deprecated = hasDeprecatedAnnotation(member->firstChild("modifiers"));
                if (!mi.name.empty()) ci.methods.push_back(mi);
            } else if (k == "constructor_declaration") {
                MethodInfo mi;
                mi.owner = binary;
                mi.name = "<init>";
                mi.return_type = makePrimitive("void");
                mi.access_flags = flags::fromModifiers(member->firstChild("modifiers")) | 0x10000;
                if (const AstNode* params = member->fieldByName("parameters")) {
                    for (const auto& p : params->children) {
                        if (p->kind == "formal_parameter" || p->kind == "spread_parameter") {
                            TypeRef pt = resolveType(p->fieldByName("type"), ctx, false);
                            const AstNode* vd = p->firstChild("variable_declarator");
                            pt.dimensions += arrayDims(vd ? vd->fieldByName("dimensions") : p.get());
                            if (p->kind == "spread_parameter") pt.dimensions += 1;
                            pt.descriptor = descriptorOf(pt);
                            mi.params.push_back(pt);
                        }
                    }
                }
                mi.decl = member;
                mi.deprecated = hasDeprecatedAnnotation(member->firstChild("modifiers"));
                ci.methods.push_back(mi);
            } else if (k == "enum_constant") {
                FieldInfo fi;
                fi.owner = binary;
                fi.name = member->fieldByName("name") ? member->fieldByName("name")->text : "";
                fi.type = makeClassType(binary);
                fi.access_flags = 0x0001 | 0x0008 | 0x0010 | 0x4000;
                fi.decl = member;
                if (!fi.name.empty()) ci.fields.push_back(fi);
            } else if (k == "annotation_type_element_declaration") {
                MethodInfo mi;
                mi.owner = binary;
                mi.name = member->fieldByName("name") ? member->fieldByName("name")->text : "";
                mi.return_type = resolveType(member->fieldByName("type"), ctx, false);
                mi.access_flags = 0x0401;
                mi.decl = member;
                if (!mi.name.empty()) ci.methods.push_back(mi);
            } else if (k == "compact_constructor_declaration") {
                MethodInfo mi;
                mi.owner = binary;
                mi.name = "<init>";
                mi.return_type = makePrimitive("void");
                mi.access_flags = flags::fromModifiers(member->firstChild("modifiers")) | 0x10000;
                mi.decl = member;
                ci.methods.push_back(mi);
            }
        }
    }

    // Record components become fields, accessors and canonical constructor parameters.
    if (decl->kind == "record_declaration") {
        MethodInfo ctor;
        ctor.owner = binary;
        ctor.name = "<init>";
        ctor.return_type = makePrimitive("void");
        ctor.access_flags = flags::fromModifiers(decl->firstChild("modifiers")) | 0x10000;
        if (const AstNode* params = decl->fieldByName("parameters")) {
            const AstNode* list = params->kind == "formal_parameters" ? params : nullptr;
            if (!list) list = findDescendant(params, "formal_parameters");
            if (list) {
                for (const auto& p : list->namedChildren()) {
                    if (p->kind != "formal_parameter") continue;
                    TypeRef pt = resolveType(p->fieldByName("type"), ctx, false);
                    const AstNode* name_node = p->fieldByName("name");
                    const AstNode* vd = p->firstChild("variable_declarator");
                    if (!name_node && vd) name_node = vd->fieldByName("name");
                    std::string name = name_node ? name_node->text : "";
                    if (name.empty()) continue;
                    FieldInfo fi;
                    fi.owner = binary;
                    fi.name = name;
                    fi.type = pt;
                    fi.access_flags = 0x0001 | 0x0010;
                    ci.fields.push_back(fi);
                    ctor.params.push_back(pt);
                    MethodInfo acc;
                    acc.owner = binary;
                    acc.name = name;
                    acc.return_type = pt;
                    acc.access_flags = 0x0001;
                    ci.methods.push_back(acc);
                }
            }
        }
        ci.methods.push_back(ctor);
    }

    symbols_.addClass(ci);
    // Recurse into nested type declarations.
    if (body) {
        for (const auto& member : body->namedChildren()) {
            if (isTypeDeclKind(member->kind)) {
                collectTypeDecl(member, ctx, file);
            }
        }
    }
}

bool TypeChecker::isIncompatible(const TypeRef& from, const TypeRef& to,
                                 const Context& ctx) const {
    if (from.unresolved || to.unresolved) return false;
    if (isTypeVariable(from.name, ctx) || isTypeVariable(to.name, ctx)) return false;
    if (from.name == "<null>" && !to.primitive) return false;
    if (from == to) return false;
    if (from.dimensions != to.dimensions) {
        if (from.dimensions > 0 && !to.primitive &&
            (to.name == "java.lang.Object" || to.name == "java.lang.Cloneable" ||
             to.name == "java.io.Serializable")) return false;
        return false;  // conservative for generic array element types
    }
    if (from.primitive && to.primitive) {
        if (from.name == "boolean" || to.name == "boolean") return true;
        int a = primRank(from.name);
        int b = primRank(to.name);
        return !(a > 0 && b > 0 && a <= b);
    }
    if (from.primitive && !to.primitive) {
        const char* box = boxedName(from.name);
        return !(box != nullptr && to.name == box);
    }
    if (!from.primitive && to.primitive) {
        const char* unbox = boxedName(to.name);
        return !(unbox != nullptr && from.name == unbox);
    }
    if (to.name == "java.lang.Object" || to.name == "java.lang.CharSequence" ||
        to.name == "java.lang.Comparable" || to.name == "java.lang.Cloneable" ||
        to.name == "java.io.Serializable") return false;
    if (symbols_.isSubclassOf(from.name, to.name)) return false;
    // Conservative: only flag clearly unrelated final classes such as String.
    if (from.name == "java.lang.String" && to.name != "java.lang.String") return true;
    return false;
}

void TypeChecker::checkOverrides(const ClassInfo& ci, const AstNode* decl,
                                 const Context& ctx) {
    if (!decl) return;
    const AstNode* body = decl->fieldByName("body");
    if (!body) return;
    for (const auto& member : body->namedChildren()) {
        if (member->kind != "method_declaration") continue;
        std::string name = member->fieldByName("name") ? member->fieldByName("name")->text : "";
        if (name.empty() || name == "<init>") continue;
        const AstNode* params = member->fieldByName("parameters");
        size_t param_count = 0;
        if (params) {
            for (const auto& p : params->children) {
                if (p->kind == "formal_parameter" || p->kind == "spread_parameter") ++param_count;
            }
        }
        const ClassInfo* sup = ci.super_name.empty() ? nullptr : symbols_.findClass(ci.super_name);
        if (!sup) continue;
        for (const auto& sm : sup->methods) {
            if (sm.name != name || sm.is_static() || sm.is_private()) continue;
            if (sm.params.size() != param_count) continue;
            bool match = true;
            size_t idx = 0;
            if (params) {
                for (const auto& p : params->children) {
                    if (p->kind != "formal_parameter" && p->kind != "spread_parameter") continue;
                    if (idx >= sm.params.size()) { match = false; break; }
                    TypeRef pt = resolveType(p->fieldByName("type"), ctx, false);
                    if (pt.name != sm.params[idx].name) { match = false; break; }
                    ++idx;
                }
            }
            if (match && sm.is_final()) {
                std::vector<Diagnostic> notes;
                if (sm.decl) {
                    notes.push_back(declNote(sm.decl, "final method " + name + "() declared here"));
                }
                emit(member, "FINAL_OVERRIDE",
                     name + "() in " + ctx.class_name + " cannot override " +
                     name + "() in " + sup->binary_name,
                     {"overridden method is final"}, std::move(notes));
            }
        }
    }
}

void TypeChecker::checkUnits(const std::vector<CompilationUnitAst>& units) {
    for (const auto& unit : units) {
        Context ctx;
        ctx.unit = &unit;
        for (const AstNode* decl : unit.type_decls) {
            checkTypeDecl(decl, ctx);
        }
    }
}

void TypeChecker::checkTypeDecl(const AstNode* decl, Context& ctx) {
    if (!decl || !isTypeDeclKind(decl->kind)) return;
    const AstNode* name_node = decl->fieldByName("name");
    std::string simple = name_node ? name_node->text : "";
    std::string pkg = ctx.unit ? ctx.unit->package : "";
    std::string binary = ctx.class_name.empty()
        ? (pkg.empty() ? simple : pkg + "." + simple)
        : ctx.class_name + "$" + simple;
    const ClassInfo* ci = symbols_.findClass(binary);
    Context inner = ctx;
    inner.class_name = binary;
    inner.enclosing_classes.push_back(binary);
    if (ci) inner.type_params.insert(inner.type_params.end(), ci->type_params.begin(), ci->type_params.end());
    if (ci) checkOverrides(*ci, decl, inner);

    const AstNode* body = decl->fieldByName("body");
    if (!body) return;
    for (const auto& member : body->namedChildren()) {
        const std::string& k = member->kind;
        if (k == "method_declaration" || k == "constructor_declaration" ||
            k == "compact_constructor_declaration") {
            MethodInfo mi;
            mi.owner = binary;
            mi.name = k == "constructor_declaration" || k == "compact_constructor_declaration"
                    ? "<init>" : (member->fieldByName("name") ? member->fieldByName("name")->text : "");
            if (ci) {
                for (const auto& cand : ci->methods) {
                    if (cand.name == mi.name &&
                        (!member->fieldByName("parameters") ||
                         cand.params.size() == member->fieldByName("parameters")->namedChildren().size())) {
                        mi = cand;
                        break;
                    }
                }
            }
            inner.method = nullptr;
            std::vector<std::string> method_type_params;
            size_t param_count = member->fieldByName("parameters")
                ? member->fieldByName("parameters")->namedChildren().size() : 0;
            if (ci) {
                for (const auto& cand : ci->methods) {
                    if (cand.name == mi.name && cand.params.size() == param_count) {
                        inner.method = &cand;
                        method_type_params = cand.type_params;
                        break;
                    }
                }
            }
            if (const AstNode* tp = member->fieldByName("type_parameters")) {
                for (const auto& c : tp->children) {
                    if (c->kind == "type_parameter") {
                        if (const AstNode* tn = findDescendant(c.get(), "type_identifier")) {
                            method_type_params.push_back(tn->text);
                        }
                    }
                }
            }
            Context body_ctx = inner;
            body_ctx.type_params.insert(body_ctx.type_params.end(),
                                        method_type_params.begin(), method_type_params.end());
            body_ctx.pushScope();
            if (const AstNode* params = member->fieldByName("parameters")) {
                for (const auto& p : params->children) {
                    if (p->kind != "formal_parameter" && p->kind != "spread_parameter") continue;
                    TypeRef pt = resolveType(p->fieldByName("type"), body_ctx, true);
                    const AstNode* pname_node = p->fieldByName("name");
                    const AstNode* vd = p->firstChild("variable_declarator");
                    if (!pname_node && vd) pname_node = vd->fieldByName("name");
                    std::string pname = pname_node ? pname_node->text : "";
                    body_ctx.addLocal({pname, pt, 0});
                }
            }
            if (const AstNode* body_node = member->fieldByName("body")) {
                checkBlock(body_node, body_ctx);
            }
            body_ctx.popScope();
        } else if (k == "static_initializer" || k == "block") {
            inner.pushScope();
            checkBlock(member, inner);
            inner.popScope();
        } else if (isTypeDeclKind(k)) {
            checkTypeDecl(member, inner);
        } else if (k == "field_declaration" || k == "constant_declaration") {
            TypeRef ft = resolveType(member->fieldByName("type"), inner, true);
            for (const AstNode* vd : member->fieldsByName("declarator")) {
                if (const AstNode* init = vd->fieldByName("value")) {
                    TypeRef it = checkExpression(init, inner);
                    checkUncheckedAssignment(init, it, ft, inner);
                    if (isIncompatible(it, ft, inner)) {
                        emit(init, "TYPE_MISMATCH", "incompatible types",
                             {"required: " + ft.toString(),
                              "found:    " + it.toString()});
                    }
                }
            }
        }
    }
}

void TypeChecker::checkBlock(const AstNode* block, Context& ctx) {
    if (!block) return;
    ctx.pushScope();
    for (const auto& child : block->namedChildren()) {
        checkStatement(child, ctx);
    }
    ctx.popScope();
}

void TypeChecker::checkStatement(const AstNode* stmt, Context& ctx) {
    if (!stmt) return;
    const std::string& k = stmt->kind;
    if (k == "block") {
        checkBlock(stmt, ctx);
    } else if (k == "local_variable_declaration") {
        const AstNode* type_node = stmt->fieldByName("type");
        std::string raw = baseTypeName(type_node);
        bool is_var = raw == "var";
        for (const AstNode* vd : stmt->fieldsByName("declarator")) {
            TypeRef declared = is_var ? TypeRef{} : resolveType(type_node, ctx, true);
            declared.dimensions += arrayDims(vd);
            declared.descriptor = descriptorOf(declared);
            std::string name = vd->fieldByName("name") ? vd->fieldByName("name")->text : "";
            const AstNode* init = vd->fieldByName("value");
            TypeRef init_type = init ? checkExpression(init, ctx) : TypeRef{};
            if (is_var) {
                if (init) declared = init_type;
                else emit(vd, "VAR_WITHOUT_INITIALIZER",
                          "cannot infer type for local variable " + name,
                          {"(cannot use 'var' on variable without initializer)"});
            } else if (init) {
                checkUncheckedAssignment(init, init_type, declared, ctx);
                if (isIncompatible(init_type, declared, ctx)) {
                    emit(init, "TYPE_MISMATCH", "incompatible types",
                         {"required: " + declared.toString(),
                          "found:    " + init_type.toString()});
                }
            }
            ctx.addLocal({name, declared, static_cast<int>(ctx.scopes.size())});
        }
    } else if (k == "expression_statement") {
        for (const auto& c : stmt->namedChildren()) checkExpression(c, ctx);
    } else if (k == "return_statement") {
        const AstNode* val = nullptr;
        for (const AstNode* c : stmt->namedChildren()) { val = c; break; }
        if (val) {
            TypeRef vt = checkExpression(val, ctx);
            if (ctx.method && !ctx.method->return_type.is_void) {
                checkUncheckedAssignment(val, vt, ctx.method->return_type, ctx);
                if (isIncompatible(vt, ctx.method->return_type, ctx)) {
                    emit(val, "TYPE_MISMATCH", "incompatible types: unexpected return value",
                         {"required: " + ctx.method->return_type.toString(),
                          "found:    " + vt.toString()});
                }
            }
        }
    } else if (k == "if_statement" || k == "while_statement" || k == "do_statement") {
        for (const auto& c : stmt->namedChildren()) {
            if (c->kind == "block" || c->kind == "expression" || c->kind == "statement" ||
                c->kind == "parenthesized_expression") {
                checkStatement(c, ctx);
            }
        }
    } else if (k == "for_statement") {
        ctx.pushScope();
        for (const auto& c : stmt->namedChildren()) {
            if (c->kind == "local_variable_declaration" || c->kind == "expression_statement" ||
                c->kind == "update_expression" || c->kind == "block") {
                checkStatement(c, ctx);
            } else if (c->kind == "expression") {
                checkExpression(c, ctx);
            }
        }
        ctx.popScope();
    } else if (k == "enhanced_for_statement") {
        ctx.pushScope();
        TypeRef lt = resolveType(stmt->fieldByName("type"), ctx, true);
        std::string name = stmt->fieldByName("name") ? stmt->fieldByName("name")->text : "";
        ctx.addLocal({name, lt, static_cast<int>(ctx.scopes.size())});
        for (const auto& c : stmt->namedChildren()) {
            if (c->kind == "expression" || c->kind == "block") checkStatement(c, ctx);
        }
        ctx.popScope();
    } else if (k == "try_statement" || k == "try_with_resources_statement") {
        ctx.pushScope();
        for (const auto& c : stmt->namedChildren()) {
            if (c->kind == "resource_specification" || c->kind == "local_variable_declaration") {
                checkStatement(c, ctx);
            }
        }
        for (const auto& c : stmt->namedChildren()) {
            if (c->kind == "block" || c->kind == "catch_clause" || c->kind == "finally_clause") {
                checkStatement(c, ctx);
            }
        }
        ctx.popScope();
    } else if (k == "catch_clause" || k == "catch_formal_parameter") {
        ctx.pushScope();
        for (const auto& c : stmt->namedChildren()) {
            if (c->kind == "catch_formal_parameter") {
                const AstNode* type_node = c->fieldByName("type");
                TypeRef ct;
                if (type_node && type_node->kind == "catch_type") {
                    for (const auto& alt : type_node->namedChildren()) {
                        ct = resolveType(alt, ctx, true);
                    }
                } else {
                    ct = resolveType(type_node, ctx, true);
                }
                std::string name = c->fieldByName("name") ? c->fieldByName("name")->text : "";
                ctx.addLocal({name, ct, static_cast<int>(ctx.scopes.size())});
            } else if (c->kind == "block") {
                checkBlock(c, ctx);
            }
        }
        ctx.popScope();
    } else if (k == "finally_clause" || k == "synchronized_statement" ||
               k == "labeled_statement" || k == "switch_statement" ||
               k == "switch_expression" || k == "assert_statement") {
        ctx.pushScope();
        for (const auto& c : stmt->namedChildren()) {
            if (c->kind == "block" || c->kind == "statement" || c->kind == "expression" ||
                c->kind == "switch_block" || c->kind == "switch_rule") {
                checkStatement(c, ctx);
            } else if (c->kind == "expression") {
                checkExpression(c, ctx);
            }
        }
        ctx.popScope();
    } else if (k == "throw_statement") {
        for (const auto& c : stmt->namedChildren()) checkExpression(c, ctx);
    } else if (k == "switch_block" || k == "switch_rule") {
        ctx.pushScope();
        const auto groups = stmt->namedChildren();
        for (size_t i = 0; i < groups.size(); ++i) {
            const AstNode* g = groups[i];
            checkStatement(g, ctx);
            if (k == "switch_block" && g->kind == "switch_block_statement_group" &&
                i + 1 < groups.size()) {
                const auto stmts = g->namedChildren();
                if (!stmts.empty()) {
                    const std::string& last = stmts.back()->kind;
                    if (last != "break_statement" && last != "return_statement" &&
                        last != "throw_statement" && last != "continue_statement" &&
                        last != "yield_statement") {
                        warn(g, "FALLTHROUGH", "possible fall-through into case",
                             "fallthrough");
                    }
                }
            }
        }
        ctx.popScope();
    } else if (k == "switch_block_statement_group") {
        for (const auto& c : stmt->namedChildren()) checkStatement(c, ctx);
    } else if (k == "statement") {
        for (const auto& c : stmt->namedChildren()) checkStatement(c, ctx);
    } else if (k == "resource") {
        // A tree-sitter-java resource node declares its variable directly via
        // the 'type' and 'name' fields (or references an existing variable).
        const AstNode* value = stmt->fieldByName("value");
        TypeRef init = value ? checkExpression(value, ctx) : TypeRef{};
        const AstNode* name_node = stmt->fieldByName("name");
        const AstNode* type_node = stmt->fieldByName("type");
        if (name_node && type_node) {
            TypeRef rt = resolveType(type_node, ctx, true);
            if (value) {
                checkUncheckedAssignment(value, init, rt, ctx);
                if (isIncompatible(init, rt, ctx)) {
                    emit(value, "TYPE_MISMATCH", "incompatible types",
                         {"required: " + rt.toString(),
                          "found:    " + init.toString()});
                }
            }
            ctx.addLocal({name_node->text, rt, static_cast<int>(ctx.scopes.size())});
        } else if (name_node) {
            checkExpression(name_node, ctx);
        }
    } else if (k == "resource_specification" ||
               k == "switch_block_statement_group") {
        for (const auto& c : stmt->namedChildren()) checkStatement(c, ctx);
    } else if (k == "parenthesized_expression" || k == "expression") {
        checkExpression(stmt, ctx);
    } else if (k == "class_declaration" || k == "interface_declaration" ||
               k == "enum_declaration" || k == "record_declaration") {
        checkTypeDecl(stmt, ctx);
    }
}

TypeRef TypeChecker::inferObjectType(const AstNode* node, Context& ctx) {
    if (!node) return TypeRef{};
    if (node->kind == "identifier") {
        std::string name = node->text;
        if (const LocalInfo* loc = ctx.findLocal(name)) return loc->type;
        // Fields of the current class and all enclosing classes are in scope
        // for inner and anonymous classes.
        for (auto it = ctx.enclosing_classes.rbegin(); it != ctx.enclosing_classes.rend(); ++it) {
            if (const ClassInfo* ci = symbols_.findClass(*it)) {
                for (const auto& f : ci->fields) {
                    if (f.name == name) return f.type;
                }
            }
        }
        std::string resolved = resolveClassName(name, ctx);
        if (symbols_.hasExternalClass(resolved) || symbols_.findClass(resolved)) {
            return makeClassType(resolved);
        }
        emit(node, "UNDEFINED_SYMBOL", "cannot find symbol",
             {"symbol: variable " + name,
              "location: " + (ctx.class_name.empty() ? "<default package>"
                                                     : "class " + ctx.class_name)});
        TypeRef u;
        u.unresolved = true;
        return u;
    }
    if (node->kind == "this") return makeClassType(ctx.class_name);
    if (node->kind == "super") {
        const ClassInfo* ci = symbols_.findClass(ctx.class_name);
        return makeClassType(ci && !ci->super_name.empty() ? ci->super_name : "java.lang.Object");
    }
    return checkExpression(node, ctx);
}

TypeRef TypeChecker::checkExpression(const AstNode* expr, Context& ctx) {
    TypeRef unknown;
    unknown.unresolved = true;
    if (!expr) return unknown;
    const std::string& k = expr->kind;

    if (k == "decimal_integer_literal" || k == "hex_integer_literal" ||
        k == "binary_integer_literal" || k == "octal_integer_literal") {
        return makePrimitive(expr->text.find('L') != std::string::npos ||
                             expr->text.find('l') != std::string::npos ? "long" : "int");
    }
    if (k == "decimal_floating_point_literal" || k == "hex_floating_point_literal") {
        return makePrimitive(expr->text.find('F') != std::string::npos ||
                             expr->text.find('f') != std::string::npos ? "float" : "double");
    }
    if (k == "string_literal" || k == "text_block") return makeClassType("java.lang.String");
    if (k == "character_literal") return makePrimitive("char");
    if (expr->text == "true" || expr->text == "false") return makePrimitive("boolean");
    if (k == "null_literal") return makeClassType("<null>");
    if (k == "this") return makeClassType(ctx.class_name);
    if (k == "super") {
        const ClassInfo* ci = symbols_.findClass(ctx.class_name);
        return makeClassType(ci && !ci->super_name.empty() ? ci->super_name : "java.lang.Object");
    }
    if (k == "class_literal") return makeClassType("java.lang.Class");
    if (k == "parenthesized_expression") {
        for (const auto& c : expr->namedChildren()) return checkExpression(c, ctx);
        return unknown;
    }
    if (k == "identifier") return inferObjectType(expr, ctx);

    if (k == "field_access") {
        const AstNode* obj = expr->fieldByName("object");
        const AstNode* field = expr->fieldByName("field");
        std::string fname = field ? field->text : "";
        TypeRef owner_type = inferObjectType(obj, ctx);
        if (owner_type.unresolved) return unknown;
        auto fields = symbols_.lookupFields(owner_type.name, fname);
        if (!fields.empty()) {
            if (fields.front().deprecated) {
                warn(field ? field : expr, "DEPRECATION",
                     fname + " in " + owner_type.name + " has been deprecated",
                     "deprecation");
            }
            return fields.front().type;
        }
        // Enum constants and static fields on external classes: tolerant fallback.
        return unknown;
    }

    if (k == "method_invocation") {
        const AstNode* obj = expr->fieldByName("object");
        const AstNode* name_node = expr->fieldByName("name");
        std::string mname = name_node ? name_node->text : "";
        std::string owner = obj ? inferObjectType(obj, ctx).name : ctx.class_name;
        if (owner.empty()) owner = ctx.class_name;
        const AstNode* args = expr->fieldByName("arguments");
        std::vector<const AstNode*> arg_nodes;
        if (args) {
            for (const auto& c : args->namedChildren()) arg_nodes.push_back(c);
        }
        auto candidates = symbols_.lookupMethods(owner, mname);
        // Resolve argument expressions even when the callee is external.
        std::vector<TypeRef> arg_types;
        for (const AstNode* a : arg_nodes) arg_types.push_back(checkExpression(a, ctx));

        if (!candidates.empty()) {
            std::vector<MethodInfo> exact;
            for (const auto& c : candidates) {
                bool varargs = !c.params.empty() && c.params.back().dimensions > 0 &&
                               (c.access_flags & 0x0080) != 0;
                if (c.params.size() == arg_nodes.size() ||
                    (varargs && arg_nodes.size() + 1 >= c.params.size())) {
                    exact.push_back(c);
                }
            }
            if (exact.empty()) {
                const MethodInfo* best = &candidates.front();
                size_t best_diff = best->params.size() > arg_nodes.size()
                    ? best->params.size() - arg_nodes.size()
                    : arg_nodes.size() - best->params.size();
                for (const auto& c : candidates) {
                    size_t diff = c.params.size() > arg_nodes.size()
                        ? c.params.size() - arg_nodes.size()
                        : arg_nodes.size() - c.params.size();
                    if (diff < best_diff) { best = &c; best_diff = diff; }
                }
                std::vector<Diagnostic> notes;
                for (const auto& c : candidates) {
                    if (!c.decl) continue;
                    notes.push_back(declNote(c.decl,
                        "method " + mname + "(" + signatureTypes(c.params) + ") declared here"));
                    if (notes.size() >= 3) break;
                }
                emit(expr, "ARGUMENT_COUNT",
                     "method " + mname + " in " + owner + " cannot be applied to given types;",
                     {"required: " + formatTypes(best->params),
                      "found:    " + formatTypes(arg_types),
                      "reason: actual and formal argument lists differ in length"},
                     std::move(notes));
                return unknown;
            }
            // Pick the first compatible overload (primitive/string mismatches).
            MethodInfo chosen = exact.front();
            for (const auto& c : exact) {
                bool ok = true;
                for (size_t i = 0; i < arg_types.size() && i < c.params.size(); ++i) {
                    if (isIncompatible(arg_types[i], c.params[i], ctx)) { ok = false; break; }
                }
                if (ok) { chosen = c; break; }
            }
            if (chosen.deprecated) {
                warn(name_node ? name_node : expr, "DEPRECATION",
                     mname + "() in " + owner + " has been deprecated", "deprecation");
            }
            return chosen.return_type;
        }
        // For external APIs not in the built-in model, check argument expressions
        // but do not emit false overload errors.
        return unknown;
    }

    if (k == "object_creation_expression") {
        TypeRef t = resolveType(expr->fieldByName("type"), ctx, true);
        const AstNode* args = expr->fieldByName("arguments");
        std::vector<const AstNode*> arg_nodes;
        if (args) for (const auto& c : args->namedChildren()) arg_nodes.push_back(c);
        std::vector<TypeRef> arg_types;
        for (const AstNode* a : arg_nodes) arg_types.push_back(checkExpression(a, ctx));
        auto ctors = symbols_.lookupMethods(t.name, "<init>");
        if (!ctors.empty()) {
            const MethodInfo* best = &ctors.front();
            size_t best_diff = best->params.size() > arg_nodes.size()
                ? best->params.size() - arg_nodes.size()
                : arg_nodes.size() - best->params.size();
            bool any = false;
            for (const auto& c : ctors) {
                size_t diff = c.params.size() > arg_nodes.size()
                    ? c.params.size() - arg_nodes.size()
                    : arg_nodes.size() - c.params.size();
                if (diff < best_diff) { best = &c; best_diff = diff; }
                if (c.params.size() == arg_nodes.size()) {
                    any = true;
                    if (c.deprecated) {
                        warn(expr, "DEPRECATION",
                             t.name + " has been deprecated", "deprecation");
                    }
                }
            }
            if (!any) {
                std::string simple = t.name;
                size_t sep = simple.find_last_of(".$");
                if (sep != std::string::npos) simple = simple.substr(sep + 1);
                std::vector<Diagnostic> notes;
                if (best->decl) {
                    notes.push_back(declNote(best->decl,
                        "constructor " + simple + "(" + signatureTypes(best->params) +
                        ") declared here"));
                }
                emit(expr, "ARGUMENT_COUNT",
                     "constructor " + simple + " in " + t.name +
                     " cannot be applied to given types;",
                     {"required: " + formatTypes(best->params),
                      "found:    " + formatTypes(arg_types),
                      "reason: actual and formal argument lists differ in length"},
                     std::move(notes));
            }
        }
        if (const AstNode* cb = expr->firstChild("class_body")) {
            // Anonymous class body: check its statements with enclosing context.
            checkBlock(cb, ctx);
        }
        return t;
    }

    if (k == "array_creation_expression") {
        TypeRef elem = resolveType(expr->fieldByName("type"), ctx, true);
        elem.dimensions += 1;
        elem.descriptor = descriptorOf(elem);
        for (const auto& c : expr->namedChildren()) {
            if (c->kind == "expression" || c->kind == "array_initializer") {
                checkExpression(c, ctx);
            }
        }
        return elem;
    }
    if (k == "array_initializer") {
        for (const auto& c : expr->namedChildren()) checkExpression(c, ctx);
        return unknown;
    }
    if (k == "array_access") {
        TypeRef arr = checkExpression(expr->fieldByName("array"), ctx);
        if (const AstNode* idx = expr->fieldByName("index")) checkExpression(idx, ctx);
        TypeRef elem = arr;
        if (elem.dimensions > 0) elem.dimensions -= 1;
        else elem.unresolved = true;
        elem.descriptor = descriptorOf(elem);
        return elem;
    }
    if (k == "cast_expression") {
        checkExpression(expr->fieldByName("value"), ctx);
        return resolveType(expr->fieldByName("type"), ctx, true);
    }
    if (k == "instanceof_expression") {
        checkExpression(expr->fieldByName("left"), ctx);
        TypeRef matched = resolveType(expr->fieldByName("right"), ctx, true);
        if (const AstNode* binding = expr->fieldByName("name")) {
            ctx.addLocal({binding->text, matched, static_cast<int>(ctx.scopes.size())});
        }
        return makePrimitive("boolean");
    }
    if (k == "assignment_expression") {
        TypeRef lhs = checkExpression(expr->fieldByName("left"), ctx);
        TypeRef rhs = checkExpression(expr->fieldByName("right"), ctx);
        std::string op = expr->fieldByName("operator") ? expr->fieldByName("operator")->text : "";
        if (op == "=") {
            checkUncheckedAssignment(expr, rhs, lhs, ctx);
            if (isIncompatible(rhs, lhs, ctx)) {
                emit(expr, "TYPE_MISMATCH", "incompatible types",
                     {"required: " + lhs.toString(),
                      "found:    " + rhs.toString()});
            }
        }
        return lhs;
    }
    if (k == "binary_expression") {
        TypeRef l = checkExpression(expr->fieldByName("left"), ctx);
        TypeRef r = checkExpression(expr->fieldByName("right"), ctx);
        std::string op = expr->fieldByName("operator") ? expr->fieldByName("operator")->text : "";
        if (op == "+" && (l.name == "java.lang.String" || r.name == "java.lang.String")) {
            return makeClassType("java.lang.String");
        }
        if (op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=" ||
            op == "&&" || op == "||" || op == "instanceof") {
            return makePrimitive("boolean");
        }
        if (l.primitive && r.primitive) {
            if (l.name == "double" || r.name == "double") return makePrimitive("double");
            if (l.name == "float" || r.name == "float") return makePrimitive("float");
            if (l.name == "long" || r.name == "long") return makePrimitive("long");
            return makePrimitive("int");
        }
        return l.unresolved ? r : l;
    }
    if (k == "unary_expression") {
        TypeRef v = checkExpression(expr->fieldByName("operand"), ctx);
        if (expr->text.rfind("!", 0) == 0) return makePrimitive("boolean");
        return v;
    }
    if (k == "update_expression") {
        return checkExpression(expr->firstChild("expression"), ctx);
    }
    if (k == "ternary_expression") {
        checkExpression(expr->fieldByName("condition"), ctx);
        TypeRef a = checkExpression(expr->fieldByName("consequence"), ctx);
        TypeRef b = checkExpression(expr->fieldByName("alternative"), ctx);
        return a.unresolved ? b : a;
    }
    if (k == "lambda_expression") {
        ctx.pushScope();
        const AstNode* params = expr->fieldByName("parameters");
        if (params) {
            if (params->kind == "identifier") {
                ctx.addLocal({params->text, TypeRef{}, 0});
            } else {
                for (const auto& c : params->namedChildren()) {
                    std::string pname = c->kind == "identifier" ? c->text :
                        (c->fieldByName("name") ? c->fieldByName("name")->text : "");
                    if (pname.empty()) {
                        const AstNode* vd = c->firstChild("variable_declarator");
                        if (vd && vd->fieldByName("name")) pname = vd->fieldByName("name")->text;
                    }
                    if (!pname.empty()) ctx.addLocal({pname, TypeRef{}, 0});
                }
            }
        }
        if (const AstNode* body = expr->fieldByName("body")) {
            if (body->kind == "block") checkBlock(body, ctx);
            else checkExpression(body, ctx);
        }
        ctx.popScope();
        return unknown;  // target-typed by functional interface
    }
    if (k == "method_reference") {
        return unknown;
    }
    if (k == "switch_expression") {
        for (const auto& c : expr->namedChildren()) {
            if (c->kind == "expression" || c->kind == "switch_block") checkStatement(c, ctx);
        }
        return unknown;
    }
    // Generic fallback for any other expression node.
    for (const auto& c : expr->namedChildren()) checkExpression(c, ctx);
    return unknown;
}

}  // namespace cj2d
