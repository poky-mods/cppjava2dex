#include "compiler/symbols.hpp"

#include <algorithm>
#include <cstring>
#include <miniz.h>

namespace cj2d {

std::string MethodInfo::descriptor() const {
    std::string d = "(";
    for (const auto& p : params) d += descriptorOf(p);
    d += ")";
    d += descriptorOf(return_type);
    return d;
}

std::string MethodInfo::signature() const {
    std::string s = return_type.toString() + " " + name + "(";
    for (size_t i = 0; i < params.size(); ++i) {
        if (i) s += ", ";
        s += params[i].toString();
    }
    return s + ")";
}

TypeRef makePrimitive(const std::string& name) {
    TypeRef t;
    t.name = name;
    t.primitive = true;
    t.is_void = (name == "void");
    t.descriptor = descriptorOf(t);
    return t;
}

TypeRef makeClassType(const std::string& binary_name, int dims, const std::string& generic) {
    TypeRef t;
    t.name = binary_name;
    t.dimensions = dims;
    t.generic = generic;
    t.descriptor = descriptorOf(t);
    return t;
}

std::string descriptorOf(const TypeRef& t) {
    if (t.dimensions > 0) {
        std::string d;
        for (int i = 0; i < t.dimensions; ++i) d += '[';
        TypeRef elem = t;
        elem.dimensions = 0;
        return d + descriptorOf(elem);
    }
    if (t.primitive) {
        if (t.name == "void") return "V";
        if (t.name == "boolean") return "Z";
        if (t.name == "byte") return "B";
        if (t.name == "char") return "C";
        if (t.name == "short") return "S";
        if (t.name == "int") return "I";
        if (t.name == "long") return "J";
        if (t.name == "float") return "F";
        if (t.name == "double") return "D";
        return "Ljava/lang/Object;";
    }
    std::string binary = t.name;
    size_t lt = binary.find('<');
    if (lt != std::string::npos) binary.erase(lt);
    std::replace(binary.begin(), binary.end(), '.', '/');
    return "L" + binary + ";";
}

std::string shortyOf(const TypeRef& ret, const std::vector<TypeRef>& params) {
    auto ch = [](const TypeRef& t) -> char {
        if (t.dimensions > 0) return 'L';
        if (!t.primitive) return 'L';
        const std::string& n = t.name;
        if (n == "void") return 'V';
        if (n == "boolean") return 'Z';
        if (n == "byte") return 'B';
        if (n == "char") return 'C';
        if (n == "short") return 'S';
        if (n == "int") return 'I';
        if (n == "long") return 'J';
        if (n == "float") return 'F';
        if (n == "double") return 'D';
        return 'L';
    };
    std::string s(1, ch(ret));
    for (const auto& p : params) s += ch(p);
    return s;
}

void SymbolTable::addClass(ClassInfo info) { classes_[info.binary_name] = std::move(info); }

const ClassInfo* SymbolTable::findClass(const std::string& binary_name) const {
    auto it = classes_.find(binary_name);
    return it == classes_.end() ? nullptr : &it->second;
}

ClassInfo* SymbolTable::mutableClass(const std::string& binary_name) {
    auto it = classes_.find(binary_name);
    return it == classes_.end() ? nullptr : &it->second;
}

bool SymbolTable::hasExternalClass(const std::string& binary_name) const {
    return external_classes_.count(binary_name) != 0 || classes_.count(binary_name) != 0;
}

void SymbolTable::addExternalClass(const std::string& binary_name) {
    external_classes_.insert(binary_name);
}

void SymbolTable::addExternalMethod(const std::string& owner, MethodInfo m) {
    m.owner = owner;
    external_methods_[owner].push_back(std::move(m));
}

void SymbolTable::addExternalField(const std::string& owner, FieldInfo f) {
    f.owner = owner;
    external_fields_[owner].push_back(std::move(f));
}

void SymbolTable::addGenericClass(const std::string& binary_name) {
    generic_classes_.insert(binary_name);
}

bool SymbolTable::isGenericClass(const std::string& binary_name) const {
    if (generic_classes_.count(binary_name)) return true;
    const ClassInfo* ci = findClass(binary_name);
    return ci && !ci->type_params.empty();
}

void SymbolTable::addExternalMethod(const std::string& owner, const std::string& name,
                                    TypeRef return_type, std::vector<TypeRef> params,
                                    uint32_t flags, bool deprecated) {
    MethodInfo m;
    m.name = name;
    m.return_type = std::move(return_type);
    m.params = std::move(params);
    m.access_flags = flags;
    m.deprecated = deprecated;
    addExternalMethod(owner, std::move(m));
}

void SymbolTable::addExternalField(const std::string& owner, const std::string& name,
                                   TypeRef type, uint32_t flags) {
    FieldInfo f;
    f.name = name;
    f.type = std::move(type);
    f.access_flags = flags;
    addExternalField(owner, std::move(f));
}

std::vector<MethodInfo> SymbolTable::externalMethods(const std::string& owner) const {
    auto it = external_methods_.find(owner);
    return it == external_methods_.end() ? std::vector<MethodInfo>{} : it->second;
}

std::vector<FieldInfo> SymbolTable::externalFields(const std::string& owner) const {
    auto it = external_fields_.find(owner);
    return it == external_fields_.end() ? std::vector<FieldInfo>{} : it->second;
}

std::vector<MethodInfo> SymbolTable::lookupMethods(const std::string& binary_name,
                                                   const std::string& method_name) const {
    std::vector<MethodInfo> out;
    std::vector<std::string> visited;
    std::vector<std::string> queue{binary_name};
    while (!queue.empty()) {
        std::string cur = queue.back();
        queue.pop_back();
        if (std::find(visited.begin(), visited.end(), cur) != visited.end()) continue;
        visited.push_back(cur);
        if (const ClassInfo* ci = findClass(cur)) {
            for (const auto& m : ci->methods) {
                if (m.name == method_name) out.push_back(m);
            }
            if (!ci->super_name.empty()) queue.push_back(ci->super_name);
            for (const auto& iface : ci->interfaces) queue.push_back(iface);
        } else {
            for (const auto& m : externalMethods(cur)) {
                if (m.name == method_name) out.push_back(m);
            }
        }
    }
    return out;
}

std::vector<FieldInfo> SymbolTable::lookupFields(const std::string& binary_name,
                                                 const std::string& field_name) const {
    std::vector<FieldInfo> out;
    std::vector<std::string> visited;
    std::vector<std::string> queue{binary_name};
    while (!queue.empty()) {
        std::string cur = queue.back();
        queue.pop_back();
        if (std::find(visited.begin(), visited.end(), cur) != visited.end()) continue;
        visited.push_back(cur);
        if (const ClassInfo* ci = findClass(cur)) {
            for (const auto& f : ci->fields) {
                if (f.name == field_name) out.push_back(f);
            }
            if (!ci->super_name.empty()) queue.push_back(ci->super_name);
            for (const auto& iface : ci->interfaces) queue.push_back(iface);
        } else {
            for (const auto& f : externalFields(cur)) {
                if (f.name == field_name) out.push_back(f);
            }
        }
    }
    return out;
}

bool SymbolTable::isSubclassOf(const std::string& derived, const std::string& base) const {
    if (derived == base || base == "java.lang.Object") return true;
    std::vector<std::string> visited;
    std::vector<std::string> queue{derived};
    while (!queue.empty()) {
        std::string cur = queue.back();
        queue.pop_back();
        if (std::find(visited.begin(), visited.end(), cur) != visited.end()) continue;
        visited.push_back(cur);
        if (cur == base) return true;
        if (const ClassInfo* ci = findClass(cur)) {
            if (!ci->super_name.empty()) queue.push_back(ci->super_name);
            for (const auto& iface : ci->interfaces) queue.push_back(iface);
        }
    }
    return false;
}

namespace {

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

int primitiveRank(const std::string& p) {
    if (p == "byte") return 1;
    if (p == "short" || p == "char") return 2;
    if (p == "int") return 3;
    if (p == "long") return 4;
    if (p == "float") return 5;
    if (p == "double") return 6;
    return 0;
}

}  // namespace

bool SymbolTable::isAssignable(const TypeRef& from, const TypeRef& to) const {
    if (from.unresolved || to.unresolved) return true;
    if (from == to) return true;
    if (from.name == "<null>" && !to.primitive) return true;
    if (from.dimensions != to.dimensions) {
        // Array to Object / Cloneable / Serializable
        if (from.dimensions > 0 && to.dimensions == 0 && !to.primitive &&
            (to.name == "java.lang.Object" || to.name == "java.lang.Cloneable" ||
             to.name == "java.io.Serializable")) {
            return true;
        }
        return false;
    }
    if (from.primitive && to.primitive) {
        int a = primitiveRank(from.name);
        int b = primitiveRank(to.name);
        return a > 0 && b > 0 && a <= b;
    }
    if (from.primitive != to.primitive) {
        // Boxing / unboxing
        if (from.primitive) {
            const char* box = boxedName(from.name);
            return box != nullptr && isAssignable(makeClassType(box), to);
        }
        const char* unbox = boxedName(to.name);
        return unbox != nullptr && isAssignable(from, makePrimitive(unbox));
    }
    if (to.name == "java.lang.Object") return true;
    if (from.dimensions > 0) return false;  // different array element types
    return isSubclassOf(from.name, to.name);
}

void SymbolTable::loadAndroidJar(const std::string& path, DiagnosticEngine& diag) {
    if (path.empty()) return;
    mz_zip_archive zip;
    std::memset(&zip, 0, sizeof(zip));
    if (!mz_zip_reader_init_file(&zip, path.c_str(), 0)) {
        diag.warning(path, 1, 1, "CLASSPATH", "could not open android.jar for API indexing");
        return;
    }
    mz_uint count = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < count; ++i) {
        char name[1024];
        mz_uint len = mz_zip_reader_get_filename(&zip, i, name, sizeof(name));
        if (len == 0 || len >= sizeof(name)) continue;
        std::string entry(name, len);
        if (entry.rfind("META-INF/", 0) == 0) continue;
        if (entry.size() <= 6 || entry.compare(entry.size() - 6, 6, ".class") != 0) continue;
        std::string cls = entry.substr(0, entry.size() - 6);
        if (cls == "module-info" || cls == "package-info") continue;
        std::replace(cls.begin(), cls.end(), '/', '.');
        addExternalClass(cls);
    }
    mz_zip_reader_end(&zip);
}

void SymbolTable::loadCoreApi() {
    const auto prim = [](const char* n) { return makePrimitive(n); };
    const auto cls = [](const char* n) { return makeClassType(n); };
    const auto arr = [](const char* n) { return makeClassType(n, 1); };
    const auto m = [](const char* owner, const char* name, TypeRef ret,
                      std::vector<TypeRef> params, uint32_t flags = 0x0001) {
        MethodInfo mi;
        mi.owner = owner;
        mi.name = name;
        mi.return_type = std::move(ret);
        mi.params = std::move(params);
        mi.access_flags = flags;
        return mi;
    };
    const auto f = [](const char* owner, const char* name, TypeRef type,
                      uint32_t flags = 0x0001 | 0x0010 | 0x0008) {
        FieldInfo fi;
        fi.owner = owner;
        fi.name = name;
        fi.type = std::move(type);
        fi.access_flags = flags;
        return fi;
    };
    constexpr uint32_t STATIC = 0x0008;

    const std::vector<const char*> core_names = {
        "java.lang.Object", "java.lang.String", "java.lang.StringBuilder",
        "java.lang.StringBuffer", "java.lang.Math", "java.lang.System",
        "java.lang.Integer", "java.lang.Long", "java.lang.Double", "java.lang.Float",
        "java.lang.Boolean", "java.lang.Character", "java.lang.Short", "java.lang.Byte",
        "java.lang.Number", "java.lang.Comparable", "java.lang.CharSequence",
        "java.lang.Iterable", "java.lang.Runnable", "java.lang.Thread",
        "java.lang.Throwable", "java.lang.Exception", "java.lang.RuntimeException",
        "java.lang.Error", "java.lang.IllegalArgumentException",
        "java.lang.IllegalStateException", "java.lang.NullPointerException",
        "java.lang.IndexOutOfBoundsException", "java.lang.UnsupportedOperationException",
        "java.lang.Class", "java.lang.Record", "java.lang.Enum", "java.lang.Override",
        "java.lang.SuppressWarnings", "java.lang.FunctionalInterface", "java.lang.Deprecated",
        "java.lang.SafeVarargs", "java.lang.annotation.Annotation",
        "java.lang.annotation.ElementType", "java.lang.annotation.Retention",
        "java.lang.annotation.RetentionPolicy", "java.lang.annotation.Target",
        "java.lang.annotation.Repeatable", "java.lang.annotation.Documented",
        "java.lang.annotation.Inherited", "java.lang.annotation.Native",
        "java.io.Closeable", "java.io.AutoCloseable", "java.io.IOException",
        "java.io.PrintStream", "java.io.InputStream", "java.io.OutputStream",
        "java.util.List", "java.util.ArrayList", "java.util.LinkedList",
        "java.util.Map", "java.util.HashMap", "java.util.TreeMap", "java.util.LinkedHashMap",
        "java.util.Set", "java.util.HashSet", "java.util.Collection", "java.util.Iterator",
        "java.util.Arrays", "java.util.Objects", "java.util.Collections",
        "java.util.function.Function", "java.util.function.Supplier",
        "java.util.function.Predicate", "java.util.function.Consumer",
        "java.util.function.IntUnaryOperator", "java.util.function.BiFunction",
        "android.os.Bundle", "android.util.Log", "android.content.Context",
        "android.app.Activity",
    };
    for (const char* n : core_names) addExternalClass(n);
    for (const char* n : {
            "java.lang.Comparable", "java.lang.Iterable", "java.lang.Class",
            "java.lang.Enum", "java.util.List", "java.util.ArrayList",
            "java.util.LinkedList", "java.util.Map", "java.util.HashMap",
            "java.util.TreeMap", "java.util.LinkedHashMap", "java.util.Set",
            "java.util.HashSet", "java.util.Collection", "java.util.Iterator",
            "java.util.function.Function", "java.util.function.Supplier",
            "java.util.function.Predicate", "java.util.function.Consumer",
            "java.util.function.BiFunction"}) {
        addGenericClass(n);
    }

    // java.lang.Object
    addExternalMethod("java.lang.Object", m("java.lang.Object", "toString", cls("java.lang.String"), {}));
    addExternalMethod("java.lang.Object", m("java.lang.Object", "equals", prim("boolean"), {cls("java.lang.Object")}));
    addExternalMethod("java.lang.Object", m("java.lang.Object", "hashCode", prim("int"), {}));
    addExternalMethod("java.lang.Object", m("java.lang.Object", "getClass", cls("java.lang.Class"), {}));

    // java.lang.String
    addExternalMethod("java.lang.String", m("java.lang.String", "length", prim("int"), {}));
    addExternalMethod("java.lang.String", m("java.lang.String", "isEmpty", prim("boolean"), {}));
    addExternalMethod("java.lang.String", m("java.lang.String", "toUpperCase", cls("java.lang.String"), {}));
    addExternalMethod("java.lang.String", m("java.lang.String", "toLowerCase", cls("java.lang.String"), {}));
    addExternalMethod("java.lang.String", m("java.lang.String", "trim", cls("java.lang.String"), {}));
    addExternalMethod("java.lang.String", m("java.lang.String", "charAt", prim("char"), {prim("int")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "substring", cls("java.lang.String"), {prim("int")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "substring", cls("java.lang.String"), {prim("int"), prim("int")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "equals", prim("boolean"), {cls("java.lang.Object")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "equalsIgnoreCase", prim("boolean"), {cls("java.lang.String")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "compareTo", prim("int"), {cls("java.lang.String")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "concat", cls("java.lang.String"), {cls("java.lang.String")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "replace", cls("java.lang.String"), {prim("char"), prim("char")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "replace", cls("java.lang.String"), {cls("java.lang.CharSequence"), cls("java.lang.CharSequence")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "split", arr("java.lang.String"), {cls("java.lang.String")}));
    addExternalMethod("java.lang.String", m("java.lang.String", "valueOf", cls("java.lang.String"), {prim("int")}, STATIC));
    addExternalMethod("java.lang.String", m("java.lang.String", "valueOf", cls("java.lang.String"), {prim("long")}, STATIC));
    addExternalMethod("java.lang.String", m("java.lang.String", "valueOf", cls("java.lang.String"), {prim("double")}, STATIC));
    addExternalMethod("java.lang.String", m("java.lang.String", "valueOf", cls("java.lang.String"), {prim("boolean")}, STATIC));
    addExternalMethod("java.lang.String", m("java.lang.String", "valueOf", cls("java.lang.String"), {prim("char")}, STATIC));
    addExternalMethod("java.lang.String", m("java.lang.String", "valueOf", cls("java.lang.String"), {cls("java.lang.Object")}, STATIC));
    addExternalMethod("java.lang.String", m("java.lang.String", "format", cls("java.lang.String"), {cls("java.lang.String"), arr("java.lang.Object")}, STATIC | 0x0080));

    // java.lang.StringBuilder / StringBuffer
    for (const char* owner : {"java.lang.StringBuilder", "java.lang.StringBuffer"}) {
        addExternalMethod(owner, m(owner, "<init>", prim("void"), {}));
        addExternalMethod(owner, m(owner, "<init>", prim("void"), {cls("java.lang.String")}));
        addExternalMethod(owner, m(owner, "toString", cls("java.lang.String"), {}));
        addExternalMethod(owner, m(owner, "length", prim("int"), {}));
        for (const char* arg : {"java.lang.String", "java.lang.Object", "int", "long",
                                "double", "float", "boolean", "char", "char[]"}) {
            TypeRef t = std::strcmp(arg, "char[]") == 0 ? arr("java.lang.CharSequence")
                      : (std::strcmp(arg, "int") == 0 || std::strcmp(arg, "long") == 0 ||
                         std::strcmp(arg, "double") == 0 || std::strcmp(arg, "float") == 0 ||
                         std::strcmp(arg, "boolean") == 0 || std::strcmp(arg, "char") == 0)
                        ? prim(arg) : cls(arg);
            addExternalMethod(owner, m(owner, "append", cls(owner), {t}));
        }
    }

    // java.lang.Math / System
    addExternalField("java.lang.Math", "PI", prim("double"));
    addExternalField("java.lang.Math", "E", prim("double"));
    addExternalMethod("java.lang.Math", "abs", prim("int"), {prim("int")}, STATIC);
    addExternalMethod("java.lang.Math", "abs", prim("long"), {prim("long")}, STATIC);
    addExternalMethod("java.lang.Math", "max", prim("int"), {prim("int"), prim("int")}, STATIC);
    addExternalMethod("java.lang.Math", "min", prim("int"), {prim("int"), prim("int")}, STATIC);
    addExternalMethod("java.lang.Math", "sqrt", prim("double"), {prim("double")}, STATIC);
    addExternalMethod("java.lang.Math", "pow", prim("double"), {prim("double"), prim("double")}, STATIC);
    addExternalField("java.lang.System", "out", cls("java.io.PrintStream"));
    addExternalField("java.lang.System", "err", cls("java.io.PrintStream"));
    addExternalMethod("java.lang.System", "currentTimeMillis", prim("long"), {}, STATIC);
    addExternalMethod("java.lang.System", "arraycopy", prim("void"),
                      {cls("java.lang.Object"), prim("int"), cls("java.lang.Object"), prim("int"), prim("int")}, STATIC);
    for (const char* arg : {"java.lang.String", "java.lang.Object", "int", "long",
                            "double", "float", "boolean", "char"}) {
        TypeRef t = (std::strcmp(arg, "int") == 0 || std::strcmp(arg, "long") == 0 ||
                    std::strcmp(arg, "double") == 0 || std::strcmp(arg, "float") == 0 ||
                    std::strcmp(arg, "boolean") == 0 || std::strcmp(arg, "char") == 0)
                  ? prim(arg) : cls(arg);
        addExternalMethod("java.io.PrintStream", "println", prim("void"), {t});
        addExternalMethod("java.io.PrintStream", "print", prim("void"), {t});
    }
    addExternalMethod("java.io.PrintStream", "println", prim("void"), {});

    // Number wrappers
    for (const char* owner : {"java.lang.Integer", "java.lang.Long", "java.lang.Double",
                              "java.lang.Float", "java.lang.Short", "java.lang.Byte"}) {
        addExternalMethod(owner, "intValue", prim("int"), {});
        addExternalMethod(owner, "longValue", prim("long"), {});
        addExternalMethod(owner, "doubleValue", prim("double"), {});
        addExternalMethod(owner, "floatValue", prim("float"), {});
        addExternalMethod(owner, "compareTo", prim("int"), {cls(owner)});
        addExternalMethod(owner, "toString", cls("java.lang.String"), {}, STATIC | 0x0008);
    }
    addExternalField("java.lang.Integer", "MIN_VALUE", prim("int"));
    addExternalField("java.lang.Integer", "MAX_VALUE", prim("int"));
    addExternalMethod("java.lang.Integer", "compare", prim("int"), {prim("int"), prim("int")}, STATIC);
    addExternalMethod("java.lang.Integer", "parseInt", prim("int"), {cls("java.lang.String")}, STATIC);
    addExternalMethod("java.lang.Integer", "valueOf", cls("java.lang.Integer"), {prim("int")}, STATIC);
    addExternalMethod("java.lang.Double", "compare", prim("int"), {prim("double"), prim("double")}, STATIC);
    addExternalMethod("java.lang.Double", "valueOf", cls("java.lang.Double"), {prim("double")}, STATIC);
    addExternalMethod("java.lang.Double", "toString", cls("java.lang.String"), {prim("double")}, STATIC);

    // Throwable
    for (const char* owner : {"java.lang.Throwable", "java.lang.Exception", "java.lang.RuntimeException",
                              "java.lang.IllegalArgumentException", "java.lang.IllegalStateException",
                              "java.io.IOException"}) {
        addExternalMethod(owner, "<init>", prim("void"), {});
        addExternalMethod(owner, "<init>", prim("void"), {cls("java.lang.String")});
        addExternalMethod(owner, "getMessage", cls("java.lang.String"), {});
        addExternalMethod(owner, "toString", cls("java.lang.String"), {});
    }
    // Deprecated JDK APIs used to exercise javac-style [deprecation] warnings.
    addExternalMethod("java.lang.Thread", "stop", prim("void"), {}, 0x0001, true);
    addExternalMethod("java.lang.Thread", "suspend", prim("void"), {}, 0x0001, true);
    addExternalMethod("java.lang.Thread", "resume", prim("void"), {}, 0x0001, true);

    addExternalMethod("java.lang.Runnable", "run", prim("void"), {}, 0x0401);
    addExternalMethod("java.lang.Iterable", "iterator", cls("java.util.Iterator"), {}, 0x0401);
    addExternalMethod("java.util.Iterator", "hasNext", prim("boolean"), {}, 0x0401);
    addExternalMethod("java.util.Iterator", "next", cls("java.lang.Object"), {}, 0x0401);

    // Collections
    addExternalMethod("java.util.List", "size", prim("int"), {}, 0x0401);
    addExternalMethod("java.util.List", "isEmpty", prim("boolean"), {}, 0x0401);
    addExternalMethod("java.util.List", "get", cls("java.lang.Object"), {prim("int")}, 0x0401);
    addExternalMethod("java.util.List", "add", prim("boolean"), {cls("java.lang.Object")}, 0x0401);
    addExternalMethod("java.util.List", "add", prim("void"), {prim("int"), cls("java.lang.Object")}, 0x0401);
    addExternalMethod("java.util.List", "set", cls("java.lang.Object"), {prim("int"), cls("java.lang.Object")}, 0x0401);
    addExternalMethod("java.util.List", "clear", prim("void"), {}, 0x0401);
    addExternalMethod("java.util.ArrayList", "<init>", prim("void"), {});
    addExternalMethod("java.util.ArrayList", "<init>", prim("void"), {prim("int")});
    addExternalMethod("java.util.Map", "put", cls("java.lang.Object"), {cls("java.lang.Object"), cls("java.lang.Object")}, 0x0401);
    addExternalMethod("java.util.Map", "get", cls("java.lang.Object"), {cls("java.lang.Object")}, 0x0401);
    addExternalMethod("java.util.Map", "size", prim("int"), {}, 0x0401);
    addExternalMethod("java.util.Map", "isEmpty", prim("boolean"), {}, 0x0401);
    addExternalMethod("java.util.HashMap", "<init>", prim("void"), {});
    addExternalMethod("java.util.TreeMap", "<init>", prim("void"), {});
    addExternalMethod("java.util.Arrays", "asList", cls("java.util.List"), {arr("java.lang.Object")}, STATIC | 0x0080);
    addExternalMethod("java.util.Arrays", "toString", cls("java.lang.String"), {arr("java.lang.Object")}, STATIC);
    addExternalMethod("java.util.Objects", "equals", prim("boolean"), {cls("java.lang.Object"), cls("java.lang.Object")}, STATIC);
    addExternalMethod("java.util.Objects", "hash", prim("int"), {arr("java.lang.Object")}, STATIC | 0x0080);
    addExternalMethod("java.util.Objects", "requireNonNull", cls("java.lang.Object"), {cls("java.lang.Object")}, STATIC);

    // java.util.function
    addExternalMethod("java.util.function.Function", "apply", cls("java.lang.Object"), {cls("java.lang.Object")}, 0x0401);
    addExternalMethod("java.util.function.Supplier", "get", cls("java.lang.Object"), {}, 0x0401);
    addExternalMethod("java.util.function.Predicate", "test", prim("boolean"), {cls("java.lang.Object")}, 0x0401);
    addExternalMethod("java.util.function.Consumer", "accept", prim("void"), {cls("java.lang.Object")}, 0x0401);
    addExternalMethod("java.util.function.IntUnaryOperator", "applyAsInt", prim("int"), {prim("int")}, 0x0401);

    // Android framework stubs (supplemented by android.jar when provided)
    addExternalMethod("android.util.Log", "d", prim("int"), {cls("java.lang.String"), cls("java.lang.String")}, STATIC);
    addExternalMethod("android.util.Log", "e", prim("int"), {cls("java.lang.String"), cls("java.lang.String")}, STATIC);
    addExternalMethod("android.util.Log", "i", prim("int"), {cls("java.lang.String"), cls("java.lang.String")}, STATIC);
    addExternalMethod("android.util.Log", "w", prim("int"), {cls("java.lang.String"), cls("java.lang.String")}, STATIC);
    addExternalMethod("android.os.Bundle", "<init>", prim("void"), {});
    addExternalMethod("android.os.Bundle", "putString", prim("void"), {cls("java.lang.String"), cls("java.lang.String")});
    addExternalMethod("android.os.Bundle", "putInt", prim("void"), {cls("java.lang.String"), prim("int")});
    addExternalMethod("android.os.Bundle", "getString", cls("java.lang.String"), {cls("java.lang.String")});
    addExternalMethod("android.os.Bundle", "getInt", prim("int"), {cls("java.lang.String"), prim("int")});
}

std::string SymbolTable::resolveTypeName(const std::string& raw, const std::string& package,
                                         const std::vector<std::string>& imports,
                                         bool has_wildcard_import,
                                         const std::vector<std::string>& enclosing_classes) const {
    if (raw.empty()) return raw;
    if (raw.find('.') != std::string::npos) {
        if (hasExternalClass(raw) || findClass(raw)) return raw;
        // Try nested class inside an imported or same-package type.
        std::string cur = raw;
        size_t dot = cur.rfind('.');
        while (dot != std::string::npos) {
            std::string prefix = cur.substr(0, dot);
            std::string tail = cur.substr(dot + 1);
            std::string resolved = resolveTypeName(prefix, package, imports,
                                                   has_wildcard_import, enclosing_classes);
            std::string candidate = resolved + "$" + tail;
            if (hasExternalClass(candidate) || findClass(candidate)) return candidate;
            cur = prefix;
            dot = cur.rfind('.');
        }
        return raw;
    }
    // Enclosing / nested classes
    for (auto it = enclosing_classes.rbegin(); it != enclosing_classes.rend(); ++it) {
        std::string candidate = *it + "$" + raw;
        if (findClass(candidate) || hasExternalClass(candidate)) return candidate;
    }
    // Same package
    if (!package.empty()) {
        std::string candidate = package + "." + raw;
        if (findClass(candidate) || hasExternalClass(candidate)) return candidate;
    }
    // Explicit imports
    for (const auto& imp : imports) {
        if (imp.size() > 2 && imp.compare(imp.size() - 2, 2, ".*") == 0) {
            std::string candidate = imp.substr(0, imp.size() - 1) + raw;
            if (findClass(candidate) || hasExternalClass(candidate)) return candidate;
        } else {
            size_t dot = imp.rfind('.');
            if (dot != std::string::npos && imp.substr(dot + 1) == raw) {
                return imp;
            }
        }
    }
    // java.lang implicit import
    std::string jlang = "java.lang." + raw;
    if (findClass(jlang) || hasExternalClass(jlang)) return jlang;
    // Wildcard-imported packages (external classes from android.jar)
    if (has_wildcard_import) {
        for (const auto& imp : imports) {
            if (imp.size() > 2 && imp.compare(imp.size() - 2, 2, ".*") == 0) {
                std::string candidate = imp.substr(0, imp.size() - 1) + raw;
                if (hasExternalClass(candidate) || findClass(candidate)) return candidate;
            }
        }
    }
    return raw;
}

}  // namespace cj2d
