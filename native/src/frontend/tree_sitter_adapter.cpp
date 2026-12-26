#include "compiler/frontend.hpp"

#include <tree_sitter/api.h>

extern "C" TSLanguage* tree_sitter_java(void);

namespace cj2d {
namespace frontend {
namespace {

void lowerNode(TSNode node, const std::string& file, const std::string& text,
               AstNode& out, DiagnosticEngine& diag) {
    const char* type = ts_node_type(node);
    out.kind = type ? type : "unknown";
    out.file = file;
    out.named = ts_node_is_named(node);
    TSPoint start = ts_node_start_point(node);
    uint32_t sb = ts_node_start_byte(node);
    uint32_t eb = ts_node_end_byte(node);
    out.start_byte = sb;
    out.end_byte = eb;
    out.start_line = start.row + 1;
    out.start_column = start.column + 1;
    if (eb <= text.size() && sb <= eb) {
        out.text = text.substr(sb, eb - sb);
    }
    if (ts_node_is_error(node) || ts_node_is_missing(node)) {
        out.has_error = true;
        diag.error(file, out.start_line, out.start_column, "SYNTAX_ERROR",
                   "unexpected token near '" + out.text.substr(0, 40) + "'");
    }
    uint32_t count = ts_node_child_count(node);
    out.children.reserve(count);
    for (uint32_t i = 0; i < count; ++i) {
        TSNode child = ts_node_child(node, i);
        auto lowered = std::make_unique<AstNode>();
        const char* fname = ts_node_field_name_for_child(node, i);
        if (fname) lowered->field = fname;
        lowerNode(child, file, text, *lowered, diag);
        out.children.push_back(std::move(lowered));
    }
}

}  // namespace

bool parseSource(const std::string& file_id, const std::string& text,
                 AstNode& out, DiagnosticEngine& diag) {
    TSLanguage* lang = tree_sitter_java();
    if (!lang) {
        diag.error(file_id, 1, 1, "PARSER_INIT", "failed to load tree-sitter-java grammar");
        return false;
    }
    TSParser* parser = ts_parser_new();
    if (!ts_parser_set_language(parser, lang)) {
        ts_parser_delete(parser);
        diag.error(file_id, 1, 1, "PARSER_INIT", "failed to configure tree-sitter parser");
        return false;
    }
    TSTree* tree = ts_parser_parse_string(parser, nullptr, text.data(),
                                          static_cast<uint32_t>(text.size()));
    TSNode root = ts_tree_root_node(tree);
    bool ok = !ts_node_has_error(root);
    lowerNode(root, file_id, text, out, diag);
    ts_tree_delete(tree);
    ts_parser_delete(parser);
    return ok;
}

void collectHeader(const AstNode& root, CompilationUnitAst& unit) {
    for (const auto& c : root.children) {
        if (c->kind == "package_declaration") {
            for (const auto& sub : c->children) {
                if (sub->kind == "scoped_identifier" || sub->kind == "identifier") {
                    unit.package = sub->text;
                    break;
                }
            }
        } else if (c->kind == "import_declaration") {
            bool is_static = false;
            bool wildcard = false;
            std::string name;
            for (const auto& sub : c->children) {
                if (sub->text == "static") is_static = true;
                if (sub->kind == "asterisk") wildcard = true;
                if (sub->kind == "scoped_identifier" || sub->kind == "identifier") {
                    name = sub->text;
                }
            }
            if (name.empty()) {
                // Wildcard imports embed the scoped identifier in a scoped_identifier
                // child with an asterisk sibling; extract from the first named child.
                for (const auto& sub : c->namedChildren()) {
                    if (sub->kind == "scoped_identifier" || sub->kind == "identifier") {
                        name = sub->text;
                        break;
                    }
                }
            }
            if (!name.empty()) {
                if (is_static) {
                    unit.static_imports.push_back(name);
                } else {
                    unit.imports.push_back(wildcard ? name + ".*" : name);
                    if (wildcard) unit.has_wildcard_import = true;
                }
            }
        }
    }
}

}  // namespace frontend
}  // namespace cj2d
