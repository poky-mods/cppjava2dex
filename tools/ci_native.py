#!/usr/bin/env python3
"""CI Job B helper: run the native C++ compiler on identical shared fixtures."""
from __future__ import annotations

import argparse
import hashlib
import json
import subprocess
import sys
from pathlib import Path
from typing import Any, Dict, List


def main() -> int:
    ap = argparse.ArgumentParser(description="Native C++ compiler fixture run")
    ap.add_argument("--compiler", required=True, type=Path)
    ap.add_argument("--manifest", required=True, type=Path)
    ap.add_argument("--android-jar", type=Path)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args()

    manifest = json.loads(args.manifest.read_text())
    results: Dict[str, Any] = {}
    failed = False
    for group in manifest["groups"]:
        name = group["name"]
        gdir = args.out / name
        gdir.mkdir(parents=True, exist_ok=True)
        cmd = [
            str(args.compiler), "compile",
            "--manifest", str(args.manifest),
            "--group", name,
            "--output", str(gdir),
            "--emit-dex",
        ]
        if args.android_jar:
            cmd += ["--android-jar", str(args.android_jar)]
        proc = subprocess.run(cmd, capture_output=True, text=True)
        (gdir / "compiler.log").write_text(
            "$ " + " ".join(cmd) + "\n\nSTDOUT:\n" + proc.stdout + "\nSTDERR:\n" + proc.stderr
        )
        dex_hashes = {}
        for dex in sorted(gdir.rglob("*.dex")):
            dex_hashes[str(dex.relative_to(gdir))] = hashlib.sha256(dex.read_bytes()).hexdigest()
        results[name] = {
            "command": cmd, "returncode": proc.returncode,
            "stdout": proc.stdout, "stderr": proc.stderr,
            "dex_sha256": dex_hashes,
        }
        if proc.returncode != 0:
            failed = True
            print(f"FAIL {name}: native compiler exited {proc.returncode}", file=sys.stderr)
            print(proc.stderr[-3000:], file=sys.stderr)
        else:
            print(f"NATIVE {name}: {len(dex_hashes)} dex files")
    (args.out / "native-log.json").write_text(json.dumps(results, indent=2))
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
