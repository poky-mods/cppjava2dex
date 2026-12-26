# CI Testing and Differential Validation Strategy

## 1. Guiding rule

**All heavyweight compilation happens exclusively in GitHub Actions.** The local environment never installs a JDK, Gradle, Android SDK/NDK, or C++ toolchain, and never compiles the project locally. We author code and static checks locally, push to GitHub, inspect real CI logs/artifacts, and iterate from actual failures.

## 2. Workflow architecture

`.github/workflows/differential.yml` defines three independent jobs plus a final gate:

```
Job A: reference        Job B: native
(javac + d8, pinned)    (CMake + C++ compiler)
        │                       │
        ▼                       ▼
  reference-artifacts      native-artifacts
        │                       │
        └──────────┬────────────┘
                   ▼
        Job C: differential (needs: [A, B])
        ├── verify_dex.py (both sets)
        ├── diff_dex.py (binary + structural + semantic)
        ├── runtime behavior checks (ART / JVM-equivalent harness where available)
        ├── differential-report.json + .md
        └── upload artifacts; fail on blocking regressions
```

Additional workflow `.github/workflows/static-checks.yml` runs toolchain-independent checks on every push (Python syntax, fixture manifest integrity, doc presence, YAML validity, license headers) and can be executed locally without violating the environment restriction.

`.github/workflows/frontend.yml` (added at Milestone 1) builds the C++ frontend and runs unit + fixture-driven frontend tests, including negative diagnostics fixtures.

## 3. Pinned CI toolchain

| Component | Pinned version | Purpose |
|---|---|---|
| Ubuntu runner | `ubuntu-24.04` | Consistent glibc/CMake |
| JDK | Temurin 17 (`java-version: '17'`) | `javac --release 7/8/11/17` reference |
| Android SDK build-tools | `35.0.0` | `d8` reference DEX generation |
| Android platform | `android-35` | `android.jar` compile-time stubs |
| CMake | `3.28.x` | Native build |
| C++ compiler | GCC 13 / Clang 18 | Native build |
| tree-sitter | 0.24.x (pinned commit/tag) | Frontend parser |
| NDK | `r26d` (Android library job) | `libcppjava2dex.so` |

Pinning is essential: D8/R8 output changes between build-tools versions, so differential comparisons are only meaningful with fixed versions on both sides.

GitHub-hosted `ubuntu-24.04` runners already include the Android SDK at `$ANDROID_HOME` (`/usr/local/lib/android/sdk`) with `platforms;android-35` and `build-tools;35.0.0`, as well as JDK 17, CMake 3.28.x, Ninja and GCC 13. Workflows verify the expected SDK paths and preinstalled C++ toolchain versions (CMake >= 3.22) and fail fast if a component is missing; they never run `android-actions/setup-android`, `sdkmanager`, or `apt-get install cmake/ninja/g++` to reinstall what the image provides.

## 4. Reference pipeline (Job A)

For each group in `tests/fixtures/manifest.json`:
1. Compile sources with `javac --release <level> -cp <android.jar>:<deps> -d <out/classes>`.
2. Convert class files to DEX with `d8 --min-api <minApi> --lib <android.jar> --output <out/dex> <classes>` (plus `--desugar` options as configured in the manifest).
3. Preserve `.class` files, `.dex` files, command lines, stdout/stderr, and file hashes.
4. Upload `reference-artifacts` with `actions/upload-artifact`.

## 5. Native pipeline (Job B)

1. Configure and build the C++ compiler via CMake (`-DCMAKE_BUILD_TYPE=Release -DCJ2D_BUILD_CLI=ON`).
2. Run `cppjava2dex compile --manifest tests/fixtures/manifest.json --config <group> --output <out/native>` with the identical source set, classpath/dependencies, `--release <level>`, and `--min-api <minApi>`.
3. Preserve `.dex` files, diagnostics, timing, and self-verification report.
4. Upload `native-artifacts`.

## 6. Fixture coverage

`tests/fixtures/` organized by language level and feature area:
- `java7/`: diamond, multi-catch, try-with-resources, string switch, binary literals, numeric underscores.
- `java8/`: lambdas, method references, default/static interface methods, repeated/type annotations, `java.util.function`.
- `java11/`: `var`, private interface methods, nestmate private access.
- `java17/`: records, sealed classes/permits, pattern `instanceof`, text blocks, switch expressions.
- `core/`: classes/interfaces/enums/annotations, inheritance/polymorphism, generics & bounds, nested/inner/anonymous/local classes, arrays/collections, overloading/overriding, access modifiers, static/instance init, constructors, exception handling, field/method access.
- `negative/`: intentional errors for diagnostic tests (undefined symbols, bad arguments, missing imports, type mismatches, abstract instantiation, final override).

Each fixture group declares its `--release`, `--min-api`, dependencies, and expected top-level/nested class names in `manifest.json`.

## 7. Differential analysis (Job C)

`tools/verify_dex.py` checks both reference and native DEX for header validity, Adler-32/SHA-1, map list, sorted ids, bounds, alignment, try/catch ranges, and instruction structure.

`tools/diff_dex.py` produces a structured comparison at multiple levels:
1. **Binary**: SHA-256, byte length, first differing offset (classified as header, table, data, or checksum difference).
2. **Class set**: missing/extra classes, `class_def` access flags, superclass, interfaces, source file, annotations.
3. **Members**: missing/extra fields/methods, descriptors, access flags, static values, annotations, generic signatures.
4. **Code**: instruction count, opcode sequence (normalized for register renaming where appropriate), register/ins/outs sizes, branch targets, exception handler tables, debug info.
5. **Metadata**: string/type/proto/field/method id sets, map items, checksums/signatures.
6. **Classification**: each difference tagged `BLOCKING` (semantic/structural error), `ORDERING` (canonical ordering/metadata difference), `OPTIMIZATION` (valid alternative instruction sequence), or `EXPECTED_SYNTHETIC` (desugaring artifact naming).

Outputs: `differential-report.json`, `differential-report.md`, and `discrepancies.csv`, uploaded as artifacts. Job C fails if any `BLOCKING` difference exists or if either DEX fails verification.

### Byte-identical target (honest definition)
Byte-identical output is an explicit **stretch target on a pinned canonical subset** (core fixtures compiled with fixed `javac`/`d8` flags and normalized serialization). It is not assumed globally achievable because D8 applies version-dependent optimizations and ordering. Primary acceptance criteria are: valid ART-verifiable DEX, identical class/method/field sets and descriptors, matching access flags and annotations, semantically equivalent instruction sequences, and identical runtime behavior.

## 8. Runtime behavior validation

Where ART is available in CI (Android emulator job or `dexdump`/`dex2oat` verification from build-tools), execute a small runtime harness that loads the generated DEX and asserts expected outputs for each fixture (e.g., `Main.run()` printing deterministic values). Compare stdout/exit codes between reference and native pipelines. If emulator execution is unavailable in a runner, the job must explicitly report `SKIPPED_RUNTIME` and rely on `dex2oat --verify` / `dexdump` structural validation — never silently pass.

## 9. Artifact preservation and iteration loop

Every run uploads: `reference-artifacts`, `native-artifacts`, `differential-report`, `frontend-logs`, `ci-logs`. Iteration discipline:
1. Implement one isolated component.
2. Push to GitHub.
3. Run CI; download/inspect logs and artifacts.
4. Analyze differential reports; classify each difference.
5. Fix root cause (not test thresholds).
6. Repeat until milestone acceptance criteria pass.

Known discrepancies are documented in `docs/10-roadmap.md` with root cause and status; tests are never weakened to obtain a green run.
