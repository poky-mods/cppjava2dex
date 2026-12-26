#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

#include "compiler/ast.hpp"
#include "compiler/diagnostics.hpp"
#include "compiler/symbols.hpp"

namespace cj2d {
namespace ir {

enum class Op {
    Nop,
    ConstInt,          // imm = int32 value
    ConstLong,         // imm64 = int64 value
    ConstString,       // str = string literal
    ConstClass,        // str = type descriptor
    LoadLocal,         // slot = local index
    StoreLocal,        // slot = local index
    LoadField,         // str = "owner->name:type", is_static in flag
    StoreField,        // str = "owner->name:type", is_static in flag
    Invoke,            // str = "owner->name(descriptor)", kind = invoke kind, arg_count
    NewInstance,       // str = type descriptor
    Unary,             // str = operator
    Binary,            // str = operator
    Goto,              // target = instruction index
    IfBranch,          // str = condition, target = instruction index
    Return,            // void if val == 0
    Throw,
};

enum class InvokeKind { Virtual, Direct, Static, Interface };

struct Instr {
    Op op = Op::Nop;
    std::string str;
    int32_t imm = 0;
    int64_t imm64 = 0;
    int dst = -1;                // destination virtual register (-1 if none)
    std::vector<int> src;        // source virtual registers
    int arg_count = 0;
    int target = -1;             // branch target instruction index
    InvokeKind kind = InvokeKind::Virtual;
    bool is_static = false;
    uint32_t line = 0;
};

struct Function {
    std::string owner;              // binary class name
    std::string name;               // "<init>", "<clinit>", or method name
    std::string descriptor;         // DEX method descriptor
    uint32_t access_flags = 0;
    std::vector<std::string> locals; // local slot names (parameters first)
    int reg_count = 0;              // total virtual/physical registers used
    std::vector<Instr> code;

    bool isStatic() const { return (access_flags & 0x0008) != 0; }
};

struct Class {
    std::string binary_name;
    uint32_t access_flags = 0;
    std::string super_name;
    std::vector<std::string> interfaces;
    std::string source_file;
    std::vector<FieldInfo> fields;
    std::vector<Function> methods;
};

struct Module {
    std::vector<Class> classes;
};

// Lowers all source classes in symbols into an IR module.
Module build(const SymbolTable& symbols, const AstNode* root,
             const std::string& file, DiagnosticEngine& diag);

}  // namespace ir
}  // namespace cj2d
