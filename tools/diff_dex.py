#!/usr/bin/env python3
"""Differential analyzer for reference vs. native DEX outputs (PyDex-backed).

Compares binary layout, identifier tables, class/method/field sets, access
flags, descriptors, annotations, instructions, register allocation, exception
handlers, debug metadata and manifest expectations. Every difference is
classified as BLOCKING, ORDERING, OPTIMIZATION or EXPECTED_SYNTHETIC.

The DEX object model and bytecode decoding come from PyDex (pure Python,
MIT-licensed, pinned release v1.1.0): https://github.com/poky-mods/pydex.
Install it with ``python3 tools/install_pydex.py``.
"""
from __future__ import annotations

import argparse
import csv
import hashlib
import json
import sys
from dataclasses import dataclass, field
from pathlib import Path
from typing import Any, Dict, List, Optional, Tuple

try:
    from pydex import DexError, DexFile, java_to_descriptor
except ImportError as exc:  # pragma: no cover - environment guard
    raise SystemExit(
        "PyDex is required for the DEX checks (pinned release v1.1.0).\n"
        "Install it with: python3 tools/install_pydex.py\n"
        f"Import error: {exc}"
    )

sys.path.insert(0, str(Path(__file__).resolve().parent))
from verify_dex import dex_summary, verify_dex  # noqa: E402

BLOCKING = "BLOCKING"
ORDERING = "ORDERING"
OPTIMIZATION = "OPTIMIZATION"
EXPECTED_SYNTHETIC = "EXPECTED_SYNTHETIC"


@dataclass
class Difference:
    category: str
    severity: str
    location: str
    reference: Any
    native: Any
    message: str
    classification: str = BLOCKING

    def as_dict(self) -> Dict[str, Any]:
        return {
            "category": self.category,
            "severity": self.severity,
            "location": self.location,
            "reference": self.reference,
            "native": self.native,
            "message": self.message,
            "classification": self.classification,
        }


@dataclass
class Report:
    pairs: List[Dict[str, Any]] = field(default_factory=list)
    differences: List[Difference] = field(default_factory=list)
    verification: Dict[str, Any] = field(default_factory=dict)
    manifest_checks: List[Dict[str, Any]] = field(default_factory=list)

    def add(self, d: Difference) -> None:
        self.differences.append(d)

    def counts(self) -> Dict[str, int]:
        out: Dict[str, int] = {}
        for d in self.differences:
            out[d.classification] = out.get(d.classification, 0) + 1
        return out

    def blocking_count(self) -> int:
        return sum(1 for d in self.differences if d.classification == BLOCKING)

    def to_dict(self) -> Dict[str, Any]:
        return {
            "summary": {
                "pairs": len(self.pairs),
                "differences": len(self.differences),
                "blocking": self.blocking_count(),
                "by_classification": self.counts(),
                "byte_identical": all(p["binary"]["identical"] for p in self.pairs) and bool(self.pairs),
            },
            "verification": self.verification,
            "manifest_checks": self.manifest_checks,
            "pairs": self.pairs,
            "differences": [d.as_dict() for d in self.differences],
        }


# ----------------------------------------------------------------------
# PyDex model -> comparable views
# ----------------------------------------------------------------------
@dataclass
class FieldView:
    name: str
    type_name: str
    access_flags: int
    static_value: Any = None
    annotations: List[Dict[str, Any]] = field(default_factory=list)


@dataclass
class InstructionView:
    mnemonic: str
    raw_hex: str


@dataclass
class MethodView:
    name: str
    proto: str
    access_flags: int
    registers_size: int = 0
    ins_size: int = 0
    outs_size: int = 0
    tries_size: int = 0
    debug_info_off: int = 0
    instructions: List[InstructionView] = field(default_factory=list)
    tries: List[Any] = field(default_factory=list)
    annotations: List[Dict[str, Any]] = field(default_factory=list)


def _value_to_json(value: Any) -> Any:
    """Convert a PyDex encoded value to a stable JSON-friendly value."""
    kind = type(value).__name__
    if kind == "PrimitiveValue":
        return value.value
    if kind in ("StringValue", "TypeValue"):
        return value.value
    if kind in ("FieldValue", "MethodValue", "EnumValue"):
        return value.value.descriptor
    if kind == "MethodTypeValue":
        return value.value.descriptor
    if kind == "MethodHandleValue":
        handle = value.value
        return f"{handle.handle_type}:{handle.name}"
    if kind == "ArrayValue":
        return [_value_to_json(v) for v in value.values]
    if kind == "AnnotationValue":
        return _annotation_dict(value.value)
    return str(value)


def _annotation_dict(annotation: Any) -> Dict[str, Any]:
    return {
        "type": annotation.type,
        "visibility": annotation.visibility_name,
        "elements": {e.name: _value_to_json(e.value) for e in annotation.elements},
    }


def _annotation_list(annotation_set: Any) -> List[Dict[str, Any]]:
    if not annotation_set:
        return []
    return [_annotation_dict(a) for a in annotation_set.annotations]


def _class_metadata(cls: Any) -> Dict[str, Any]:
    return {
        "access_flags": cls.access_flags,
        "super_name": cls.superclass,
        "interfaces": list(cls.interfaces),
        "source_file": cls.source_file,
        "annotations": _annotation_list(cls.class_annotations()),
    }


def _field_views(cls: Any) -> List[FieldView]:
    try:
        static_values = list(cls.static_values)
    except DexError:
        static_values = []
    views: List[FieldView] = []
    for index, f in enumerate(cls.static_fields):
        value = _value_to_json(static_values[index]) if index < len(static_values) else None
        views.append(FieldView(
            name=f.name, type_name=f.type, access_flags=f.access_flags,
            static_value=value,
            annotations=_annotation_list(cls.field_annotations(f)),
        ))
    for f in cls.instance_fields:
        views.append(FieldView(
            name=f.name, type_name=f.type, access_flags=f.access_flags,
            annotations=_annotation_list(cls.field_annotations(f)),
        ))
    return views


def _method_views(cls: Any) -> List[MethodView]:
    views: List[MethodView] = []
    for method in cls.methods:
        view = MethodView(
            name=method.name,
            proto=method.proto.descriptor,
            access_flags=method.access_flags,
            annotations=_annotation_list(cls.method_annotations(method)),
        )
        if method.code_off:
            code = None
            try:
                code = method.code_item()
            except DexError:
                code = None
            if code is not None:
                view.registers_size = code.registers_size
                view.ins_size = code.ins_size
                view.outs_size = code.outs_size
                view.tries_size = code.tries_size
                view.debug_info_off = code.debug_info_off
                view.tries = list(code.tries)
                try:
                    impl = method.implementation()
                except Exception:  # noqa: BLE001 - undecodable code is reported by verification
                    impl = None
                if impl is not None:
                    view.instructions = [
                        InstructionView(
                            mnemonic=ins.name,
                            raw_hex=ins.raw.hex() if ins.raw is not None else "",
                        )
                        for ins in impl.instructions
                    ]
        views.append(view)
    return views


def dex_files(root: Path) -> Dict[str, Path]:
    if not root.exists():
        return {}
    return {str(p.relative_to(root)): p for p in sorted(root.rglob("*.dex"))}


def is_synthetic_helper(name: str) -> bool:
    return any(tok in name for tok in (
        "$$ExternalSynthetic", "-$$Lambda", "$$Lambda$", "$$ExternalSyntheticLambda",
    ))


def method_key(m: Any) -> Tuple[str, str]:
    return (m.name, m.proto)


def field_key(f: Any) -> Tuple[str, str]:
    return (f.name, f.type_name)


def first_diff_offset(a: bytes, b: bytes) -> Optional[int]:
    limit = min(len(a), len(b))
    for i in range(limit):
        if a[i] != b[i]:
            return i
    return None if len(a) == len(b) else limit


def diff_region(off: int, size: int) -> str:
    if off < 0x70:
        return "header"
    if off < size:
        return "identifier_tables"
    return "data"


def compare_pair(ref_path: Path, nat_path: Path, label: str, report: Report) -> Dict[str, Any]:
    ref_bytes = ref_path.read_bytes()
    nat_bytes = nat_path.read_bytes()
    off = first_diff_offset(ref_bytes, nat_bytes)
    binary = {
        "reference_sha256": hashlib.sha256(ref_bytes).hexdigest(),
        "native_sha256": hashlib.sha256(nat_bytes).hexdigest(),
        "reference_size": len(ref_bytes),
        "native_size": len(nat_bytes),
        "identical": ref_bytes == nat_bytes,
        "first_diff_offset": off,
        "first_diff_region": diff_region(off, len(ref_bytes)) if off is not None else None,
    }
    if off is not None:
        report.add(Difference(
            "binary", "info", f"{label}@0x{off:x}",
            binary["reference_sha256"][:16], binary["native_sha256"][:16],
            f"First differing byte at offset 0x{off:x} ({binary['first_diff_region']})",
            ORDERING if off < 0x70 else OPTIMIZATION,
        ))

    ref = DexFile.from_bytes(ref_bytes, str(ref_path))
    nat = DexFile.from_bytes(nat_bytes, str(nat_path))
    ref_issues = verify_dex(ref)
    nat_issues = verify_dex(nat)
    for side, issues in (("reference", ref_issues), ("native", nat_issues)):
        for i in issues:
            if i["severity"] == "error":
                report.add(Difference(
                    "verification", "error", f"{label}:{side}", i["code"], None,
                    i["message"], BLOCKING,
                ))

    # Header counts
    for field_name in ("string_ids_size", "type_ids_size", "proto_ids_size",
                       "field_ids_size", "method_ids_size", "class_defs_size"):
        rv, nv = getattr(ref.header, field_name), getattr(nat.header, field_name)
        if rv != nv:
            report.add(Difference(
                "header", "warning", f"{label}:{field_name}", rv, nv,
                f"{field_name} differs ({rv} vs {nv})",
                ORDERING if field_name in ("string_ids_size", "type_ids_size", "proto_ids_size") else BLOCKING,
            ))

    # Identifier sets
    for kind, rset, nset in (
        ("strings", set(ref.strings), set(nat.strings)),
        ("types", set(ref.types), set(nat.types)),
        ("protos", {(p.return_type, tuple(p.parameters)) for p in ref.protos},
         {(p.return_type, tuple(p.parameters)) for p in nat.protos}),
        ("fields", {(f.class_type, f.name, f.type) for f in ref.fields},
         {(f.class_type, f.name, f.type) for f in nat.fields}),
        ("methods", {(m.class_type, m.name, m.proto.descriptor) for m in ref.methods},
         {(m.class_type, m.name, m.proto.descriptor) for m in nat.methods}),
    ):
        for item in sorted(rset - nset):
            cls = EXPECTED_SYNTHETIC if is_synthetic_helper(str(item)) else BLOCKING
            report.add(Difference("ids", "warning", f"{label}:{kind}", str(item), None,
                                  f"missing in native {kind} id", cls))
        for item in sorted(nset - rset):
            cls = EXPECTED_SYNTHETIC if is_synthetic_helper(str(item)) else BLOCKING
            report.add(Difference("ids", "warning", f"{label}:{kind}", None, str(item),
                                  f"extra in native {kind} id", cls))

    # Class-level comparison
    rclasses = {c.class_type: c for c in ref.classes}
    nclasses = {c.class_type: c for c in nat.classes}
    for name in sorted(set(rclasses) - set(nclasses)):
        cls = EXPECTED_SYNTHETIC if is_synthetic_helper(name) else BLOCKING
        report.add(Difference("class_set", "error", f"{label}:{name}", name, None,
                              "class missing from native DEX", cls))
    for name in sorted(set(nclasses) - set(rclasses)):
        cls = EXPECTED_SYNTHETIC if is_synthetic_helper(name) else BLOCKING
        report.add(Difference("class_set", "error", f"{label}:{name}", None, name,
                              "extra class in native DEX", cls))

    for name in sorted(set(rclasses) & set(nclasses)):
        rmeta = _class_metadata(rclasses[name])
        nmeta = _class_metadata(nclasses[name])
        for attr in ("access_flags", "super_name", "interfaces", "source_file", "annotations"):
            rv, nv = rmeta[attr], nmeta[attr]
            if rv != nv:
                report.add(Difference("class_metadata", "error", f"{label}:{name}:{attr}",
                                      rv, nv, f"class {attr} differs", BLOCKING))
        _compare_members(report, label, name, "field",
                         {field_key(f): f for f in _field_views(rclasses[name])},
                         {field_key(f): f for f in _field_views(nclasses[name])})
        _compare_members(report, label, name, "method",
                         {method_key(m): m for m in _method_views(rclasses[name])},
                         {method_key(m): m for m in _method_views(nclasses[name])},
                         compare_code=True)

    return {
        "label": label,
        "reference": str(ref_path),
        "native": str(nat_path),
        "binary": binary,
        "reference_summary": dex_summary(ref),
        "native_summary": dex_summary(nat),
    }


def _compare_members(report: Report, label: str, cls: str, kind: str,
                     rmap: Dict[Any, Any], nmap: Dict[Any, Any],
                     compare_code: bool = False) -> None:
    for key in sorted(set(rmap) - set(nmap)):
        report.add(Difference("member_set", "error", f"{label}:{cls}:{kind}:{key}",
                              str(key), None, f"missing {kind} in native DEX", BLOCKING))
    for key in sorted(set(nmap) - set(rmap)):
        report.add(Difference("member_set", "error", f"{label}:{cls}:{kind}:{key}",
                              None, str(key), f"extra {kind} in native DEX", BLOCKING))
    for key in sorted(set(rmap) & set(nmap)):
        r, n = rmap[key], nmap[key]
        loc = f"{label}:{cls}:{kind}:{key}"
        if r.access_flags != n.access_flags:
            report.add(Difference("access_flags", "error", loc,
                                  f"0x{r.access_flags:08x}", f"0x{n.access_flags:08x}",
                                  f"{kind} access flags differ", BLOCKING))
        if kind == "field" and r.static_value != n.static_value:
            report.add(Difference("static_value", "error", loc,
                                  r.static_value, n.static_value,
                                  "static field value differs", BLOCKING))
        if r.annotations != n.annotations:
            report.add(Difference("annotations", "error", loc,
                                  r.annotations, n.annotations,
                                  "annotations differ", BLOCKING))
        if compare_code:
            for attr in ("registers_size", "ins_size", "outs_size", "tries_size"):
                rv, nv = getattr(r, attr), getattr(n, attr)
                if rv != nv:
                    report.add(Difference("code_metadata", "warning", f"{loc}:{attr}",
                                          rv, nv, f"{attr} differs",
                                          OPTIMIZATION if attr == "registers_size" else BLOCKING))
            rop = [i.mnemonic for i in r.instructions]
            nop = [i.mnemonic for i in n.instructions]
            if rop != nop:
                report.add(Difference("instructions", "warning", f"{loc}:opcodes",
                                      rop, nop, "instruction opcode sequence differs", OPTIMIZATION))
            rhex = [i.raw_hex for i in r.instructions]
            nhex = [i.raw_hex for i in n.instructions]
            if rhex != nhex:
                report.add(Difference("instructions", "info", f"{loc}:raw",
                                      len(rhex), len(nhex),
                                      "raw instruction encodings differ", OPTIMIZATION))
            if len(r.tries) != len(n.tries):
                report.add(Difference("exception_table", "error", f"{loc}:tries",
                                      len(r.tries), len(n.tries),
                                      "exception handler table differs", BLOCKING))
            if (r.debug_info_off != 0) != (n.debug_info_off != 0):
                report.add(Difference("debug_info", "warning", f"{loc}:debug",
                                      r.debug_info_off != 0, n.debug_info_off != 0,
                                      "debug info presence differs", ORDERING))


def check_manifest(report: Report, manifest_path: Path, ref_root: Path, nat_root: Path) -> None:
    manifest = json.loads(manifest_path.read_text())
    for group in manifest.get("groups", []):
        name = group["name"]
        expected = {java_to_descriptor(c) for c in group.get("expected_classes", [])}
        for side, root in (("reference", ref_root), ("native", nat_root)):
            dex_path = root / name / "classes.dex"
            if not dex_path.exists():
                report.manifest_checks.append({
                    "group": name, "side": side, "status": "MISSING_DEX",
                    "missing_expected_classes": sorted(expected),
                })
                report.add(Difference("manifest", "error", f"{name}:{side}",
                                      "classes.dex", None, "expected DEX missing", BLOCKING))
                continue
            try:
                parsed = DexFile.from_bytes(dex_path.read_bytes(), str(dex_path))
                classes = {c.class_type for c in parsed.classes}
            except (DexError, OSError) as e:
                report.manifest_checks.append({"group": name, "side": side, "status": "INVALID_DEX", "error": str(e)})
                continue
            missing = sorted(expected - classes)
            report.manifest_checks.append({
                "group": name, "side": side, "status": "OK" if not missing else "MISSING_CLASSES",
                "expected": len(expected), "found": len(classes & expected),
                "missing_expected_classes": missing,
            })
            if missing:
                report.add(Difference("manifest", "error", f"{name}:{side}",
                                      sorted(expected), sorted(classes),
                                      f"{len(missing)} expected classes missing: {', '.join(missing[:5])}",
                                      BLOCKING))


def render_markdown(report: Report) -> str:
    s = report.to_dict()
    lines = [
        "# Differential Report — Reference vs. Native C++",
        "",
        f"- DEX pairs compared: **{s['summary']['pairs']}**",
        f"- Total differences: **{s['summary']['differences']}**",
        f"- Blocking differences: **{s['summary']['blocking']}**",
        f"- Byte-identical: **{s['summary']['byte_identical']}**",
        "",
        "## Classification counts",
        "",
        "| Classification | Count |",
        "|---|---:|",
    ]
    for k, v in sorted(s["summary"]["by_classification"].items()):
        lines.append(f"| {k} | {v} |")
    lines += ["", "## Per-pair binary comparison", "",
              "| Pair | Reference size | Native size | Identical | First diff |",
              "|---|---:|---:|---|---|"]
    for p in s["pairs"]:
        b = p["binary"]
        lines.append(f"| {p['label']} | {b['reference_size']} | {b['native_size']} | "
                     f"{b['identical']} | {b['first_diff_region'] or '-'} |")
    lines += ["", "## Manifest expectations", "",
              "| Group | Side | Status | Expected | Found |", "|---|---|---|---:|---:|"]
    for m in s["manifest_checks"]:
        lines.append(f"| {m['group']} | {m['side']} | {m['status']} | "
                     f"{m.get('expected', '-')} | {m.get('found', '-')} |")
    lines += ["", "## Differences (first 200)", "",
              "| Classification | Category | Location | Message |", "|---|---|---|---|"]
    for d in s["differences"][:200]:
        msg = str(d["message"]).replace("|", "\\|")
        lines.append(f"| {d['classification']} | {d['category']} | {d['location']} | {msg} |")
    return "\n".join(lines) + "\n"


def main(argv: Optional[List[str]] = None) -> int:
    ap = argparse.ArgumentParser(description="Differential DEX analysis")
    ap.add_argument("--reference", required=True, type=Path)
    ap.add_argument("--native", required=True, type=Path)
    ap.add_argument("--manifest", type=Path)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args(argv)

    report = Report()
    ref_map = dex_files(args.reference)
    nat_map = dex_files(args.native)
    for rel in sorted(set(ref_map) & set(nat_map)):
        report.pairs.append(compare_pair(ref_map[rel], nat_map[rel], rel, report))
    for rel in sorted(set(ref_map) - set(nat_map)):
        report.add(Difference("pair_set", "error", rel, rel, None,
                              "reference DEX has no native counterpart", BLOCKING))
    for rel in sorted(set(nat_map) - set(ref_map)):
        report.add(Difference("pair_set", "error", rel, None, rel,
                              "native DEX has no reference counterpart", BLOCKING))
    if args.manifest and args.manifest.exists():
        check_manifest(report, args.manifest, args.reference, args.native)

    args.out.mkdir(parents=True, exist_ok=True)
    (args.out / "differential-report.json").write_text(json.dumps(report.to_dict(), indent=2))
    (args.out / "summary.md").write_text(render_markdown(report))
    with (args.out / "discrepancies.csv").open("w", newline="") as f:
        w = csv.DictWriter(f, fieldnames=["classification", "category", "location", "message"])
        w.writeheader()
        for d in report.differences:
            w.writerow({"classification": d.classification, "category": d.category,
                        "location": d.location, "message": d.message})
    print(f"DEX pairs: {len(report.pairs)}; differences: {len(report.differences)}; "
          f"blocking: {report.blocking_count()}")
    return 1 if report.blocking_count() else 0


if __name__ == "__main__":
    sys.exit(main())
