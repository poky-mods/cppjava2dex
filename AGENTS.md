# Agent Instructions — CppJava2Dex

## MANDATORY ENVIRONMENT RESTRICTIONS (READ FIRST)

**All heavyweight compilation, toolchain setup, reference builds, and integration testing must happen exclusively inside GitHub Actions.**

Future coding agents working in this repository MUST follow these rules without exception:

- **Never install a JDK locally** (no `apt`/`apk`/Homebrew/SDKMAN/tarball JDK).
- **Never install Gradle or Android build toolchains locally** (no Gradle, Android SDK, `cmdline-tools`, `build-tools`, `aapt2`, `d8`, `r8`, `dexdump`, `adb`).
- **Never download NDK or any C/C++ compiler toolchain into the development environment** (no NDK, GCC/Clang installation, CMake installation, `FetchContent` builds, or vendored toolchain downloads).
- **Never attempt local compilation using external toolchains** — do not run `javac`, `cmake`, `make`, `ninja`, `clang++`, `g++`, `gradle`, or `ndk-build` locally.
- **Use GitHub Actions for all compilation and integration testing.** Author source, CMake, workflows, fixtures, and scripts locally; push to GitHub; run the workflows; inspect the resulting logs and artifacts.
- **Fix failures based on actual CI results.** Download/inspect logs and differential reports; fix root causes; push again; repeat until acceptance criteria pass.
- **Never weaken tests, skip verification, or hide failures to obtain a successful CI run.**

Permitted locally:
- Lightweight source editing, code inspection, and static analysis.
- Toolchain-independent tests and scripts (e.g., Python syntax checks, fixture manifest validation, pure-Python DEX inspection/verification/diffing of already-generated artifacts).
- Documentation updates and review of CI logs/artifacts.

## Repository workflow

1. Read `docs/01-research.md` through `docs/10-roadmap.md` before making architectural changes.
2. Implement one isolated component per iteration; keep the C++ core free of Java/JDK dependencies.
3. Update `docs/10-roadmap.md` with implemented features, unsupported features, known discrepancies, and outstanding issues after each CI iteration.
4. Verify CI workflows in `.github/workflows/` are updated when adding new components or fixtures.
5. Keep all third-party dependencies pinned and license-compatible (see `docs/04-dependencies.md`).

## DEX checks

- `tools/verify_dex.py` and `tools/diff_dex.py` are built on PyDex (`poky-mods/pydex`, pinned release v1.1.0, MIT), not a local parser; install the pinned wheel with `python3 tools/install_pydex.py` (CI does this in the static-checks and differential job C steps) before running them or `tools/run_differential.py`.
- `tools/install_pydex.py` holds the single pin (version + wheel SHA-256); update it there when bumping PyDex.

## Note on publishing

If no GitHub remote is linked in the working environment, the user must publish the project from Source Control before CI can run. Do not install or configure `git` remotes, tokens, or credentials in the local environment.
