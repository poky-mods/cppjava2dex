#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest.h>

#include "compiler/compiler.hpp"
#include "compiler/dex_writer.hpp"
#include "compiler/diagnostics.hpp"
#include "compiler/frontend.hpp"
#include "compiler/ir.hpp"
#include "compiler/source_manager.hpp"
#include "compiler/symbols.hpp"
#include "sema/type_checker.hpp"

#include <filesystem>
#include <fstream>

using namespace cj2d;

namespace {

bool checkSource(const std::string& name, const std::string& code,
                 DiagnosticEngine& diag, SymbolTable& symbols) {
    SourceManager sm;
    sm.addFile(name, code);
    CompilationUnitAst unit;
    unit.file = name;
    unit.root = std::make_unique<AstNode>();
    bool parsed = frontend::parseSource(name, code, *unit.root, diag);
    frontend::collectHeader(*unit.root, unit);
    for (const auto& c : unit.root->namedChildren()) {
        if (c->kind == "class_declaration" || c->kind == "interface_declaration" ||
            c->kind == "enum_declaration" || c->kind == "annotation_type_declaration" ||
            c->kind == "record_declaration") {
            unit.type_decls.push_back(c);
        }
    }
    if (!parsed) return false;
    std::vector<CompilationUnitAst> units;
    units.push_back(std::move(unit));
    TypeChecker checker(symbols, diag);
    checker.collectDeclarations(units);
    checker.checkUnits(units);
    if (diag.hasErrors()) std::cerr << "DIAGNOSTICS: " << diag.toJson() << std::endl;
    return !diag.hasErrors();
}

}  // namespace

TEST_CASE("diagnostics and source manager") {
    DiagnosticEngine diag;
    CHECK_FALSE(diag.hasErrors());
    diag.error("A.java", 3, 7, "TEST", "boom");
    CHECK(diag.hasErrors());
    CHECK(diag.errorCount() == 1);
    CHECK(diag.toJson().find("\"code\":\"TEST\"") != std::string::npos);

    SourceManager sm;
    sm.addFile("A.java", "line1\nline2\nline3");
    uint32_t line = 0, col = 0;
    sm.lineColumn("A.java", 6, line, col);
    CHECK(line == 2);
    CHECK(col == 1);
    CHECK(sm.textRange("A.java", 0, 5) == "line1");
}

TEST_CASE("core API descriptors and assignability") {
    SymbolTable symbols;
    symbols.loadCoreApi();
    CHECK(descriptorOf(makePrimitive("int")) == "I");
    CHECK(descriptorOf(makeClassType("java.lang.String", 1)) == "[Ljava/lang/String;");
    CHECK(symbols.hasExternalClass("java.lang.String"));
    CHECK(symbols.isAssignable(makePrimitive("int"), makePrimitive("long")));
    CHECK_FALSE(symbols.isAssignable(makePrimitive("boolean"), makePrimitive("int")));
    CHECK(symbols.isAssignable(makeClassType("java.lang.String"), makeClassType("java.lang.Object")));
}

TEST_CASE("tree-sitter-java AST lowering") {
    DiagnosticEngine diag;
    AstNode root;
    const std::string src = "package p.q;\nimport java.util.List;\n"
                            "public class Demo { int x = 1; int f(int a) { return a + x; } }\n";
    CHECK(frontend::parseSource("Demo.java", src, root, diag));
    CHECK_FALSE(diag.hasErrors());
    CHECK(root.kind == "program");
    const AstNode* cls = root.firstChild("class_declaration");
    REQUIRE(cls != nullptr);
    CHECK(cls->fieldByName("name") != nullptr);
    CHECK(cls->fieldByName("name")->text == "Demo");
    CHECK(cls->hasModifier("public"));
}

TEST_CASE("syntax errors are reported") {
    DiagnosticEngine diag;
    AstNode root;
    CHECK_FALSE(frontend::parseSource("Bad.java", "class Bad { int x = ; }", root, diag));
    CHECK(diag.hasErrors());
    CHECK(diag.diagnostics().front().code == "SYNTAX_ERROR");
}

TEST_CASE("semantic analysis accepts valid Java") {
    DiagnosticEngine diag;
    SymbolTable symbols;
    symbols.loadCoreApi();
    const std::string src =
        "package demo;\n"
        "public class Valid {\n"
        "  private int value = 7;\n"
        "  public int add(int a, int b) { return a + b + value; }\n"
        "  public String label() { return \"sum=\" + add(1, 2); }\n"
        "}\n";
    CHECK(checkSource("Valid.java", src, diag, symbols));
    CHECK(diag.errorCount() == 0);
    const ClassInfo* ci = symbols.findClass("demo.Valid");
    REQUIRE(ci != nullptr);
    CHECK(ci->fields.size() == 1);
    CHECK(ci->methods.size() == 2);
}

TEST_CASE("undefined symbol diagnostic") {
    DiagnosticEngine diag;
    SymbolTable symbols;
    symbols.loadCoreApi();
    CHECK_FALSE(checkSource("U.java",
        "class U { int f() { return missingVar; } }", diag, symbols));
    CHECK(diag.toJson().find("UNDEFINED_SYMBOL") != std::string::npos);
}

TEST_CASE("argument count diagnostic") {
    DiagnosticEngine diag;
    SymbolTable symbols;
    symbols.loadCoreApi();
    CHECK_FALSE(checkSource("A.java",
        "class A { int add(int a, int b) { return a + b; } int f() { return add(1); } }",
        diag, symbols));
    CHECK(diag.toJson().find("ARGUMENT_COUNT") != std::string::npos);
}

TEST_CASE("type mismatch diagnostic") {
    DiagnosticEngine diag;
    SymbolTable symbols;
    symbols.loadCoreApi();
    CHECK_FALSE(checkSource("T.java",
        "class T { int f() { int x = \"text\"; return x; } }", diag, symbols));
    CHECK(diag.toJson().find("TYPE_MISMATCH") != std::string::npos);
}

TEST_CASE("final override diagnostic") {
    DiagnosticEngine diag;
    SymbolTable symbols;
    symbols.loadCoreApi();
    CHECK_FALSE(checkSource("F.java",
        "class F { static class P { final void go() {} } "
        "static class C extends P { void go() {} } }", diag, symbols));
    CHECK(diag.toJson().find("FINAL_OVERRIDE") != std::string::npos);
}

TEST_CASE("DEX backend serializes a minimal class") {
    ir::Module mod;
    ir::Class cls;
    cls.binary_name = "demo.Minimal";
    cls.access_flags = 0x0001;
    cls.super_name = "java.lang.Object";
    cls.source_file = "Minimal.java";
    ir::Function ctor;
    ctor.owner = cls.binary_name;
    ctor.name = "<init>";
    ctor.descriptor = "()V";
    ctor.access_flags = 0x0001 | 0x10000;
    ctor.locals = {"this"};
    ctor.reg_count = 1;
    ir::Instr ret;
    ret.op = ir::Op::Return;
    ctor.code.push_back(ret);
    cls.methods.push_back(ctor);
    mod.classes.push_back(cls);

    auto dir = std::filesystem::temp_directory_path() / "cj2d_dex_backend_test";
    std::filesystem::create_directories(dir);
    CompileOptions opts;
    opts.output_dir = dir.string();
    opts.min_api = 24;
    DiagnosticEngine diag;
    CHECK(dex::writeDex(mod, opts, diag));
    CHECK_FALSE(diag.hasErrors());
    std::ifstream in(dir / "classes.dex", std::ios::binary);
    std::string magic(8, '\0');
    in.read(&magic[0], 8);
    CHECK(magic == std::string("dex\n037\0", 8));
    std::filesystem::remove_all(dir);
}
