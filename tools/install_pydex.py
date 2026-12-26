#!/usr/bin/env python3
"""Install the pinned PyDex release used by the DEX checks (CI and local).

PyDex is the pure-Python DEX/APK toolkit (standard library only, MIT licensed)
that backs ``tools/verify_dex.py`` and ``tools/diff_dex.py``:
https://github.com/poky-mods/pydex

The release wheel is pinned here by version and SHA-256 so CI runs and local
runs use byte-identical code. Requires network access; run it only where that
is allowed (the GitHub Actions check jobs, or an opted-in local environment).
"""
from __future__ import annotations

import argparse
import hashlib
import site
import subprocess
import sys
import tempfile
import urllib.request
import zipfile
from pathlib import Path

PYDEX_VERSION = "1.1.0"
PYDEX_WHEEL_NAME = f"pydex-{PYDEX_VERSION}-py3-none-any.whl"
PYDEX_WHEEL_URL = (
    f"https://github.com/poky-mods/pydex/releases/download/v{PYDEX_VERSION}/{PYDEX_WHEEL_NAME}"
)
PYDEX_WHEEL_SHA256 = "9a7f5d40e4906f2c3b7297da2a62a91f50a5b897f1fd7f4b1f5fc3dd45ac2e18"


def installed_version() -> str | None:
    try:
        import pydex  # type: ignore
    except ImportError:
        return None
    return getattr(pydex, "__version__", None)


def _has_pip() -> bool:
    proc = subprocess.run([sys.executable, "-m", "pip", "--version"],
                          capture_output=True, check=False)
    return proc.returncode == 0


def _importable_in_fresh_process() -> bool:
    proc = subprocess.run(
        [sys.executable, "-c", "import pydex, sys; sys.stdout.write(pydex.__version__)"],
        capture_output=True, text=True, check=False,
    )
    return proc.returncode == 0 and proc.stdout.strip() == PYDEX_VERSION


def _install_with_pip(wheel: Path) -> bool:
    if not _has_pip():
        subprocess.run([sys.executable, "-m", "ensurepip", "--upgrade"],
                       capture_output=True, check=False)
    if not _has_pip():
        return False
    proc = subprocess.run(
        [sys.executable, "-m", "pip", "install", "--no-cache-dir",
         "--disable-pip-version-check", str(wheel)],
        check=False,
    )
    return proc.returncode == 0 and _importable_in_fresh_process()


def _install_wheel_zip(wheel: Path) -> bool:
    """Fallback for interpreters without pip: unpack the pure-Python wheel."""
    target = Path(site.getusersitepackages())
    target.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(wheel) as archive:
        for member in archive.namelist():
            if member.startswith("pydex/") and not member.endswith("/"):
                archive.extract(member, target)
    return _importable_in_fresh_process()


def main() -> int:
    ap = argparse.ArgumentParser(description="Install the pinned PyDex release")
    ap.add_argument("--check", action="store_true",
                    help="only verify that the pinned PyDex version is importable")
    args = ap.parse_args()

    found = installed_version()
    if args.check:
        if found == PYDEX_VERSION:
            print(f"PyDex {found} installed")
            return 0
        print(f"PyDex {PYDEX_VERSION} is required, found {found or 'none'}", file=sys.stderr)
        return 1
    if found == PYDEX_VERSION:
        print(f"PyDex {found} already installed")
        return 0

    with tempfile.TemporaryDirectory() as tmp:
        wheel = Path(tmp) / PYDEX_WHEEL_NAME
        print(f"Downloading {PYDEX_WHEEL_URL}")
        with urllib.request.urlopen(PYDEX_WHEEL_URL, timeout=60) as response:
            data = response.read()
        digest = hashlib.sha256(data).hexdigest()
        if digest != PYDEX_WHEEL_SHA256:
            print(f"ERROR: PyDex wheel SHA-256 mismatch: {digest} != {PYDEX_WHEEL_SHA256}",
                  file=sys.stderr)
            return 1
        wheel.write_bytes(data)
        if not _install_with_pip(wheel) and not _install_wheel_zip(wheel):
            print(f"ERROR: could not install PyDex {PYDEX_VERSION} "
                  f"(install {wheel.name} manually, see {PYDEX_WHEEL_URL})", file=sys.stderr)
            return 1
    if not _importable_in_fresh_process():
        print(f"ERROR: PyDex {PYDEX_VERSION} was installed but is not importable", file=sys.stderr)
        return 1
    print(f"Installed PyDex {PYDEX_VERSION}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
