#!/usr/bin/env python3
"""Milestone 1 CI helper: fixture-driven frontend and diagnostic validation."""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path
from typing import Any, Dict, List


def run_check(cmd: List[str], log: Path) -> Dict[str, Any]:
    proc = subprocess.run(cmd, capture_output=True, text=True)
    log.parent.mkdir(parents=True, exist_ok=True)
    log.write_text("$ " + " ".join(cmd) + "\n\nSTDOUT:\n" + proc.stdout + "\nSTDERR:\n" + proc.stderr)
    try:
        data = json.loads(proc.stdout)
    except json.JSONDecodeError:
        data = {"diagnostics": [], "parse_error": proc.stderr or proc.stdout}
    data["returncode"] = proc.returncode
    return data


def main() -> int:
    ap = argparse.ArgumentParser(description="Fixture-driven C++ frontend checks")
    ap.add_argument("--compiler", required=True, type=Path)
    ap.add_argument("--manifest", required=True, type=Path)
    ap.add_argument("--android-jar", type=Path)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args()
    manifest = json.loads(args.manifest.read_text())
    failed = False
    summary: List[str] = ["# Frontend Validation", ""]

    for group in manifest["groups"]:
        cmd = [str(args.compiler), "check", "--manifest", str(args.manifest),
               "--group", group["name"], "--json"]
        if args.android_jar:
            cmd += ["--android-jar", str(args.android_jar)]
        data = run_check(cmd, args.out / group["name"] / "check.log")
        errors = [d for d in data.get("diagnostics", [])
                  if str(d.get("severity", "")).lower() in ("error", "fatal")]
        ok = data["returncode"] == 0 and not errors and "parse_error" not in data
        summary.append(f"- **{group['name']}**: {'PASS' if ok else 'FAIL'} "
                       f"({len(errors)} errors)")
        if not ok:
            failed = True
            print(f"FAIL {group['name']}: {errors or data.get('parse_error')}", file=sys.stderr)

    for ng in manifest.get("negative_groups", []):
        cmd = [str(args.compiler), "check", "--files", *ng["sources"], "--json"]
        data = run_check(cmd, args.out / ng["name"] / "check.log")
        codes = {d.get("code") for d in data.get("diagnostics", [])}
        for expected in ng.get("expected_diagnostics", []):
            if expected["code"] not in codes:
                failed = True
                print(f"FAIL {ng['name']}: expected diagnostic {expected['code']} "
                      f"for {expected['file']}, got {sorted(codes)}", file=sys.stderr)
        summary.append(f"- **{ng['name']}**: {'PASS' if not failed else 'CHECK'}"
                       f" (codes: {', '.join(sorted(c for c in codes if c))})")

    (args.out / "summary.md").write_text("\n".join(summary) + "\n")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
