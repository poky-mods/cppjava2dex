# CppJava2Dex 

A native C++ Java-to-DEX compiler and Android build pipeline, designed to compile Android Java source directly into valid DEX files without a JDK, Gradle, or Java-based compiler at runtime — and to power real-time Java code intelligence in an Android IDE through the same native frontend.

> **Status**: Stages 1–2 complete; Stage 3 (native C++ frontend) and Stage 4 (IR + canonical DEX serializer) implemented, awaiting CI build and differential validation. No compiler binary is produced locally — see [AGENTS.md](AGENTS.md) for mandatory environment restrictions.

## Architecture at a glance

```
Java sources + Maven/AAR deps
  → tree-sitter-java incremental parse (C, MIT)
  → C++ AST + symbol/type resolution + semantic analysis
  → typed IR + desugaring + register allocation
  → native DEX serializer (canonical sorted ids, checksums, debug info)
  → classes.dex[, classes2.dex, ...]

The frontend + sema layer is reused independently for LSP/JNI code intelligence.
```

Full design: [docs/02-architecture.md](docs/02-architecture.md) and [docs/03-pipeline.md](docs/03-pipeline.md).

## Documentation

| Document | Contents |
|---|---|
| [docs/01-research.md](docs/01-research.md) | Java 7/8/11/17 specs, DEX/ART, desugaring, Maven/AAR, incremental, JNI, library survey |
| [docs/02-architecture.md](docs/02-architecture.md) | Modules and responsibilities |
| [docs/03-pipeline.md](docs/03-pipeline.md) | Data flow, pass order, cancellation, determinism |
| [docs/04-dependencies.md](docs/04-dependencies.md) | License/portability/Android evaluation and selections |
| [docs/05-dex-strategy.md](docs/05-dex-strategy.md) | DEX layout, instructions, registers, exceptions, checksums, multidex |
| [docs/06-jni-design.md](docs/06-jni-design.md) | Java/Kotlin API and native bridge |
| [docs/07-incremental-strategy.md](docs/07-incremental-strategy.md) | Hashing, dependency graph, caches, memory budget |
| [docs/08-lsp-design.md](docs/08-lsp-design.md) | IDE/LSP capabilities on the shared frontend |
| [docs/09-ci-differential-strategy.md](docs/09-ci-differential-strategy.md) | Three-job differential CI and artifact policy |
| [docs/10-roadmap.md](docs/10-roadmap.md) | Milestones, feature matrix, known discrepancies |
| [AGENTS.md](AGENTS.md) | **Mandatory CI-only compilation rules for agents** |

## CI workflows

- `.github/workflows/static-checks.yml` — toolchain-independent validation (safe to replicate locally with Python).
- `.github/workflows/differential.yml` — Job A (reference `javac` + `d8`), Job B (native C++ compiler), Job C (structural/binary/semantic differential report + verification).
- `.github/workflows/frontend.yml` — Milestone 1 C++ frontend build and fixture-driven tests.

All toolchain setup and compilation occur **only** in GitHub Actions. Publish the repository to GitHub from Source Control to execute the workflows; then inspect Actions logs and downloaded artifacts to drive each iteration.

## Local (toolchain-independent) checks

The DEX verifier and differential analyzer use [PyDex](https://github.com/poky-mods/pydex)
(pure Python, MIT, pinned release v1.1.0 with SHA-256 verification); install it
once with `python3 tools/install_pydex.py` (CI does this automatically). No JDK,
Gradle, Android SDK/NDK or C++ compiler is invoked locally:

```sh
python3 tools/ci_iteration.py --check
python3 tools/verify_dex.py --self-test
python3 tools/verify_dex.py <path/to/classes.dex>
python3 tools/run_differential.py --reference <ref-dir> --native <native-dir> \
  --manifest tests/fixtures/manifest.json --out <report-dir>
```

## Diagnostics

Human-readable diagnostics follow OpenJDK `javac` (summary line, source excerpt with `^` caret,
2-space-indented detail lines, and an `N errors` / `N warnings` summary):

```
Demo.java:2: error: cannot find symbol
  int f() { return missing; }
                    ^
  symbol: variable missing
  location: class Demo
1 error
```

javac-compatible flags are available on all commands: `-Xlint`, `-Xlint:all`,
`-Xlint:deprecation,unchecked,rawtypes,fallthrough`, `-Xlint:-rawtypes`,
`-Xmaxerrs <n>`, `-Xmaxwarns <n>`, `-Xdiags:verbose|compact|legacy`, `-nowarn`, and `-Werror`.
`-Xdiags:compact` simplifies overload/type messages like javac and prints the
`Note: Some messages have been simplified; recompile with -Xdiags:verbose to get full output`
note; `-Xdiags:legacy` restores the original one-line `file:line:column: ERROR [CODE] message`
format. Use `--json` for machine-readable diagnostics (including attached `notes`).

## License

Project sources: Apache-2.0 (see `LICENSE`). Third-party notices: `THIRD_PARTY_NOTICES.md`.
