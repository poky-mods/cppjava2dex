#pragma once

#include <cstdint>

#include "compiler/ast.hpp"

namespace cj2d {
namespace flags {

constexpr uint32_t ACC_PUBLIC = 0x0001;
constexpr uint32_t ACC_PRIVATE = 0x0002;
constexpr uint32_t ACC_PROTECTED = 0x0004;
constexpr uint32_t ACC_STATIC = 0x0008;
constexpr uint32_t ACC_FINAL = 0x0010;
constexpr uint32_t ACC_SYNCHRONIZED = 0x0020;
constexpr uint32_t ACC_SUPER = 0x0020;
constexpr uint32_t ACC_BRIDGE = 0x0040;
constexpr uint32_t ACC_VOLATILE = 0x0040;
constexpr uint32_t ACC_TRANSIENT = 0x0080;
constexpr uint32_t ACC_VARARGS = 0x0080;
constexpr uint32_t ACC_NATIVE = 0x0100;
constexpr uint32_t ACC_INTERFACE = 0x0200;
constexpr uint32_t ACC_ABSTRACT = 0x0400;
constexpr uint32_t ACC_STRICT = 0x0800;
constexpr uint32_t ACC_SYNTHETIC = 0x1000;
constexpr uint32_t ACC_ANNOTATION = 0x2000;
constexpr uint32_t ACC_ENUM = 0x4000;
constexpr uint32_t ACC_CONSTRUCTOR = 0x10000;

uint32_t fromModifiers(const AstNode* modifiers);

}  // namespace flags
}  // namespace cj2d
