#!/usr/bin/env python3
"""CI Job A helper: compile shared fixtures with the official javac + d8 pipeline.

Runs exclusively inside GitHub Actions (requires JDK 17 and Android build-tools).
Never invoked locally.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path
from typing import Any, Dict, List


def run(cmd: List[str], log_path: Path) -> Dict[str, Any]:
    proc = subprocess.run(cmd, capture_output=True, text=True)
    log_path.write_text("$ " + " ".join(cmd) + "\n\nSTDOUT:\n" + proc.stdout + "\nSTDERR:\n" + proc.stderr)
    return {
        "command": cmd,
        "returncode": proc.returncode,
        "stdout": proc.stdout,
        "stderr": proc.stderr,
    }


def main() -> int:
    ap = argparse.ArgumentParser(description="Reference javac + d8 compilation")
    ap.add_argument("--manifest", required=True, type=Path)
    ap.add_argument("--android-jar", required=True, type=Path)
    ap.add_argument("--d8", required=True, type=Path)
    ap.add_argument("--dexdump", type=Path)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args()

    manifest = json.loads(args.manifest.read_text())
    defaults = manifest.get("defaults", {})
    javac_flags = defaults.get("javac_flags", [])
    results: Dict[str, Any] = {}
    failed = False

    for group in manifest["groups"]:
        name = group["name"]
        gdir = args.out / name
        classes_dir = gdir / "classes"
        dex_dir = gdir / "dex"
        classes_dir.mkdir(parents=True, exist_ok=True)
        dex_dir.mkdir(parents=True, exist_ok=True)
        cp = ":".join([str(args.android_jar), *defaults.get("classpath", []), *group.get("classpath", [])])
        class_files = sorted(classes_dir.rglob("*.class"))
        effective_flags = [f for f in javac_flags
                           if f != "-parameters" or group["release"] >= 8]
        javac_cmd = [
            "javac", "--release", str(group["release"]),
            "-g", *effective_flags, "-cp", cp, "-d", str(classes_dir),
            *group["sources"],
        ]
        j = run(javac_cmd, gdir / "javac.log")
        if j["returncode"] != 0:
            print(f"FAIL {name}: javac failed", file=sys.stderr)
            print(j["stderr"], file=sys.stderr)
            failed = True
            results[name] = {"javac": j}
            continue
        class_files = sorted(classes_dir.rglob("*.class"))
        d8_cmd = [
            str(args.d8), "--min-api", str(group.get("min_api", defaults.get("min_api", 24))),
            "--lib", str(args.android_jar),
            *defaults.get("d8_flags", []), *group.get("d8_flags", []),
            "--output", str(dex_dir), *[str(f) for f in class_files],
        ]
        d = run(d8_cmd, gdir / "d8.log")
        if d["returncode"] != 0:
            print(f"FAIL {name}: d8 failed", file=sys.stderr)
            print(d["stderr"], file=sys.stderr)
            failed = True
        dex_hashes = {}
        for dex in sorted(dex_dir.glob("*.dex")):
            dex_hashes[dex.name] = hashlib.sha256(dex.read_bytes()).hexdigest()
            if args.dexdump:
                dump = run([str(args.dexdump), "-d", str(dex)], gdir / f"dexdump-{dex.name}.txt")
                if dump["returncode"] != 0:
                    failed = True
        results[name] = {
            "javac": j, "d8": d, "class_count": len(class_files),
            "dex_sha256": dex_hashes,
            "expected_classes": group.get("expected_classes", []),
        }
        print(f"REFERENCE {name}: {len(class_files)} classes, {len(dex_hashes)} dex files")

    (args.out / "reference-log.json").write_text(json.dumps(results, indent=2))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
