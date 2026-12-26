#include "compiler/ast.hpp"

#include <algorithm>

namespace cj2d {

const AstNode* AstNode::fieldByName(const std::string& name) const {
    for (const auto& c : children) {
        if (c->field == name) return c.get();
    }
    return nullptr;
}

std::vector<const AstNode*> AstNode::fieldsByName(const std::string& name) const {
    std::vector<const AstNode*> out;
    for (const auto& c : children) {
        if (c->field == name) out.push_back(c.get());
    }
    return out;
}

const AstNode* AstNode::firstChild(const std::string& child_kind) const {
    for (const auto& c : children) {
        if (c->kind == child_kind) return c.get();
    }
    return nullptr;
}

std::vector<const AstNode*> AstNode::childrenOfKind(const std::string& child_kind) const {
    std::vector<const AstNode*> out;
    for (const auto& c : children) {
        if (c->kind == child_kind) out.push_back(c.get());
    }
    return out;
}

std::vector<const AstNode*> AstNode::namedChildren() const {
    std::vector<const AstNode*> out;
    for (const auto& c : children) {
        if (c->named) out.push_back(c.get());
    }
    return out;
}

const AstNode* AstNode::descendant(const std::string& child_kind) const {
    if (kind == child_kind) return this;
    for (const auto& c : children) {
        if (const AstNode* found = c->descendant(child_kind)) return found;
    }
    return nullptr;
}

bool AstNode::isModifier(const std::string& token) const {
    return kind == "modifiers" && std::any_of(children.begin(), children.end(),
        [&](const std::unique_ptr<AstNode>& c) { return c->text == token; });
}

bool AstNode::hasModifier(const std::string& token) const {
    if (const AstNode* mods = firstChild("modifiers")) {
        return mods->isModifier(token);
    }
    return false;
}

std::string TypeRef::toString() const {
    std::string base = name;
    if (!generic.empty() && dimensions == 0) base += "<" + generic + ">";
    for (int i = 0; i < dimensions; ++i) base += "[]";
    return base;
}

}  // namespace cj2d
