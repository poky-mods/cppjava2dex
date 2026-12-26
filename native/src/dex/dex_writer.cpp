#include "compiler/dex_writer.hpp"

#include <algorithm>
#include <array>
#include <cstring>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace cj2d {
namespace dex {
namespace {

void putU16(std::vector<uint8_t>& out, uint16_t v) {
    out.push_back(static_cast<uint8_t>(v & 0xff));
    out.push_back(static_cast<uint8_t>((v >> 8) & 0xff));
}

void putU32(std::vector<uint8_t>& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out.push_back(static_cast<uint8_t>((v >> (8 * i)) & 0xff));
}

void putU32_at(std::vector<uint8_t>& out, size_t off, uint32_t v) {
    for (int i = 0; i < 4; ++i) out[off + static_cast<size_t>(i)] =
        static_cast<uint8_t>((v >> (8 * i)) & 0xff);
}

void putUleb(std::vector<uint8_t>& out, uint32_t v) {
    do {
        uint8_t b = static_cast<uint8_t>(v & 0x7f);
        v >>= 7;
        if (v) b |= 0x80;
        out.push_back(b);
    } while (v);
}

std::string typeDescriptor(const std::string& binary_name) {
    std::string s = binary_name;
    size_t lt = s.find('<');
    if (lt != std::string::npos) s.erase(lt);
    std::replace(s.begin(), s.end(), '.', '/');
    return "L" + s + ";";
}

// IR field/method references record the owner as a canonical binary name;
// DEX id tables require a type descriptor. Accept either form.
std::string asDescriptor(const std::string& type) {
    if (type.empty()) return type;
    if (type[0] == 'L' || type[0] == '[' || type.size() == 1) return type;
    return typeDescriptor(type);
}

std::string shortyOf(const std::string& ret, const std::vector<std::string>& params) {
    auto ch = [](const std::string& d) -> char {
        if (d.empty()) return 'L';
        if (d[0] == '[') return 'L';
        if (d[0] != 'L') return d[0];
        return 'L';
    };
    std::string s(1, ch(ret));
    for (const auto& p : params) s += ch(p);
    return s;
}

std::vector<uint8_t> mutf8(const std::string& s) {
    std::vector<uint8_t> out;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c >= 0x80 || c == 0) {
            // Decode UTF-8 codepoint then re-encode as Modified UTF-8.
            uint32_t cp = c;
            int extra = 0;
            if ((c & 0xe0) == 0xc0 && i + 1 < s.size()) {
                cp = ((c & 0x1f) << 6) | (static_cast<unsigned char>(s[i + 1]) & 0x3f);
                extra = 1;
            } else if ((c & 0xf0) == 0xe0 && i + 2 < s.size()) {
                cp = ((c & 0x0f) << 12)
                   | ((static_cast<unsigned char>(s[i + 1]) & 0x3f) << 6)
                   | (static_cast<unsigned char>(s[i + 2]) & 0x3f);
                extra = 2;
            }
            i += static_cast<size_t>(extra) + 1;
            if (cp == 0) {
                out.push_back(0xc0);
                out.push_back(0x80);
            } else if (cp <= 0x7ff) {
                out.push_back(static_cast<uint8_t>(0xc0 | (cp >> 6)));
                out.push_back(static_cast<uint8_t>(0x80 | (cp & 0x3f)));
            } else if (cp <= 0xffff) {
                out.push_back(static_cast<uint8_t>(0xe0 | (cp >> 12)));
                out.push_back(static_cast<uint8_t>(0x80 | ((cp >> 6) & 0x3f)));
                out.push_back(static_cast<uint8_t>(0x80 | (cp & 0x3f)));
            } else {
                cp -= 0x10000;
                uint32_t hi = 0xd800 + (cp >> 10);
                uint32_t lo = 0xdc00 + (cp & 0x3ff);
                for (uint32_t u : {hi, lo}) {
                    out.push_back(static_cast<uint8_t>(0xe0 | (u >> 12)));
                    out.push_back(static_cast<uint8_t>(0x80 | ((u >> 6) & 0x3f)));
                    out.push_back(static_cast<uint8_t>(0x80 | (u & 0x3f)));
                }
            }
        } else {
            out.push_back(c);
            ++i;
        }
    }
    return out;
}

uint16_t utf16Length(const std::string& s) {
    uint16_t n = 0;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if ((c & 0xf0) == 0xf0) { n += 2; i += 4; }
        else if ((c & 0xe0) == 0xe0) { n += 1; i += 3; }
        else if ((c & 0xc0) == 0xc0) { n += 1; i += 2; }
        else { n += 1; i += 1; }
    }
    return n;
}

struct ProtoKey {
    std::string ret;
    std::vector<std::string> params;
    bool operator<(const ProtoKey& o) const {
        return std::tie(ret, params) < std::tie(o.ret, o.params);
    }
};

struct FieldKey {
    std::string cls;
    std::string name;
    std::string type;
    bool operator<(const FieldKey& o) const {
        return std::tie(cls, name, type) < std::tie(o.cls, o.name, o.type);
    }
};

struct MethodKey {
    std::string cls;
    std::string name;
    std::string ret;
    std::vector<std::string> params;
    bool operator<(const MethodKey& o) const {
        return std::tie(cls, name, ret, params) < std::tie(o.cls, o.name, o.ret, o.params);
    }
};

struct EncodedMethod {
    uint32_t method_idx = 0;
    uint32_t access_flags = 0;
    uint32_t code_off = 0;
};

struct EncodedClass {
    uint32_t class_idx = 0;
    uint32_t access_flags = 0;
    uint32_t super_idx = 0;
    std::vector<uint32_t> interfaces;
    uint32_t source_idx = 0;
    std::vector<std::pair<uint32_t, uint32_t>> static_fields;   // (field_idx, flags)
    std::vector<std::pair<uint32_t, uint32_t>> instance_fields;
    std::vector<EncodedMethod> direct_methods;
    std::vector<EncodedMethod> virtual_methods;
    uint32_t class_data_off = 0;
};

struct CodeItem {
    uint16_t registers = 1;
    uint16_t ins_size = 0;
    uint16_t outs_size = 0;
    uint32_t offset = 0;
    std::vector<uint16_t> insns;
};

std::vector<std::string> parseDescriptorParams(const std::string& desc) {
    std::vector<std::string> out;
    size_t i = desc.find('(');
    if (i == std::string::npos) return out;
    ++i;
    while (i < desc.size() && desc[i] != ')') {
        size_t start = i;
        if (desc[i] == '[') {
            while (i < desc.size() && desc[i] == '[') ++i;
        }
        if (i < desc.size() && desc[i] == 'L') {
            while (i < desc.size() && desc[i] != ';') ++i;
            if (i < desc.size()) ++i;
        } else {
            ++i;
        }
        out.push_back(desc.substr(start, i - start));
    }
    return out;
}

std::string parseDescriptorReturn(const std::string& desc) {
    size_t close = desc.find(')');
    return close == std::string::npos ? "V" : desc.substr(close + 1);
}

struct Builder {
    std::set<std::string> string_set;
    std::set<std::string> type_set;
    std::set<ProtoKey> proto_set;
    std::set<FieldKey> field_set;
    std::set<MethodKey> method_set;
    std::vector<EncodedClass> classes;
    std::vector<CodeItem> code_items;
    std::unordered_map<std::string, uint32_t> string_idx;
    std::unordered_map<std::string, uint32_t> type_idx;
    std::map<ProtoKey, uint32_t> proto_idx;
    std::map<FieldKey, uint32_t> field_idx;
    std::map<MethodKey, uint32_t> method_idx;

    const ir::Module& mod;
    explicit Builder(const ir::Module& m) : mod(m) {}

    uint32_t internString(const std::string& s) {
        string_set.insert(s);
        return 0;
    }
    uint32_t internType(const std::string& d) {
        if (d.empty()) return 0xffffffffu;
        type_set.insert(d);
        string_set.insert(d);
        return 0;
    }
    void internProto(const std::string& desc) {
        ProtoKey pk{parseDescriptorReturn(desc), parseDescriptorParams(desc)};
        proto_set.insert(pk);
        string_set.insert(shortyOf(pk.ret, pk.params));
        internType(pk.ret);
        for (const auto& p : pk.params) internType(p);
    }
    void internField(const FieldKey& fk) {
        field_set.insert(fk);
        internType(fk.cls);
        internType(fk.type);
        string_set.insert(fk.name);
    }
    void internMethod(const MethodKey& mk) {
        method_set.insert(mk);
        std::string desc = "(";
        for (const auto& p : mk.params) desc += p;
        desc += ")" + mk.ret;
        internProto(desc);
        internType(mk.cls);
        internType(mk.ret);
        for (const auto& p : mk.params) internType(p);
        string_set.insert(mk.name);
        string_set.insert(desc);
        string_set.insert(shortyOf(mk.ret, mk.params));
    }

    void collect() {
        for (const auto& c : mod.classes) {
            internType(typeDescriptor(c.binary_name));
            internString(c.source_file);
            if (!c.super_name.empty()) internType(typeDescriptor(c.super_name));
            for (const auto& iface : c.interfaces) internType(typeDescriptor(iface));
            for (const auto& f : c.fields) {
                internField({typeDescriptor(f.owner), f.name, descriptorOf(f.type)});
            }
            for (const auto& fn : c.methods) {
                std::string ret = parseDescriptorReturn(fn.descriptor);
                auto params = parseDescriptorParams(fn.descriptor);
                internMethod({typeDescriptor(fn.owner), fn.name, ret, params});
                for (const auto& ins : fn.code) {
                    switch (ins.op) {
                        case ir::Op::ConstString:
                            internString(ins.str);
                            break;
                        case ir::Op::NewInstance:
                            internType(ins.str);
                            break;
                        case ir::Op::LoadField:
                        case ir::Op::StoreField: {
                            auto arrow = ins.str.find("->");
                            auto colon = ins.str.rfind(':');
                            if (arrow != std::string::npos && colon != std::string::npos && colon > arrow) {
                                internField({asDescriptor(ins.str.substr(0, arrow)),
                                             ins.str.substr(arrow + 2, colon - arrow - 2),
                                             asDescriptor(ins.str.substr(colon + 1))});
                            }
                            break;
                        }
                        case ir::Op::Invoke: {
                            auto arrow = ins.str.find("->");
                            auto paren = ins.str.find('(', arrow);
                            if (arrow != std::string::npos && paren != std::string::npos) {
                                std::string desc = ins.str.substr(paren);
                                internMethod({asDescriptor(ins.str.substr(0, arrow)),
                                              ins.str.substr(arrow + 2, paren - arrow - 2),
                                              parseDescriptorReturn(desc),
                                              parseDescriptorParams(desc)});
                            }
                            break;
                        }
                        default:
                            break;
                    }
                }
            }
        }
        uint32_t idx = 0;
        for (const auto& s : string_set) string_idx[s] = idx++;
        idx = 0;
        for (const auto& t : type_set) type_idx[t] = idx++;
        idx = 0;
        for (const auto& p : proto_set) {
            proto_idx[p] = idx++;
            string_set.insert(shortyOf(p.ret, p.params));
        }
        idx = 0;
        for (const auto& f : field_set) field_idx[f] = idx++;
        idx = 0;
        for (const auto& m : method_set) method_idx[m] = idx++;
    }

    uint32_t sid(const std::string& s) const {
        auto it = string_idx.find(s);
        return it == string_idx.end() ? 0xffffffffu : it->second;
    }
    uint32_t tid(const std::string& t) const {
        auto it = type_idx.find(t);
        return it == type_idx.end() ? 0xffffffffu : it->second;
    }
    uint32_t fid(const FieldKey& f) const {
        auto it = field_idx.find(f);
        return it == field_idx.end() ? 0xffffffffu : it->second;
    }
    uint32_t mid(const MethodKey& m) const {
        auto it = method_idx.find(m);
        return it == method_idx.end() ? 0xffffffffu : it->second;
    }
    uint32_t protoOf(const MethodKey& m) const {
        auto it = proto_idx.find(ProtoKey{m.ret, m.params});
        return it == proto_idx.end() ? 0 : it->second;
    }

    // Encode one IR instruction into 16-bit code units. branch_delta is in bytes.
    std::vector<uint16_t> encode(const ir::Instr& in, int32_t branch_delta) const {
        std::vector<uint16_t> u;
        auto push = [&](uint16_t w) { u.push_back(w); };
        auto reg = [](int r) { return static_cast<uint16_t>(std::max(0, r) & 0xffff); };
        switch (in.op) {
            case ir::Op::Nop:
                push(0x0000);
                break;
            case ir::Op::ConstInt: {
                int32_t v = in.imm;
                if (v >= -8 && v <= 15 && in.dst < 16) {
                    push(static_cast<uint16_t>(0x12 | (in.dst << 8) | ((v & 0xf) << 12)));
                } else if (v >= -32768 && v <= 32767 && in.dst < 256) {
                    push(static_cast<uint16_t>(0x13 | (in.dst << 8)));
                    push(static_cast<uint16_t>(v & 0xffff));
                } else {
                    // const (format 31i): 1 opcode unit + 2 literal units.
                    push(static_cast<uint16_t>(0x15 | (in.dst << 8)));
                    push(static_cast<uint16_t>(v & 0xffff));
                    push(static_cast<uint16_t>((static_cast<uint32_t>(v) >> 16) & 0xffff));
                }
                break;
            }
            case ir::Op::ConstString: {
                uint32_t idx = sid(in.str);
                if (idx <= 0xffff) {
                    push(static_cast<uint16_t>(0x1a | (in.dst << 8)));
                    push(static_cast<uint16_t>(idx));
                } else {
                    push(static_cast<uint16_t>(0x1b | (in.dst << 8)));
                    push(static_cast<uint16_t>(idx & 0xffff));
                    push(static_cast<uint16_t>(idx >> 16));
                }
                break;
            }
            case ir::Op::LoadLocal:
            case ir::Op::StoreLocal: {
                int a = in.dst, b = in.src.empty() ? 0 : in.src[0];
                if (a < 16 && b < 16) {
                    push(static_cast<uint16_t>(0x01 | (a << 8) | (b << 12)));
                } else if (a < 256 && b <= 0xffff) {
                    push(static_cast<uint16_t>(0x02 | (a << 8)));
                    push(reg(b));
                } else {
                    push(static_cast<uint16_t>(0x03 | (a << 8)));
                    push(0);
                    push(reg(b));
                }
                break;
            }
            case ir::Op::Binary: {
                uint8_t op = 0x90;  // add-int default
                const std::string& o = in.str;
                if (o == "+") op = 0x90;
                else if (o == "-") op = 0x91;
                else if (o == "*") op = 0x92;
                else if (o == "/") op = 0x93;
                else if (o == "%") op = 0x94;
                else if (o == "&") op = 0x95;
                else if (o == "|") op = 0x96;
                else if (o == "^") op = 0x97;
                else if (o == "<<") op = 0x98;
                else if (o == ">>") op = 0x99;
                else if (o == ">>>") op = 0x9a;
                int a = in.dst;
                int b = in.src.size() > 0 ? in.src[0] : 0;
                int c = in.src.size() > 1 ? in.src[1] : 0;
                push(static_cast<uint16_t>(op | (a << 8)));
                push(static_cast<uint16_t>(b | (c << 8)));
                break;
            }
            case ir::Op::Unary: {
                int a = in.dst, b = in.src.empty() ? 0 : in.src[0];
                if (in.str == "-") {
                    if (a < 16 && b < 16) push(static_cast<uint16_t>(0x7b | (a << 8) | (b << 12)));
                    else { push(static_cast<uint16_t>(0x7b | (a << 8))); push(reg(b)); }
                } else if (in.str == "~") {
                    if (a < 16 && b < 16) push(static_cast<uint16_t>(0x7c | (a << 8) | (b << 12)));
                    else { push(static_cast<uint16_t>(0x7c | (a << 8))); push(reg(b)); }
                } else {
                    push(static_cast<uint16_t>(0x01 | (a << 8) | (b << 12)));
                }
                break;
            }
            case ir::Op::NewInstance: {
                uint32_t idx = tid(in.str);
                push(static_cast<uint16_t>(0x22 | (in.dst << 8)));
                push(static_cast<uint16_t>(idx & 0xffff));
                break;
            }
            case ir::Op::LoadField:
            case ir::Op::StoreField: {
                auto arrow = in.str.find("->");
                auto colon = in.str.rfind(':');
                FieldKey fk;
                if (arrow != std::string::npos && colon != std::string::npos) {
                    fk = {asDescriptor(in.str.substr(0, arrow)),
                          in.str.substr(arrow + 2, colon - arrow - 2),
                          asDescriptor(in.str.substr(colon + 1))};
                }
                uint32_t idx = fid(fk);
                bool is_obj = fk.type == "Ljava/lang/Object;" || (!fk.type.empty() && fk.type[0] == 'L');
                bool is_long = fk.type == "J";
                bool is_float = fk.type == "F";
                bool is_double = fk.type == "D";
                uint8_t base = in.is_static ? (in.op == ir::Op::LoadField ? 0x60 : 0x67)
                                            : (in.op == ir::Op::LoadField ? 0x52 : 0x59);
                if (is_obj) base += 2;
                else if (is_long) base += 1;
                else if (is_float) base += 3;
                else if (is_double) base += 4;
                int a = in.op == ir::Op::LoadField ? in.dst : (in.src.empty() ? 0 : in.src[0]);
                int b = in.op == ir::Op::LoadField ? (in.src.empty() ? 0 : in.src[0]) : in.dst;
                if (in.is_static) {
                    push(static_cast<uint16_t>(base | (a << 8)));
                    push(static_cast<uint16_t>(idx & 0xffff));
                } else {
                    push(static_cast<uint16_t>(base | (a << 8) | (b << 12)));
                    push(static_cast<uint16_t>(idx & 0xffff));
                }
                break;
            }
            case ir::Op::Invoke: {
                auto arrow = in.str.find("->");
                auto paren = ins_paren(in.str, arrow);
                MethodKey mk;
                if (arrow != std::string::npos && paren != std::string::npos) {
                    std::string desc = in.str.substr(paren);
                    mk = {asDescriptor(in.str.substr(0, arrow)),
                          in.str.substr(arrow + 2, paren - arrow - 2),
                          parseDescriptorReturn(desc), parseDescriptorParams(desc)};
                }
                uint32_t idx = mid(mk);
                uint8_t op = 0x6e;  // invoke-virtual
                if (in.kind == ir::InvokeKind::Static) op = 0x71;
                else if (in.kind == ir::InvokeKind::Direct) op = 0x70;
                else if (in.kind == ir::InvokeKind::Interface) op = 0x72;
                int argc = std::min(5, in.arg_count);
                push(static_cast<uint16_t>(op | ((in.dst >= 0 ? in.dst : 0) << 8) | (argc << 12)));
                push(static_cast<uint16_t>(idx & 0xffff));
                uint16_t last = 0;
                for (int i = 0; i < argc; ++i) {
                    last |= static_cast<uint16_t>((in.src.size() > static_cast<size_t>(i)
                                                   ? (in.src[i] & 0xf) : 0) << (4 * i));
                }
                push(last);
                break;
            }
            case ir::Op::Goto: {
                int32_t d = branch_delta;
                if (d >= -8 && d <= 7) {
                    push(static_cast<uint16_t>(0x28 | ((d & 0xf) << 8)));
                } else if (d >= -32768 && d <= 32767) {
                    push(0x2a);
                    push(static_cast<uint16_t>(d & 0xffff));
                } else {
                    push(0x2b);
                    push(static_cast<uint16_t>(d & 0xffff));
                    push(static_cast<uint16_t>((static_cast<uint32_t>(d) >> 16) & 0xffff));
                }
                break;
            }
            case ir::Op::IfBranch: {
                int a = in.src.empty() ? 0 : in.src[0];
                if (in.str == "ifnez") {
                    push(static_cast<uint16_t>(0x39 | (a << 8)));
                } else {
                    push(static_cast<uint16_t>(0x38 | (a << 8)));
                }
                int32_t d = branch_delta;
                push(static_cast<uint16_t>(d & 0xffff));
                break;
            }
            case ir::Op::Return:
                if (in.src.empty()) {
                    push(0x000e);
                } else {
                    push(static_cast<uint16_t>(0x0f | ((in.src[0] & 0xff) << 8)));
                }
                break;
            case ir::Op::Throw:
                push(static_cast<uint16_t>(0x27 | ((in.src.empty() ? 0 : (in.src[0] & 0xff)) << 8)));
                break;
        }
        return u;
    }

    static size_t ins_paren(const std::string& s, size_t from) {
        return s.find('(', from);
    }
};

uint32_t sha1Rol(uint32_t v, int n) { return (v << n) | (v >> (32 - n)); }

}  // namespace

uint32_t adler32(const uint8_t* data, size_t len) {
    uint32_t a = 1, b = 0;
    for (size_t i = 0; i < len; ++i) {
        a = (a + data[i]) % 65521;
        b = (b + a) % 65521;
    }
    return (b << 16) | a;
}

void sha1(const uint8_t* data, size_t len, uint8_t out[20]) {
    uint32_t h[5] = {0x67452301u, 0xefcdab89u, 0x98badcfeu, 0x10325476u, 0xc3d2e1f0u};
    size_t bit_len = len * 8;
    size_t padded_len = ((len + 9 + 63) / 64) * 64;
    std::vector<uint8_t> buf(padded_len, 0);
    std::memcpy(buf.data(), data, len);
    buf[len] = 0x80;
    for (int i = 0; i < 8; ++i) {
        buf[padded_len - 1 - static_cast<size_t>(i)] =
            static_cast<uint8_t>((bit_len >> (8 * i)) & 0xff);
    }
    for (size_t chunk = 0; chunk < padded_len; chunk += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; ++i) {
            size_t o = chunk + static_cast<size_t>(i) * 4;
            w[i] = (static_cast<uint32_t>(buf[o]) << 24)
                 | (static_cast<uint32_t>(buf[o + 1]) << 16)
                 | (static_cast<uint32_t>(buf[o + 2]) << 8)
                 | static_cast<uint32_t>(buf[o + 3]);
        }
        for (int i = 16; i < 80; ++i) {
            w[i] = sha1Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; ++i) {
            uint32_t f, k;
            if (i < 20) { f = (b & c) | ((~b) & d); k = 0x5a827999u; }
            else if (i < 40) { f = b ^ c ^ d; k = 0x6ed9eba1u; }
            else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8f1bbcdcu; }
            else { f = b ^ c ^ d; k = 0xca62c1d6u; }
            uint32_t tmp = sha1Rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = sha1Rol(b, 30); b = a; a = tmp;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    for (int i = 0; i < 5; ++i) {
        out[4 * i] = static_cast<uint8_t>((h[i] >> 24) & 0xff);
        out[4 * i + 1] = static_cast<uint8_t>((h[i] >> 16) & 0xff);
        out[4 * i + 2] = static_cast<uint8_t>((h[i] >> 8) & 0xff);
        out[4 * i + 3] = static_cast<uint8_t>(h[i] & 0xff);
    }
}

bool writeDex(const ir::Module& module, const CompileOptions& options,
              DiagnosticEngine& diag) {
    if (module.classes.empty()) {
        diag.error("<dex>", 1, 1, "DEX_EMPTY", "no classes to serialize");
        return false;
    }
    Builder b(module);
    b.collect();

    // Build identifier lookup tables in canonical order.
    std::vector<std::string> strings(b.string_set.begin(), b.string_set.end());
    std::vector<std::string> types(b.type_set.begin(), b.type_set.end());
    std::vector<ProtoKey> protos(b.proto_set.begin(), b.proto_set.end());
    std::vector<FieldKey> fields(b.field_set.begin(), b.field_set.end());
    std::vector<MethodKey> methods(b.method_set.begin(), b.method_set.end());

    std::unordered_map<std::string, uint32_t> str_idx;
    for (size_t i = 0; i < strings.size(); ++i) str_idx[strings[i]] = static_cast<uint32_t>(i);
    std::unordered_map<std::string, uint32_t> typ_idx;
    for (size_t i = 0; i < types.size(); ++i) typ_idx[types[i]] = static_cast<uint32_t>(i);
    std::map<ProtoKey, uint32_t> pro_idx;
    for (size_t i = 0; i < protos.size(); ++i) pro_idx[protos[i]] = static_cast<uint32_t>(i);
    std::map<FieldKey, uint32_t> fld_idx;
    for (size_t i = 0; i < fields.size(); ++i) fld_idx[fields[i]] = static_cast<uint32_t>(i);
    std::map<MethodKey, uint32_t> mth_idx;
    for (size_t i = 0; i < methods.size(); ++i) mth_idx[methods[i]] = static_cast<uint32_t>(i);

    auto getStr = [&](const std::string& s) {
        auto it = str_idx.find(s);
        return it == str_idx.end() ? 0xffffffffu : it->second;
    };
    auto getType = [&](const std::string& t) {
        auto it = typ_idx.find(t);
        return it == typ_idx.end() ? 0xffffffffu : it->second;
    };
    auto getProtoIdx = [&](const ProtoKey& p) {
        auto it = pro_idx.find(p);
        return it == pro_idx.end() ? 0 : it->second;
    };
    auto getFieldIdx = [&](const FieldKey& f) {
        auto it = fld_idx.find(f);
        return it == fld_idx.end() ? 0xffffffffu : it->second;
    };
    auto getMethodIdx = [&](const MethodKey& m) {
        auto it = mth_idx.find(m);
        return it == mth_idx.end() ? 0xffffffffu : it->second;
    };

    // Resolve Builder indices against canonical tables.
    for (auto& kv : b.string_idx) kv.second = getStr(kv.first);
    for (auto& kv : b.type_idx) kv.second = getType(kv.first);
    for (auto& kv : b.proto_idx) kv.second = getProtoIdx(kv.first);
    for (auto& kv : b.field_idx) kv.second = getFieldIdx(kv.first);
    for (auto& kv : b.method_idx) kv.second = getMethodIdx(kv.first);

    // Encode code items for all functions.
    std::vector<CodeItem> code_items;
    std::map<const ir::Function*, uint32_t> code_offsets;
    for (const auto& c : module.classes) {
        for (const auto& fn : c.methods) {
            CodeItem item;
            item.ins_size = static_cast<uint16_t>(fn.locals.size());
            int max_out = 0;
            for (const auto& in : fn.code) {
                if (in.op == ir::Op::Invoke) {
                    max_out = std::max(max_out, in.arg_count);
                }
            }
            item.outs_size = static_cast<uint16_t>(max_out);
            item.registers = static_cast<uint16_t>(
                std::max<int>(fn.reg_count + max_out, item.ins_size));
            if (item.registers == 0) item.registers = 1;

            std::vector<std::vector<uint16_t>> encoded(fn.code.size());
            std::vector<uint32_t> offsets(fn.code.size() + 1, 0);
            for (size_t i = 0; i < fn.code.size(); ++i) {
                encoded[i] = b.encode(fn.code[i], 0);
                offsets[i + 1] = offsets[i] + static_cast<uint32_t>(encoded[i].size() * 2);
            }
            for (size_t i = 0; i < fn.code.size(); ++i) {
                int32_t delta = 0;
                if (fn.code[i].target >= 0 &&
                    static_cast<size_t>(fn.code[i].target) <= fn.code.size()) {
                    delta = static_cast<int32_t>(offsets[fn.code[i].target]) -
                            static_cast<int32_t>(offsets[i]);
                }
                encoded[i] = b.encode(fn.code[i], delta);
                item.insns.insert(item.insns.end(), encoded[i].begin(), encoded[i].end());
            }
            code_offsets[&fn] = static_cast<uint32_t>(code_items.size());
            code_items.push_back(std::move(item));
        }
    }

    // Build class_def entries.
    std::vector<EncodedClass> classes;
    for (const auto& c : module.classes) {
        EncodedClass ec;
        ec.class_idx = getType(typeDescriptor(c.binary_name));
        ec.access_flags = c.access_flags;
        ec.super_idx = c.super_name.empty() ? 0xffffffffu : getType(typeDescriptor(c.super_name));
        for (const auto& iface : c.interfaces) ec.interfaces.push_back(getType(typeDescriptor(iface)));
        ec.source_idx = getStr(c.source_file);
        for (const auto& f : c.fields) {
            uint32_t fi = getFieldIdx({typeDescriptor(f.owner), f.name, descriptorOf(f.type)});
            if (f.is_static()) ec.static_fields.push_back({fi, f.access_flags});
            else ec.instance_fields.push_back({fi, f.access_flags});
        }
        std::sort(ec.static_fields.begin(), ec.static_fields.end());
        std::sort(ec.instance_fields.begin(), ec.instance_fields.end());
        for (const auto& fn : c.methods) {
            std::string ret = parseDescriptorReturn(fn.descriptor);
            auto params = parseDescriptorParams(fn.descriptor);
            uint32_t mi = getMethodIdx({typeDescriptor(fn.owner), fn.name, ret, params});
            EncodedMethod em;
            em.method_idx = mi;
            em.access_flags = fn.access_flags;
            em.code_off = code_offsets[&fn];  // index into code_items, replaced later
            if (fn.isStatic() || fn.name == "<init>" || fn.name == "<clinit>" ||
                (fn.access_flags & 0x0002) != 0) {
                ec.direct_methods.push_back(em);
            } else {
                ec.virtual_methods.push_back(em);
            }
        }
        std::sort(ec.direct_methods.begin(), ec.direct_methods.end(),
                  [](const EncodedMethod& a, const EncodedMethod& z) { return a.method_idx < z.method_idx; });
        std::sort(ec.virtual_methods.begin(), ec.virtual_methods.end(),
                  [](const EncodedMethod& a, const EncodedMethod& z) { return a.method_idx < z.method_idx; });
        classes.push_back(std::move(ec));
    }
    std::sort(classes.begin(), classes.end(),
              [](const EncodedClass& a, const EncodedClass& z) { return a.class_idx < z.class_idx; });

    // --- Layout ---
    const char* version = "037";
    if (options.min_api >= 35) version = "041";
    else if (options.min_api >= 28) version = "039";
    else if (options.min_api >= 26) version = "038";
    const bool is_v41 = std::strcmp(version, "041") == 0;
    const uint32_t HEADER_SIZE = is_v41 ? 0x78 : 0x70;
    std::vector<uint8_t> out(HEADER_SIZE, 0);
    auto align4 = [](std::vector<uint8_t>& buf) {
        while (buf.size() % 4) buf.push_back(0);
    };

    const uint32_t string_ids_off = static_cast<uint32_t>(out.size());
    for (const auto& s : strings) {
        uint32_t data_off = 0;  // filled in below
        putU32(out, data_off);
    }
    const uint32_t type_ids_off = static_cast<uint32_t>(out.size());
    for (const auto& t : types) putU32(out, getStr(t));

    const uint32_t proto_ids_off = static_cast<uint32_t>(out.size());
    for (const auto& p : protos) {
        putU32(out, getStr(shortyOf(p.ret, p.params)));
        putU32(out, getType(p.ret));
        putU32(out, 0);  // parameters_off filled below
    }

    const uint32_t field_ids_off = static_cast<uint32_t>(out.size());
    for (const auto& f : fields) {
        putU16(out, static_cast<uint16_t>(getType(f.cls)));
        putU16(out, static_cast<uint16_t>(getType(f.type)));
        putU32(out, getStr(f.name));
    }

    const uint32_t method_ids_off = static_cast<uint32_t>(out.size());
    for (const auto& m : methods) {
        ProtoKey pk{m.ret, m.params};
        putU16(out, static_cast<uint16_t>(getType(m.cls)));
        putU16(out, static_cast<uint16_t>(getProtoIdx(pk)));
        putU32(out, getStr(m.name));
    }

    const uint32_t class_defs_off = static_cast<uint32_t>(out.size());
    for (const auto& c : classes) {
        putU32(out, c.class_idx);
        putU32(out, c.access_flags);
        putU32(out, c.super_idx);
        putU32(out, 0);            // interfaces_off
        putU32(out, c.source_idx); // source_file_idx
        putU32(out, 0);            // annotations_off
        putU32(out, 0);            // class_data_off
        putU32(out, 0);            // static_values_off
    }

    // String data items
    std::vector<uint32_t> string_data_offs;
    for (const auto& s : strings) {
        align4(out);
        string_data_offs.push_back(static_cast<uint32_t>(out.size()));
        putUleb(out, utf16Length(s));
        auto bytes = mutf8(s);
        out.insert(out.end(), bytes.begin(), bytes.end());
        out.push_back(0);
    }
    for (size_t i = 0; i < strings.size(); ++i) {
        std::memcpy(out.data() + string_ids_off + 4 * i,
                    &string_data_offs[i], 4);
    }

    // Type lists for protos with parameters
    std::vector<std::pair<uint32_t, uint32_t>> proto_params_offs;
    for (size_t i = 0; i < protos.size(); ++i) {
        const auto& params = protos[i].params;
        if (params.empty()) {
            proto_params_offs.push_back({static_cast<uint32_t>(i), 0});
            continue;
        }
        align4(out);
        uint32_t off = static_cast<uint32_t>(out.size());
        putU32(out, static_cast<uint32_t>(params.size()));
        for (const auto& p : params) putU16(out, static_cast<uint16_t>(getType(p)));
        proto_params_offs.push_back({static_cast<uint32_t>(i), off});
    }
    for (const auto& kv : proto_params_offs) {
        std::memcpy(out.data() + proto_ids_off + 12 * kv.first + 8, &kv.second, 4);
    }

    // Interface type lists
    std::vector<uint32_t> iface_list_offs;
    for (size_t ci = 0; ci < classes.size(); ++ci) {
        if (classes[ci].interfaces.empty()) continue;
        align4(out);
        uint32_t off = static_cast<uint32_t>(out.size());
        putU32(out, static_cast<uint32_t>(classes[ci].interfaces.size()));
        for (uint32_t t : classes[ci].interfaces) putU16(out, static_cast<uint16_t>(t));
        std::memcpy(out.data() + class_defs_off + 32 * ci + 12, &off, 4);
        iface_list_offs.push_back(off);
    }

    // Code items
    for (size_t i = 0; i < code_items.size(); ++i) {
        align4(out);
        code_items[i].offset = static_cast<uint32_t>(out.size());
        putU16(out, code_items[i].registers);
        putU16(out, code_items[i].ins_size);
        putU16(out, code_items[i].outs_size);
        putU16(out, 0);  // tries_size
        putU32(out, 0);  // debug_info_off
        putU32(out, static_cast<uint32_t>(code_items[i].insns.size()));
        for (uint16_t w : code_items[i].insns) putU16(out, w);
    }
    for (auto& c : classes) {
        for (auto& m : c.direct_methods) {
            if (m.code_off < code_items.size()) m.code_off = code_items[m.code_off].offset;
            else m.code_off = 0;
        }
        for (auto& m : c.virtual_methods) {
            if (m.code_off < code_items.size()) m.code_off = code_items[m.code_off].offset;
            else m.code_off = 0;
        }
    }

    // Class data items
    std::vector<uint32_t> class_data_offs;
    for (const auto& c : classes) {
        align4(out);
        class_data_offs.push_back(static_cast<uint32_t>(out.size()));
        putUleb(out, static_cast<uint32_t>(c.static_fields.size()));
        putUleb(out, static_cast<uint32_t>(c.instance_fields.size()));
        putUleb(out, static_cast<uint32_t>(c.direct_methods.size()));
        putUleb(out, static_cast<uint32_t>(c.virtual_methods.size()));
        uint32_t prev = 0;
        for (const auto& f : c.static_fields) {
            putUleb(out, f.first - prev); prev = f.first;
            putUleb(out, f.second);
        }
        prev = 0;
        for (const auto& f : c.instance_fields) {
            putUleb(out, f.first - prev); prev = f.first;
            putUleb(out, f.second);
        }
        prev = 0;
        for (const auto& m : c.direct_methods) {
            putUleb(out, m.method_idx - prev); prev = m.method_idx;
            putUleb(out, m.access_flags);
            putUleb(out, m.code_off);
        }
        prev = 0;
        for (const auto& m : c.virtual_methods) {
            putUleb(out, m.method_idx - prev); prev = m.method_idx;
            putUleb(out, m.access_flags);
            putUleb(out, m.code_off);
        }
    }
    for (size_t i = 0; i < classes.size(); ++i) {
        std::memcpy(out.data() + class_defs_off + 32 * i + 24,
                    &class_data_offs[i], 4);
    }

    // Map list
    align4(out);
    const uint32_t map_off = static_cast<uint32_t>(out.size());
    struct MapEntry { uint16_t type; uint32_t size; uint32_t offset; };
    std::vector<MapEntry> map;
    map.push_back({0x0000, 1, 0});
    if (!strings.empty()) map.push_back({0x0001, static_cast<uint32_t>(strings.size()), string_ids_off});
    if (!types.empty()) map.push_back({0x0002, static_cast<uint32_t>(types.size()), type_ids_off});
    if (!protos.empty()) map.push_back({0x0003, static_cast<uint32_t>(protos.size()), proto_ids_off});
    if (!fields.empty()) map.push_back({0x0004, static_cast<uint32_t>(fields.size()), field_ids_off});
    if (!methods.empty()) map.push_back({0x0005, static_cast<uint32_t>(methods.size()), method_ids_off});
    map.push_back({0x0006, static_cast<uint32_t>(classes.size()), class_defs_off});
    map.push_back({0x1000, 1, map_off});
    for (uint32_t off : string_data_offs) map.push_back({0x2002, 1, off});
    for (const auto& kv : proto_params_offs) {
        if (kv.second) map.push_back({0x1001, 1, kv.second});
    }
    for (uint32_t off : iface_list_offs) map.push_back({0x1001, 1, off});
    for (const auto& item : code_items) map.push_back({0x2001, 1, item.offset});
    for (uint32_t off : class_data_offs) map.push_back({0x2000, 1, off});
    std::sort(map.begin(), map.end(), [](const MapEntry& a, const MapEntry& z) {
        return a.offset < z.offset;
    });
    putU32(out, static_cast<uint32_t>(map.size()));
    for (const auto& e : map) {
        putU16(out, e.type);
        putU16(out, 0);
        putU32(out, e.size);
        putU32(out, e.offset);
    }

    // Header
    std::memcpy(out.data(), "dex\n", 4);
    std::memcpy(out.data() + 4, version, 3);
    out[7] = 0;
    putU32_at(out, 32, static_cast<uint32_t>(out.size()));
    putU32_at(out, 36, HEADER_SIZE);
    putU32_at(out, 40, 0x12345678u);
    putU32_at(out, 52, map_off);
    putU32_at(out, 56, static_cast<uint32_t>(strings.size()));
    putU32_at(out, 60, string_ids_off);
    putU32_at(out, 64, static_cast<uint32_t>(types.size()));
    putU32_at(out, 68, type_ids_off);
    putU32_at(out, 72, static_cast<uint32_t>(protos.size()));
    putU32_at(out, 76, proto_ids_off);
    putU32_at(out, 80, static_cast<uint32_t>(fields.size()));
    putU32_at(out, 84, field_ids_off);
    putU32_at(out, 88, static_cast<uint32_t>(methods.size()));
    putU32_at(out, 92, method_ids_off);
    putU32_at(out, 96, static_cast<uint32_t>(classes.size()));
    putU32_at(out, 100, class_defs_off);
    if (is_v41) {
        // DEX 041 container format: data_size/data_off are unused, and
        // container_size/header_offset follow at 112/116.
        putU32_at(out, 112, static_cast<uint32_t>(out.size()));
        putU32_at(out, 116, 0);
    } else if (!string_data_offs.empty()) {
        putU32_at(out, 104, static_cast<uint32_t>(out.size() - string_data_offs.front()));
        putU32_at(out, 108, string_data_offs.front());
    }

    uint8_t sig[20];
    sha1(out.data() + 32, out.size() - 32, sig);
    std::memcpy(out.data() + 12, sig, 20);
    uint32_t checksum = adler32(out.data() + 12, out.size() - 12);
    putU32_at(out, 8, checksum);

    std::string path = options.output_dir.empty() ? "classes.dex" : options.output_dir + "/classes.dex";
    std::ofstream file(path, std::ios::binary);
    if (!file) {
        diag.error(path, 1, 1, "DEX_IO", "cannot write DEX output");
        return false;
    }
    file.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    if (!file) {
        diag.error(path, 1, 1, "DEX_IO", "failed writing DEX bytes");
        return false;
    }
    return true;
}

}  // namespace dex
}  // namespace cj2d
