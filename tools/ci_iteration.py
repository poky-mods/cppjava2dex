#!/usr/bin/env python3
"""Toolchain-independent static checks for the repository.

Safe to run locally: performs no compilation, no downloads, no JDK/Gradle/NDK
invocation. Used by `.github/workflows/static-checks.yml` and for local review.
"""
from __future__ import annotations

import argparse
import ast
import json
import re
import sys
from pathlib import Path
from typing import List

ROOT = Path(__file__).resolve().parent.parent
REQUIRED_DOCS = [f"docs/{i:02d}-{name}.md" for i, name in enumerate([
    "research", "architecture", "pipeline", "dependencies", "dex-strategy",
    "jni-design", "incremental-strategy", "lsp-design",
    "ci-differential-strategy", "roadmap",
], start=1)] + ["AGENTS.md", "README.md", "LICENSE", "THIRD_PARTY_NOTICES.md"]


def check_docs(errors: List[str]) -> None:
    for rel in REQUIRED_DOCS:
        p = ROOT / rel
        if not p.is_file() or p.stat().st_size < 100:
            errors.append(f"missing or too short documentation: {rel}")
    agents = (ROOT / "AGENTS.md").read_text()
    for phrase in ("Never install a JDK locally", "GitHub Actions", "Never attempt local compilation"):
        if phrase not in agents:
            errors.append(f"AGENTS.md missing mandatory restriction phrase: {phrase!r}")


def check_manifest(errors: List[str]) -> dict:
    path = ROOT / "tests/fixtures/manifest.json"
    try:
        manifest = json.loads(path.read_text())
    except (OSError, json.JSONDecodeError) as e:
        errors.append(f"invalid manifest.json: {e}")
        return {}
    if manifest.get("schema_version") != 1:
        errors.append("manifest schema_version must be 1")
    groups = manifest.get("groups", [])
    if not groups:
        errors.append("manifest has no compilation groups")
    names = set()
    for g in groups:
        name = g.get("name")
        if not name or name in names:
            errors.append(f"duplicate or missing group name: {name}")
        names.add(name)
        if g.get("release") not in (7, 8, 11, 17):
            errors.append(f"group {name}: unsupported release {g.get('release')}")
        if not isinstance(g.get("min_api"), int) or g["min_api"] < 21:
            errors.append(f"group {name}: invalid min_api")
        for src in g.get("sources", []):
            p = ROOT / src
            if not p.is_file():
                errors.append(f"group {name}: missing source {src}")
            else:
                check_java_sanity(p, errors)
        expected = g.get("expected_classes", [])
        if not expected:
            errors.append(f"group {name}: no expected_classes")
        entry = g.get("runtime_entry")
        if entry and entry not in expected:
            errors.append(f"group {name}: runtime_entry {entry} not in expected_classes")
    for ng in manifest.get("negative_groups", []):
        for src in ng.get("sources", []):
            if not (ROOT / src).is_file():
                errors.append(f"negative group: missing source {src}")
        expected_diags = {d["file"] for d in ng.get("expected_diagnostics", [])}
        for src in ng.get("sources", []):
            if src not in expected_diags:
                errors.append(f"negative group: no expected diagnostic for {src}")
    return manifest


def check_java_sanity(path: Path, errors: List[str]) -> None:
    text = path.read_text()
    m = re.search(r"^package\s+([\w.]+)\s*;", text, re.M)
    if not m:
        errors.append(f"{path}: missing package declaration")
        return
    # Fixtures are organized by language level, not package directory; ensure
    # every file in a directory declares the same valid package instead.
    siblings = [p for p in path.parent.glob("*.java")]
    sibling_packages = {re.search(r"^package\s+([\w.]+)\s*;", p.read_text(), re.M).group(1)
                        for p in siblings if re.search(r"^package\s+([\w.]+)\s*;", p.read_text(), re.M)}
    if len(sibling_packages) != 1:
        errors.append(f"{path.parent}: inconsistent package declarations {sibling_packages}")
    # Lightweight delimiter balance check (strips comments and string/char literals)
    stripped = re.sub(r"//[^\n]*|/\*.*?\*/|\"(?:\\.|[^\"\\])*\"|'(?:\\.|[^'\\])*'",
                      "", text, flags=re.S)
    for open_ch, close_ch in (("{", "}"), ("(", ")"), ("[", "]")):
        if stripped.count(open_ch) != stripped.count(close_ch):
            errors.append(f"{path}: unbalanced {open_ch}{close_ch}")
            break


def check_python(errors: List[str]) -> int:
    count = 0
    for p in sorted((ROOT / "tools").glob("*.py")):
        count += 1
        try:
            ast.parse(p.read_text(), filename=str(p))
        except SyntaxError as e:
            errors.append(f"{p}: Python syntax error: {e}")
    return count


def check_workflows(errors: List[str]) -> int:
    workflows = sorted((ROOT / ".github/workflows").glob("*.yml"))
    if not workflows:
        errors.append("no GitHub Actions workflows found")
    try:
        import yaml  # type: ignore
    except ImportError:
        yaml = None
    for wf in workflows:
        text = wf.read_text()
        if yaml:
            try:
                data = yaml.safe_load(text)
                if not isinstance(data, dict) or "jobs" not in data:
                    errors.append(f"{wf}: invalid workflow structure")
            except Exception as e:
                errors.append(f"{wf}: YAML parse error: {e}")
        for m in re.finditer(r"python3\s+(tools/[\w/.-]+\.py)", text):
            if not (ROOT / m.group(1)).is_file():
                errors.append(f"{wf}: references missing tool {m.group(1)}")
        if "android-actions/setup-android" in text or re.search(r"\bsdkmanager\b", text):
            errors.append(f"{wf}: use the preinstalled runner Android SDK, not setup-android/sdkmanager")
        if re.search(r"apt-get\s+install\b.*\b(cmake|ninja-build|g\+\+-13)\b", text):
            errors.append(f"{wf}: use the preinstalled runner C++ toolchain, not apt-get install")
    return len(workflows)


def check_cmake(errors: List[str]) -> None:
    root_cmake = (ROOT / "CMakeLists.txt").read_text()
    for m in re.finditer(r"include\(([^)]+)\)", root_cmake):
        rel = m.group(1)
        if "/" in rel or rel.endswith(".cmake"):
            if not (ROOT / rel).is_file():
                errors.append(f"CMakeLists.txt: missing include {rel}")
    if "add_subdirectory(native)" not in root_cmake:
        errors.append("CMakeLists.txt: missing native subdirectory")


def main() -> int:
    ap = argparse.ArgumentParser(description="Toolchain-independent static checks")
    ap.add_argument("--check", action="store_true", help="Run all checks (default)")
    args = ap.parse_args()
    errors: List[str] = []
    check_docs(errors)
    manifest = check_manifest(errors)
    py_count = check_python(errors)
    wf_count = check_workflows(errors)
    check_cmake(errors)
    print(f"Static checks: {len(REQUIRED_DOCS)} docs, "
          f"{len(manifest.get('groups', []))} fixture groups, "
          f"{py_count} Python tools, {wf_count} workflows")
    if errors:
        print(f"FAILED ({len(errors)} issues):", file=sys.stderr)
        for e in errors:
            print(f"  - {e}", file=sys.stderr)
        return 1
    print("PASS: all static checks succeeded")
    return 0


if __name__ == "__main__":
    sys.exit(main())
