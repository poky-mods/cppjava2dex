#!/usr/bin/env python3
"""Structural verifier for DEX files (PyDex-backed, toolchain-independent).

DEX parsing, header/section/map integrity, checksum and SHA-1 validation and
bytecode decoding come from PyDex (pure Python, MIT-licensed, pinned release
v1.1.0): https://github.com/poky-mods/pydex.

On top of the PyDex object model this module enforces the project's own
structural rules: canonical identifier ordering, access-flag validity, member
ownership, register limits and try/catch handler invariants.

Install the pinned PyDex wheel with ``python3 tools/install_pydex.py``.
"""
from __future__ import annotations

import argparse
import json
import sys
from typing import Any, Dict, List, Optional

try:
    from pydex import DexError, DexFile
except ImportError as exc:  # pragma: no cover - environment guard
    raise SystemExit(
        "PyDex is required for the DEX checks (pinned release v1.1.0).\n"
        "Install it with: python3 tools/install_pydex.py\n"
        f"Import error: {exc}"
    )

# Access flags (DEX / JVM)
ACC_PUBLIC = 0x0001
ACC_PRIVATE = 0x0002
ACC_PROTECTED = 0x0004
ACC_STATIC = 0x0008
ACC_FINAL = 0x0010
ACC_SYNCHRONIZED = 0x0020
ACC_VOLATILE = 0x0040
ACC_BRIDGE = 0x0040
ACC_TRANSIENT = 0x0080
ACC_VARARGS = 0x0080
ACC_NATIVE = 0x0100
ACC_INTERFACE = 0x0200
ACC_ABSTRACT = 0x0400
ACC_STRICT = 0x0800
ACC_SYNTHETIC = 0x1000
ACC_ANNOTATION = 0x2000
ACC_ENUM = 0x4000
ACC_CONSTRUCTOR = 0x10000
ACC_DECLARED_SYNCHRONIZED = 0x20000

CLASS_ACCESS_FLAGS = (
    ACC_PUBLIC | ACC_FINAL | ACC_INTERFACE | ACC_ABSTRACT | ACC_SYNTHETIC
    | ACC_ANNOTATION | ACC_ENUM
)
FIELD_ACCESS_FLAGS = (
    ACC_PUBLIC | ACC_PRIVATE | ACC_PROTECTED | ACC_STATIC | ACC_FINAL | ACC_VOLATILE
    | ACC_TRANSIENT | ACC_SYNTHETIC | ACC_ENUM
)
METHOD_ACCESS_FLAGS = (
    ACC_PUBLIC | ACC_PRIVATE | ACC_PROTECTED | ACC_STATIC | ACC_FINAL
    | ACC_SYNCHRONIZED | ACC_BRIDGE | ACC_VARARGS | ACC_NATIVE | ACC_ABSTRACT
    | ACC_STRICT | ACC_SYNTHETIC | ACC_CONSTRUCTOR | ACC_DECLARED_SYNCHRONIZED
)

#: map_list section name -> header count field. PyDex warns about absent map
#: entries; a section with a zero count legitimately has no map entry.
_MAP_SECTION_COUNTS = {
    "string_id_item": "string_ids_size",
    "type_id_item": "type_ids_size",
    "proto_id_item": "proto_ids_size",
    "field_id_item": "field_ids_size",
    "method_id_item": "method_ids_size",
    "class_def_item": "class_defs_size",
}

#: map item types the DEX format requires to be 4-byte aligned (string data,
#: class_data, debug info, annotation items and encoded arrays are byte aligned).
_ALIGNED_MAP_TYPES = {
    0x0000,  # header_item
    0x0001,  # string_id_item
    0x0002,  # type_id_item
    0x0003,  # proto_id_item
    0x0004,  # field_id_item
    0x0005,  # method_id_item
    0x0006,  # class_def_item
    0x0007,  # call_site_id_item
    0x0008,  # method_handle_item
    0x1000,  # map_list
    0x1001,  # type_list
    0x1002,  # annotation_set_ref_list
    0x1003,  # annotation_set_item
    0x2001,  # code_item
    0x2006,  # annotations_directory_item
    0xF000,  # hiddenapi_class_data_item
}


def _classify(message: str) -> str:
    """Map a PyDex issue message onto a stable report code."""
    m = message.lower()
    if "checksum" in m:
        return "CHECKSUM"
    if "sha-1" in m or "signature" in m:
        return "SIGNATURE"
    if "endian" in m:
        return "ENDIAN"
    if "header_size" in m or "file_size" in m:
        return "HEADER_SIZE"
    if "data section" in m:
        return "DATA_BOUNDS"
    if "not 4 byte aligned" in m or "not 4-byte aligned" in m:
        return "ALIGNMENT"
    if "constant pool" in m:
        return "POOL"
    if "map_list" in m or "map_item" in m:
        return "MAP"
    if "not sorted by index" in m:
        return "FIELD_ORDER" if "field" in m else "METHOD_ORDER"
    if "extends past" in m or "outside the file" in m or "outside the container" in m:
        return "TABLE_BOUNDS"
    if "bad code item" in m or "cannot decode bytecode" in m:
        return "CODE"
    if "payload reference" in m or "branch at" in m:
        return "BRANCH_TARGET"
    if "try block" in m:
        return "TRY_RANGE"
    if "class_def" in m:
        return "CLASS_DEF"
    return "PYDEX"


def _is_absent_section_warning(message: str, header: Any) -> bool:
    prefix = "map_list is missing "
    if not message.startswith(prefix):
        return False
    section = message[len(prefix):].strip()
    attr = _MAP_SECTION_COUNTS.get(section)
    return bool(attr) and getattr(header, attr, None) == 0


def _check_identifier_order(dex: DexFile, err: Any) -> None:
    """Canonical ordering of string/type/proto/field/method ids."""
    strings = [dex.strings.get(i) for i in range(len(dex.strings))]
    for i in range(1, len(strings)):
        if strings[i] <= strings[i - 1]:
            err("STRING_ORDER",
                f"string_ids[{i}]={strings[i]!r} not strictly greater than {strings[i-1]!r}")
            break
    string_index = {s: i for i, s in enumerate(strings)}

    types = [dex.types.get(i) for i in range(len(dex.types))]
    for i in range(1, len(types)):
        if types[i] <= types[i - 1]:
            err("TYPE_ORDER", f"type_ids[{i}]={types[i]!r} not strictly sorted by descriptor")
            break
    type_index = {t: i for i, t in enumerate(types)}

    proto_keys = []
    protos = {}
    for i in range(len(dex.protos)):
        proto = dex.protos.get(i)
        protos[proto.descriptor] = i
        proto_keys.append((
            type_index.get(proto.return_type, -1),
            tuple(type_index.get(t, -1) for t in proto.parameters),
        ))
    for i in range(1, len(proto_keys)):
        if proto_keys[i] <= proto_keys[i - 1]:
            err("PROTO_ORDER", f"proto_ids[{i}] not strictly greater than [{i-1}]")
            break

    field_keys = [
        (type_index.get(f.class_type, -1), string_index.get(f.name, -1), type_index.get(f.type, -1))
        for f in dex.fields
    ]
    for i in range(1, len(field_keys)):
        if field_keys[i] <= field_keys[i - 1]:
            err("FIELD_ORDER", f"field_ids[{i}] not strictly greater than [{i-1}]")
            break

    method_keys = [
        (type_index.get(m.class_type, -1), string_index.get(m.name, -1),
         protos.get(m.proto.descriptor, -1))
        for m in dex.methods
    ]
    for i in range(1, len(method_keys)):
        if method_keys[i] <= method_keys[i - 1]:
            err("METHOD_ORDER", f"method_ids[{i}] not strictly greater than [{i-1}]")
            break


def _verify_code(dex: DexFile, cls: Any, method: Any, code: Any, err: Any) -> None:
    where = f"{cls.class_type}.{method.name}{method.proto.descriptor}"
    if code.ins_size > code.registers_size:
        err("REGISTERS", f"{where}: ins_size {code.ins_size} > registers_size {code.registers_size}")
    if code.outs_size > code.registers_size:
        err("REGISTERS", f"{where}: outs_size {code.outs_size} > registers_size {code.registers_size}")
    if code.registers_size > 0xFFFF:
        err("REGISTERS", f"{where}: registers_size exceeds 65535")
    if code.insns_size == 0:
        err("CODE_EMPTY", f"{where}: code_off set but insns_size is 0")
    try:
        impl = method.implementation()
    except Exception:  # noqa: BLE001 - PyDex verify() already reported decode failures
        return
    if impl is None:
        return
    boundaries = {ins.address for ins in impl.instructions}
    try:
        type_set = set(dex.types)
    except DexError:
        type_set = set()
    prev_end = 0
    for block in impl.try_blocks:
        start, end = block.start_address, block.end_address
        if start < prev_end:
            err("TRY_OVERLAP", f"{where}: overlapping/out-of-order try blocks")
        if end > code.insns_size:
            err("TRY_RANGE", f"{where}: try range exceeds insns_size")
        prev_end = max(prev_end, end)
        for handler in block.handlers:
            if handler.exception_type is not None and type_set and handler.exception_type not in type_set:
                err("HANDLER_TYPE",
                    f"{where}: handler type {handler.exception_type} not in the type pool")
            target = handler.handler_label.address
            if target not in boundaries:
                err("HANDLER_TARGET", f"{where}: handler addr {target} is not an instruction")


def verify_dex(dex: DexFile) -> List[Dict[str, Any]]:
    """Return a list of issues (severity, code, message[, offset])."""
    issues: List[Dict[str, Any]] = []

    def add(severity: str, code: str, message: str, offset: Optional[int] = None) -> None:
        item: Dict[str, Any] = {"severity": severity, "code": code, "message": message}
        if offset is not None:
            item["offset"] = offset
        issues.append(item)

    def err(code: str, message: str) -> None:
        add("error", code, message)

    header = dex.header
    size = len(dex.data)

    # PyDex integrity pass: header layout, checksum, SHA-1, pool bounds,
    # map/header consistency, class-data sorting, bytecode decoding, branch
    # targets and try-block bounds.
    for issue in dex.verify(deep=True):
        if issue.severity == "warning" and _is_absent_section_warning(issue.message, header):
            continue
        add(issue.severity, _classify(issue.message), issue.message, issue.offset)

    if header.link_size and header.link_off + header.link_size > size:
        err("LINK_BOUNDS", "link section extends past EOF")
    if header.data_off + header.data_size > size:
        err("DATA_BOUNDS", "data section extends past EOF")

    # Canonical identifier table ordering
    try:
        _check_identifier_order(dex, err)
    except (DexError, IndexError):
        pass  # an unreadable pool entry is already reported by PyDex's verify()

    # Map list ordering and alignment
    try:
        map_items = dex.map_items
    except DexError:
        map_items = []
    prev_off = -1
    for item in map_items:
        if item.offset and item.type in _ALIGNED_MAP_TYPES and item.offset % 4:
            err("MAP_ALIGNMENT", f"map item {item.name} offset {item.offset} unaligned")
        if item.offset < prev_off:
            err("MAP_ORDER", f"map items not sorted by offset at {item.name}")
        prev_off = item.offset
        if item.offset > size:
            err("MAP_BOUNDS", f"map item {item.name} offset {item.offset} past EOF")

    # Class definitions, members and code items
    try:
        classes = dex.classes
    except DexError:
        classes = []
    class_indices = [c.class_idx for c in classes]
    for cls in classes:
        name = cls.class_type
        flags = cls.access_flags
        if flags & ~CLASS_ACCESS_FLAGS:
            err("CLASS_FLAGS", f"{name}: invalid access flags 0x{flags:08x}")
        if (flags & ACC_INTERFACE) and (flags & ACC_FINAL):
            err("CLASS_FLAGS", f"{name}: interface cannot be final")
        if cls.superclass == name:
            err("CLASS_SUPER", f"{name}: class is its own superclass")
        if cls.superclass is not None and cls.superclass.startswith("["):
            err("CLASS_SUPER", f"{name}: superclass is an array type")
        for f in cls.static_fields + cls.instance_fields:
            if f.class_type != name:
                err("FIELD_OWNER", f"{name}.{f.name}: field_id class mismatch")
            if f.access_flags & ~FIELD_ACCESS_FLAGS:
                err("FIELD_FLAGS", f"{name}.{f.name}: invalid flags 0x{f.access_flags:08x}")
        for methods in (cls.direct_methods, cls.virtual_methods):
            for m in methods:
                if m.class_type != name:
                    err("METHOD_OWNER", f"{name}.{m.name}: method_id class mismatch")
                if m.access_flags & ~METHOD_ACCESS_FLAGS:
                    err("METHOD_FLAGS", f"{name}.{m.name}: invalid flags 0x{m.access_flags:08x}")
                if not m.code_off:
                    continue
                if m.code_off % 4:
                    err("CODE_ALIGNMENT", f"{name}.{m.name}: code_off not 4-byte aligned")
                try:
                    code = m.code_item()
                except DexError:
                    continue  # PyDex verify() reported the bad code_item
                if code is None:
                    continue
                if code.debug_info_off and code.debug_info_off >= size:
                    err("DEBUG_INFO", f"{name}.{m.name}: debug_info_off out of bounds")
                _verify_code(dex, cls, m, code, err)
    # DEX does not require class_defs to be sorted by type index (d8 emits them
    # in class-hierarchy order), but each class may only be defined once.
    if len(set(class_indices)) != len(class_indices):
        err("CLASS_DUPLICATE", "duplicate class_idx in class_defs")

    return issues


def _instruction_count(dex: DexFile) -> int:
    total = 0
    try:
        classes = dex.classes
    except DexError:
        return 0
    for cls in classes:
        for method in cls.methods:
            try:
                impl = method.implementation()
            except Exception:  # noqa: BLE001 - undecodable code is reported separately
                continue
            if impl is not None:
                total += len(impl.instructions)
    return total


def dex_summary(dex: DexFile) -> Dict[str, Any]:
    """Summary dictionary compatible with the differential report schema."""
    counts = dex.summary()
    return {
        "name": counts["name"],
        "version": dex.header.version_string,
        "file_size": counts["file_size"],
        "checksum_ok": dex.checksum_ok(),
        "signature_ok": dex.signature_ok(),
        "strings": counts["strings"],
        "types": counts["types"],
        "protos": counts["protos"],
        "fields": counts["fields"],
        "methods": counts["methods"],
        "classes": counts["classes"],
        "map_items": len(dex.map_items),
        "instructions": _instruction_count(dex),
    }


def _build_self_test_dex() -> bytes:
    """Build a tiny valid DEX with PyDex's builder for the self-test."""
    import pydex

    builder = pydex.DexBuilder()
    cls = builder.get_or_add_class(
        "LTest;", access_flags=ACC_PUBLIC, superclass="Ljava/lang/Object;", source_file="Test.java"
    )
    cls.add_field("COUNT", "I", access_flags=0x0019,
                  static_value=pydex.PrimitiveValue.int(7))
    ctor = cls.add_method("<init>", "V", (), access_flags=0x10001)
    ctor.set_body([pydex.Instruction.of("return-void")], register_count=1)
    run = cls.add_method("run", "I", (), access_flags=0x0009)
    run.set_body([pydex.Instruction.of("const/16", A=0, lit=7),
                  pydex.Instruction.of("return", A=0)], register_count=1)
    return builder.to_bytes()


def self_test() -> int:
    import hashlib
    import struct
    import zlib

    blob = _build_self_test_dex()
    dex = DexFile.from_bytes(blob, "<self-test>")
    issues = verify_dex(dex)
    errors = [i for i in issues if i["severity"] == "error"]
    assert not errors, errors
    summary = dex_summary(dex)
    assert summary["classes"] == 1 and summary["methods"] == 2, summary
    cls = dex.get_class("LTest;")
    assert cls is not None and cls.find_method("<init>") is not None

    # corrupted checksum must be detected
    broken = bytearray(blob)
    broken[8] ^= 0xFF
    codes = {i["code"] for i in verify_dex(DexFile.from_bytes(bytes(broken), "<bad-checksum>"))
             if i["severity"] == "error"}
    assert "CHECKSUM" in codes, codes

    # undecodable opcode must be detected (with valid checksum/signature)
    ctor = cls.find_method("<init>")
    code_off = ctor.code_item().offset
    broken = bytearray(blob)
    broken[code_off + 16] = 0x3E
    broken[12:32] = hashlib.sha1(bytes(broken[32:])).digest()
    struct.pack_into("<I", broken, 8, zlib.adler32(bytes(broken[12:])) & 0xFFFFFFFF)
    codes = {i["code"] for i in verify_dex(DexFile.from_bytes(bytes(broken), "<bad-opcode>"))
             if i["severity"] == "error"}
    assert "CODE" in codes, codes

    print(f"self-test OK: {len(blob)} bytes, {summary['classes']} class, "
          f"{summary['methods']} methods, {summary['instructions']} instructions")
    return 0


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Verify DEX structural validity (PyDex-backed)")
    ap.add_argument("files", nargs="*", help="DEX files to verify")
    ap.add_argument("--json", action="store_true", help="Emit JSON report")
    ap.add_argument("--self-test", action="store_true", help="Run the PyDex-backed self-test")
    args = ap.parse_args(argv)
    if args.self_test:
        return self_test()
    if not args.files:
        ap.error("provide at least one DEX file (or --self-test)")
    results = []
    fatal = False
    for path in args.files:
        try:
            dex = DexFile.from_file(path)
            issues = verify_dex(dex)
            summary = dex_summary(dex)
        except (DexError, OSError, ValueError) as e:
            fatal = True
            results.append({"file": path, "error": str(e), "issues": []})
            continue
        if any(i["severity"] == "error" for i in issues):
            fatal = True
        results.append({"file": path, "summary": summary, "issues": issues})
    if args.json:
        print(json.dumps(results, indent=2))
    else:
        for r in results:
            if "error" in r:
                print(f"FAIL {r['file']}: {r['error']}")
                continue
            errs = [i for i in r["issues"] if i["severity"] == "error"]
            warns = [i for i in r["issues"] if i["severity"] == "warning"]
            status = "PASS" if not errs else "FAIL"
            print(f"{status} {r['file']}: {r['summary']['classes']} classes, "
                  f"{r['summary']['instructions']} insns, {len(errs)} errors, {len(warns)} warnings")
            for i in r["issues"]:
                print(f"  [{i['severity'].upper()}] {i['code']}: {i['message']}")
    return 1 if fatal else 0


if __name__ == "__main__":
    sys.exit(main())
