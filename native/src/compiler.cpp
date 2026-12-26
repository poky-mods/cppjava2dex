#include "compiler/compiler.hpp"

#include <nlohmann/json.hpp>

#include "compiler/dex_writer.hpp"
#include "compiler/frontend.hpp"
#include "compiler/ir.hpp"
#include "sema/type_checker.hpp"

#include <fstream>
#include <iterator>
#include <sstream>
#include <unordered_set>

namespace cj2d {
namespace {

bool isTypeDecl(const std::string& k) {
    return k == "class_declaration" || k == "interface_declaration" ||
           k == "enum_declaration" || k == "annotation_type_declaration" ||
           k == "record_declaration";
}

std::string resolveRelative(const std::string& manifest_path, const std::string& rel) {
    if (rel.empty() || rel[0] == '/') return rel;
    // Manifest entries are relative to the working directory; only fall back to
    // manifest-relative paths when no file exists at the working-directory path.
    {
        std::ifstream probe(rel);
        if (probe.good()) return rel;
    }
    size_t slash = manifest_path.rfind('/');
    if (slash == std::string::npos) return rel;
    return manifest_path.substr(0, slash + 1) + rel;
}

}  // namespace

Compiler::Compiler(DiagnosticEngine& diag) : diag_(diag) {
    symbols_.loadCoreApi();
}

bool Compiler::loadManifestGroup(const std::string& manifest_path,
                                 const std::string& group_name,
                                 CompileOptions& options,
                                 DiagnosticEngine& diag) {
    std::ifstream in(manifest_path);
    if (!in) {
        diag.error(manifest_path, 1, 1, "MANIFEST", "cannot open manifest");
        return false;
    }
    nlohmann::json root;
    try {
        in >> root;
    } catch (const std::exception& e) {
        diag.error(manifest_path, 1, 1, "MANIFEST", std::string("invalid JSON: ") + e.what());
        return false;
    }
    if (!root.contains("groups") || !root["groups"].is_array()) {
        diag.error(manifest_path, 1, 1, "MANIFEST", "missing 'groups' array");
        return false;
    }
    const nlohmann::json* group = nullptr;
    for (const auto& g : root["groups"]) {
        if (g.value("name", "") == group_name) {
            group = &g;
            break;
        }
    }
    if (!group) {
        diag.error(manifest_path, 1, 1, "MANIFEST", "unknown group '" + group_name + "'");
        return false;
    }
    const auto& defaults = root.value("defaults", nlohmann::json::object());
    options.manifest_path = manifest_path;
    options.group_name = group_name;
    options.release = group->value("release", defaults.value("release", 8));
    options.min_api = group->value("min_api", defaults.value("min_api", 24));
    options.sources.clear();
    if (group->contains("sources") && (*group)["sources"].is_array()) {
        for (const auto& s : (*group)["sources"]) {
            options.sources.push_back(resolveRelative(manifest_path, s.get<std::string>()));
        }
    }
    if (defaults.contains("classpath") && defaults["classpath"].is_array()) {
        for (const auto& c : defaults["classpath"]) {
            options.classpath.push_back(resolveRelative(manifest_path, c.get<std::string>()));
        }
    }
    if (group->contains("classpath") && (*group)["classpath"].is_array()) {
        for (const auto& c : (*group)["classpath"]) {
            options.classpath.push_back(resolveRelative(manifest_path, c.get<std::string>()));
        }
    }
    return true;
}

bool Compiler::parse(const CompileOptions& options) {
    units_.clear();
    diag_.clear();
    diag_.setSourceManager(&sources_);
    symbols_.loadCoreApi();
    if (!options.android_jar.empty()) {
        symbols_.loadAndroidJar(options.android_jar, diag_);
    }
    for (const auto& cp : options.classpath) {
        if (cp.size() > 4 && cp.compare(cp.size() - 4, 4, ".jar") == 0) {
            symbols_.loadAndroidJar(cp, diag_);
        }
    }
    std::unordered_set<std::string> seen;
    for (const auto& path : options.sources) {
        if (!seen.insert(path).second) continue;
        std::string id = sources_.addFileFromDisk(path);
        const SourceBuffer* buf = sources_.get(id);
        if (!buf || buf->text.empty()) {
            diag_.error(path, 1, 1, "IO", "cannot read source file");
            continue;
        }
        CompilationUnitAst unit;
        unit.file = path;
        auto root = std::make_unique<AstNode>();
        frontend::parseSource(path, buf->text, *root, diag_);
        frontend::collectHeader(*root, unit);
        for (const auto& c : root->namedChildren()) {
            if (isTypeDecl(c->kind)) unit.type_decls.push_back(c);
        }
        unit.root = std::move(root);
        units_.push_back(std::move(unit));
    }
    return !diag_.hasErrors();
}

bool Compiler::analyze(const CompileOptions& options) {
    (void)options;
    TypeChecker checker(symbols_, diag_);
    checker.collectDeclarations(units_);
    checker.checkUnits(units_);
    return !diag_.hasErrors();
}

bool Compiler::compile(const CompileOptions& options) {
    if (!parse(options)) return false;
    if (!analyze(options)) return false;
    if (options.emit_dex && !options.output_dir.empty()) {
        ir::Module module;
        for (const auto& unit : units_) {
            ir::Module part = ir::build(symbols_, unit.root.get(), unit.file, diag_);
            module.classes.insert(module.classes.end(),
                                  std::make_move_iterator(part.classes.begin()),
                                  std::make_move_iterator(part.classes.end()));
        }
        if (!dex::writeDex(module, options, diag_)) return false;
    }
    return !diag_.hasErrors();
}

}  // namespace cj2d
