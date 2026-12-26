#include "compiler/access_flags.hpp"
#include "compiler/ast.hpp"

namespace cj2d {
namespace flags {

uint32_t fromModifiers(const AstNode* modifiers) {
    uint32_t f = 0;
    if (!modifiers || modifiers->kind != "modifiers") return f;
    for (const auto& child : modifiers->children) {
        const std::string& t = child->text;
        if (t == "public") f |= ACC_PUBLIC;
        else if (t == "protected") f |= ACC_PROTECTED;
        else if (t == "private") f |= ACC_PRIVATE;
        else if (t == "static") f |= ACC_STATIC;
        else if (t == "final") f |= ACC_FINAL;
        else if (t == "synchronized") f |= ACC_SYNCHRONIZED;
        else if (t == "native") f |= ACC_NATIVE;
        else if (t == "abstract") f |= ACC_ABSTRACT;
        else if (t == "strictfp") f |= ACC_STRICT;
        else if (t == "transient") f |= ACC_TRANSIENT;
        else if (t == "volatile") f |= ACC_VOLATILE;
        else if (t == "default") f |= 0x00000000u;  // handled as interface non-abstract
    }
    return f;
}

}  // namespace flags
}  // namespace cj2d
