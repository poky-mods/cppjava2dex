#!/usr/bin/env python3
"""CI Job C orchestrator: verify both DEX sets, then run differential analysis."""
from __future__ import annotations

import argparse
import json
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent


def main() -> int:
    ap = argparse.ArgumentParser(description="Run DEX verification and differential analysis")
    ap.add_argument("--reference", required=True, type=Path)
    ap.add_argument("--native", required=True, type=Path)
    ap.add_argument("--manifest", type=Path)
    ap.add_argument("--out", required=True, type=Path)
    args = ap.parse_args()

    args.out.mkdir(parents=True, exist_ok=True)
    ref_dex = sorted(args.reference.rglob("*.dex"))
    nat_dex = sorted(args.native.rglob("*.dex"))
    if not ref_dex or not nat_dex:
        print(f"ERROR: missing DEX artifacts (reference={len(ref_dex)}, native={len(nat_dex)})",
              file=sys.stderr)
        return 2

    verify_cmd = [sys.executable, str(ROOT / "verify_dex.py"), "--json",
                  *[str(p) for p in ref_dex + nat_dex]]
    verify_proc = subprocess.run(verify_cmd, capture_output=True, text=True)
    (args.out / "verification.json").write_text(verify_proc.stdout or verify_proc.stderr)
    if verify_proc.returncode != 0:
        print("DEX verification FAILED — see verification.json")
        print(verify_proc.stdout[-4000:])
        print(verify_proc.stderr[-2000:])

    diff_cmd = [sys.executable, str(ROOT / "diff_dex.py"),
                "--reference", str(args.reference), "--native", str(args.native),
                "--out", str(args.out)]
    if args.manifest:
        diff_cmd += ["--manifest", str(args.manifest)]
    diff_proc = subprocess.run(diff_cmd, capture_output=True, text=True)
    print(diff_proc.stdout.strip())
    if diff_proc.stderr.strip():
        print(diff_proc.stderr.strip(), file=sys.stderr)
    return 1 if (verify_proc.returncode != 0 or diff_proc.returncode != 0) else 0


if __name__ == "__main__":
    sys.exit(main())
