#include "compiler/ir.hpp"

#include <algorithm>
#include <functional>
#include <unordered_map>

namespace cj2d {
namespace ir {
namespace {

bool isTypeDecl(const std::string& k) {
    return k == "class_declaration" || k == "interface_declaration" ||
           k == "enum_declaration" || k == "annotation_type_declaration" ||
           k == "record_declaration";
}

void collectTypeDecls(const AstNode* node, std::vector<const AstNode*>& out) {
    if (!node) return;
    for (const auto& c : node->children) {
        if (c->named && isTypeDecl(c->kind)) out.push_back(c.get());
        collectTypeDecls(c.get(), out);
    }
}

const AstNode* findMemberBody(const AstNode* class_decl, const MethodInfo& mi) {
    if (!class_decl) return nullptr;
    const AstNode* body = class_decl->fieldByName("body");
    if (!body) return nullptr;
    for (const auto& m : body->namedChildren()) {
        const std::string& k = m->kind;
        if (k == "method_declaration" || k == "constructor_declaration" ||
            k == "compact_constructor_declaration") {
            std::string name = (k == "method_declaration" && m->fieldByName("name"))
                             ? m->fieldByName("name")->text : "<init>";
            if (name != mi.name) continue;
            size_t count = 0;
            if (const AstNode* p = m->fieldByName("parameters")) {
                for (const auto& q : p->children) {
                    if (q->kind == "formal_parameter" || q->kind == "spread_parameter") ++count;
                }
            }
            if (count == mi.params.size()) return m->fieldByName("body");
        }
    }
    return nullptr;
}

class Lowerer {
public:
    Lowerer(const SymbolTable& symbols, DiagnosticEngine& diag,
            const ClassInfo& ci, Function& fn)
        : symbols_(symbols), diag_(diag), ci_(ci), fn_(fn) {}

    void lower(const AstNode* body) {
        if (!fn_.isStatic()) {
            fn_.locals.push_back("this");
            ++fn_.reg_count;  // register 0 holds this
        }
        for (size_t i = 0; i < fn_.locals.size(); ++i) {
            locals_[fn_.locals[i]] = static_cast<int>(i);
        }
        if (body) lowerBlock(body);
        if (fn_.code.empty() || fn_.code.back().op != Op::Return) {
            Instr ret;
            ret.op = Op::Return;
            ret.line = body ? body->start_line : 0;
            fn_.code.push_back(std::move(ret));
        }
    }

private:
    const SymbolTable& symbols_;
    DiagnosticEngine& diag_;
    const ClassInfo& ci_;
    Function& fn_;
    std::unordered_map<std::string, int> locals_;

    int newReg() { return fn_.reg_count++; }

    Instr& emit(Instr ins) {
        fn_.code.push_back(std::move(ins));
        return fn_.code.back();
    }

    int allocLocal(const std::string& name) {
        int r = newReg();
        locals_[name] = r;
        return r;
    }

    void lowerBlock(const AstNode* node) {
        if (!node) return;
        for (const auto& c : node->namedChildren()) lowerStmt(c);
    }

    void lowerStmt(const AstNode* stmt) {
        if (!stmt) return;
        const std::string& k = stmt->kind;
        if (k == "block") {
            lowerBlock(stmt);
        } else if (k == "local_variable_declaration") {
            for (const AstNode* vd : stmt->fieldsByName("declarator")) {
                std::string name = vd->fieldByName("name") ? vd->fieldByName("name")->text : "";
                int reg = allocLocal(name);
                if (const AstNode* init = vd->fieldByName("value")) {
                    int v = lowerExpr(init);
                    if (v >= 0) {
                        Instr ins;
                        ins.op = Op::StoreLocal;
                        ins.dst = reg;
                        ins.src = {v};
                        ins.line = stmt->start_line;
                        emit(std::move(ins));
                    }
                }
            }
        } else if (k == "expression_statement") {
            for (const auto& c : stmt->namedChildren()) lowerExpr(c);
        } else if (k == "return_statement") {
            Instr ins;
            ins.op = Op::Return;
            ins.line = stmt->start_line;
            const AstNode* val = nullptr;
            for (const AstNode* c : stmt->namedChildren()) { val = c; break; }
            if (val) {
                int v = lowerExpr(val);
                if (v >= 0) ins.src = {v};
            }
            emit(std::move(ins));
        } else if (k == "if_statement") {
            const AstNode* cond = stmt->fieldByName("condition");
            if (!cond) cond = stmt->firstChild("parenthesized_expression");
            int cv = lowerExpr(cond);
            Instr branch;
            branch.op = Op::IfBranch;
            branch.str = "ifnez";
            branch.line = stmt->start_line;
            if (cv >= 0) branch.src = {cv};
            int branch_idx = static_cast<int>(fn_.code.size());
            emit(std::move(branch));
            lowerStmt(stmt->fieldByName("consequence"));
            Instr jump;
            jump.op = Op::Goto;
            int jump_idx = static_cast<int>(fn_.code.size());
            emit(std::move(jump));
            fn_.code[branch_idx].target = static_cast<int>(fn_.code.size());
            lowerStmt(stmt->fieldByName("alternative"));
            fn_.code[jump_idx].target = static_cast<int>(fn_.code.size());
        } else if (k == "while_statement" || k == "do_statement") {
            int loop_start = static_cast<int>(fn_.code.size());
            const AstNode* cond = stmt->fieldByName("condition");
            if (!cond) cond = stmt->firstChild("parenthesized_expression");
            int cv = lowerExpr(cond);
            Instr branch;
            branch.op = Op::IfBranch;
            branch.str = "ifnez";
            branch.line = stmt->start_line;
            if (cv >= 0) branch.src = {cv};
            int branch_idx = static_cast<int>(fn_.code.size());
            emit(std::move(branch));
            lowerStmt(stmt->fieldByName("body"));
            Instr back;
            back.op = Op::Goto;
            back.target = loop_start;
            emit(std::move(back));
            fn_.code[branch_idx].target = static_cast<int>(fn_.code.size());
        } else if (k == "for_statement") {
            if (const AstNode* init = stmt->fieldByName("init")) lowerStmt(init);
            int loop_start = static_cast<int>(fn_.code.size());
            if (const AstNode* cond = stmt->fieldByName("condition")) {
                int cv = lowerExpr(cond);
                Instr branch;
                branch.op = Op::IfBranch;
                branch.str = "ifnez";
                branch.line = stmt->start_line;
                if (cv >= 0) branch.src = {cv};
                int branch_idx = static_cast<int>(fn_.code.size());
                emit(std::move(branch));
                lowerStmt(stmt->fieldByName("body"));
                if (const AstNode* upd = stmt->fieldByName("update")) lowerStmt(upd);
                Instr back;
                back.op = Op::Goto;
                back.target = loop_start;
                emit(std::move(back));
                fn_.code[branch_idx].target = static_cast<int>(fn_.code.size());
            } else {
                lowerStmt(stmt->fieldByName("body"));
            }
        } else if (k == "try_statement" || k == "try_with_resources_statement" ||
                   k == "switch_statement" || k == "synchronized_statement") {
            if (const AstNode* blk = stmt->fieldByName("body")) lowerStmt(blk);
            for (const auto& c : stmt->namedChildren()) {
                if (c->kind == "block" && c != stmt->fieldByName("body")) lowerStmt(c);
            }
        } else if (k == "statement" || k == "parenthesized_expression" || k == "expression") {
            for (const auto& c : stmt->namedChildren()) lowerStmt(c);
        }
    }

    int lowerExpr(const AstNode* expr) {
        if (!expr) return -1;
        const std::string& k = expr->kind;
        if (k == "decimal_integer_literal" || k == "hex_integer_literal" ||
            k == "binary_integer_literal" || k == "octal_integer_literal") {
            Instr ins;
            ins.op = Op::ConstInt;
            ins.dst = newReg();
            ins.imm = parseIntLiteral(expr->text);
            ins.line = expr->start_line;
            return emit(std::move(ins)).dst;
        }
        if (k == "decimal_floating_point_literal" || k == "hex_floating_point_literal") {
            Instr ins;
            ins.op = Op::ConstInt;
            ins.dst = newReg();
            ins.imm = 0;
            ins.line = expr->start_line;
            return emit(std::move(ins)).dst;
        }
        if (k == "string_literal" || k == "text_block") {
            Instr ins;
            ins.op = Op::ConstString;
            ins.dst = newReg();
            ins.str = unquote(expr->text);
            ins.line = expr->start_line;
            return emit(std::move(ins)).dst;
        }
        if (expr->text == "true") {
            Instr ins; ins.op = Op::ConstInt; ins.dst = newReg(); ins.imm = 1;
            return emit(std::move(ins)).dst;
        }
        if (expr->text == "false" || k == "null_literal") {
            Instr ins; ins.op = Op::ConstInt; ins.dst = newReg(); ins.imm = 0;
            return emit(std::move(ins)).dst;
        }
        if (k == "parenthesized_expression") {
            for (const auto& c : expr->namedChildren()) return lowerExpr(c);
            return -1;
        }
        if (k == "identifier") {
            auto it = locals_.find(expr->text);
            if (it != locals_.end()) {
                Instr ins;
                ins.op = Op::LoadLocal;
                ins.dst = newReg();
                ins.src = {it->second};
                ins.line = expr->start_line;
                return emit(std::move(ins)).dst;
            }
            for (const auto& f : ci_.fields) {
                if (f.name == expr->text) {
                    Instr ins;
                    ins.op = Op::LoadField;
                    ins.dst = newReg();
                    ins.str = f.owner + "->" + f.name + ":" + descriptorOf(f.type);
                    ins.is_static = f.is_static();
                    if (!f.is_static()) ins.src = {0};
                    ins.line = expr->start_line;
                    return emit(std::move(ins)).dst;
                }
            }
            return -1;
        }
        if (k == "binary_expression") {
            int l = lowerExpr(expr->fieldByName("left"));
            int r = lowerExpr(expr->fieldByName("right"));
            if (l < 0) l = emitConstZero();
            if (r < 0) r = emitConstZero();
            Instr ins;
            ins.op = Op::Binary;
            ins.str = expr->fieldByName("operator") ? expr->fieldByName("operator")->text : "+";
            ins.dst = newReg();
            ins.src = {l, r};
            ins.line = expr->start_line;
            return emit(std::move(ins)).dst;
        }
        if (k == "unary_expression") {
            int v = lowerExpr(expr->fieldByName("operand"));
            if (v < 0) v = emitConstZero();
            Instr ins;
            ins.op = Op::Unary;
            ins.str = expr->text.substr(0, 1);
            ins.dst = newReg();
            ins.src = {v};
            ins.line = expr->start_line;
            return emit(std::move(ins)).dst;
        }
        if (k == "assignment_expression") {
            int v = lowerExpr(expr->fieldByName("right"));
            if (v < 0) v = emitConstZero();
            const AstNode* lhs = expr->fieldByName("left");
            if (lhs && lhs->kind == "identifier") {
                auto it = locals_.find(lhs->text);
                if (it != locals_.end()) {
                    Instr ins;
                    ins.op = Op::StoreLocal;
                    ins.dst = it->second;
                    ins.src = {v};
                    ins.line = expr->start_line;
                    emit(std::move(ins));
                    return v;
                }
            }
            return v;
        }
        if (k == "method_invocation") {
            const AstNode* name_node = expr->fieldByName("name");
            std::string name = name_node ? name_node->text : "";
            const AstNode* args = expr->fieldByName("arguments");
            std::vector<int> argv;
            if (args) {
                for (const auto& a : args->namedChildren()) {
                    int r = lowerExpr(a);
                    argv.push_back(r >= 0 ? r : emitConstZero());
                }
            }
            std::string owner = ci_.binary_name;
            if (const AstNode* obj = expr->fieldByName("object")) {
                if (obj->kind == "identifier") {
                    auto it = locals_.find(obj->text);
                    if (it == locals_.end()) {
                        std::string resolved = symbols_.resolveTypeName(
                            obj->text, ci_.package, {}, false, {ci_.binary_name});
                        if (symbols_.hasExternalClass(resolved) || symbols_.findClass(resolved)) {
                            owner = resolved;
                        }
                    }
                }
            }
            auto cands = symbols_.lookupMethods(owner, name);
            const MethodInfo* chosen = nullptr;
            for (const auto& c : cands) {
                if (c.params.size() == argv.size()) { chosen = &c; break; }
            }
            Instr ins;
            ins.op = Op::Invoke;
            ins.line = expr->start_line;
            ins.arg_count = static_cast<int>(argv.size());
            ins.src = argv;
            ins.is_static = chosen ? chosen->is_static() : false;
            ins.kind = chosen && chosen->is_static() ? InvokeKind::Static
                     : (name == "<init>" ? InvokeKind::Direct : InvokeKind::Virtual);
            if (chosen) {
                ins.str = chosen->owner + "->" + chosen->name + chosen->descriptor();
                if (!chosen->is_static()) {
                    ins.src.insert(ins.src.begin(), 0);
                    ++ins.arg_count;
                }
                if (!chosen->return_type.is_void) ins.dst = newReg();
            }
            return emit(std::move(ins)).dst;
        }
        if (k == "object_creation_expression") {
            const AstNode* type_node = expr->fieldByName("type");
            std::string raw = type_node ? type_node->text : "";
            size_t lt = raw.find('<');
            if (lt != std::string::npos) raw.erase(lt);
            std::string resolved = symbols_.resolveTypeName(raw, ci_.package, {}, false,
                                                            {ci_.binary_name});
            Instr ni;
            ni.op = Op::NewInstance;
            ni.str = descriptorOf(makeClassType(resolved));
            ni.dst = newReg();
            ni.line = expr->start_line;
            int obj = emit(std::move(ni)).dst;
            const AstNode* args = expr->fieldByName("arguments");
            std::vector<int> argv{obj};
            if (args) {
                for (const auto& a : args->namedChildren()) {
                    int r = lowerExpr(a);
                    argv.push_back(r >= 0 ? r : emitConstZero());
                }
            }
            auto ctors = symbols_.lookupMethods(resolved, "<init>");
            const MethodInfo* chosen = nullptr;
            for (const auto& c : ctors) {
                if (c.params.size() + 1 == argv.size()) { chosen = &c; break; }
            }
            if (chosen) {
                Instr ci;
                ci.op = Op::Invoke;
                ci.kind = InvokeKind::Direct;
                ci.str = chosen->owner + "->" + chosen->name + chosen->descriptor();
                ci.src = argv;
                ci.arg_count = static_cast<int>(argv.size());
                ci.line = expr->start_line;
                emit(std::move(ci));
            }
            return obj;
        }
        // Unsupported expression: emit a neutral zero constant to keep IR well-formed.
        return emitConstZero();
    }

    int emitConstZero() {
        Instr ins;
        ins.op = Op::ConstInt;
        ins.dst = newReg();
        ins.imm = 0;
        return emit(std::move(ins)).dst;
    }

    static int32_t parseIntLiteral(const std::string& text) {
        try {
            size_t pos = 0;
            int base = 10;
            std::string t = text;
            if (!t.empty() && (t.back() == 'L' || t.back() == 'l')) t.pop_back();
            for (char c : t) if (c == '_') c = ' ';
            std::string cleaned;
            for (char c : t) if (c != '_') cleaned += c;
            if (cleaned.size() > 2 && cleaned[0] == '0' &&
                (cleaned[1] == 'x' || cleaned[1] == 'X')) {
                base = 16;
                cleaned = cleaned.substr(2);
            } else if (cleaned.size() > 2 && cleaned[0] == '0' &&
                       (cleaned[1] == 'b' || cleaned[1] == 'B')) {
                base = 2;
                cleaned = cleaned.substr(2);
            }
            return static_cast<int32_t>(std::stoll(cleaned, &pos, base));
        } catch (...) {
            return 0;
        }
    }

    static std::string unquote(const std::string& text) {
        if (text.size() >= 2 && text.front() == '"' && text.back() == '"') {
            return text.substr(1, text.size() - 2);
        }
        return text;
    }
};

}  // namespace

Module build(const SymbolTable& symbols, const AstNode* root,
             const std::string& file, DiagnosticEngine& diag) {
    Module mod;
    std::vector<const AstNode*> decls;
    collectTypeDecls(root, decls);
    std::unordered_map<std::string, const AstNode*> decl_by_simple;
    for (const AstNode* d : decls) {
        if (const AstNode* n = d->fieldByName("name")) decl_by_simple[n->text] = d;
    }
    for (const auto& entry : symbols.classes()) {
        const ClassInfo& ci = entry.second;
        if (!ci.decl || ci.file != file) continue;
        ir::Class cls;
        cls.binary_name = ci.binary_name;
        cls.access_flags = ci.access_flags;
        cls.super_name = ci.super_name;
        cls.interfaces = ci.interfaces;
        cls.source_file = ci.simple_name + ".java";
        cls.fields = ci.fields;
        for (const auto& mi : ci.methods) {
            ir::Function fn;
            fn.owner = ci.binary_name;
            fn.name = mi.name;
            fn.descriptor = mi.descriptor();
            fn.access_flags = mi.access_flags;
            const AstNode* decl = decl_by_simple.count(ci.simple_name)
                                ? decl_by_simple[ci.simple_name] : ci.decl;
            if (const AstNode* body = findMemberBody(decl, mi)) {
                if (const AstNode* params = body->fieldByName("parameters")) {
                    for (const auto& p : params->children) {
                        if (p->kind != "formal_parameter" && p->kind != "spread_parameter") continue;
                        const AstNode* pname = p->fieldByName("name");
                        const AstNode* vd = p->firstChild("variable_declarator");
                        if (!pname && vd) pname = vd->fieldByName("name");
                        fn.locals.push_back(pname ? pname->text : "");
                    }
                }
                Lowerer lower(symbols, diag, ci, fn);
                lower.lower(body);
            } else {
                // Abstract/native method: no code item.
                continue;
            }
            cls.methods.push_back(std::move(fn));
        }
        mod.classes.push_back(std::move(cls));
    }
    return mod;
}

}  // namespace ir
}  // namespace cj2d
