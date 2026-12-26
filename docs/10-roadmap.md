# Roadmap, Feature Matrix, and Known Discrepancies

## 1. Milestones and acceptance criteria

| Milestone | Scope | Acceptance criteria | Status |
|---|---|---|---|
| M0 — Research & CI infrastructure | Docs 01–10, AGENTS.md, CMake skeleton, differential workflows, fixtures, Python tooling | All docs present; workflows parse; fixture manifest valid; Python tools pass self-tests; zero local toolchain usage | ✅ Complete (Stage 1–2; static checks + parser self-test + differential harness pass locally; awaiting first CI run) |
| M1 — Native C++ frontend | tree-sitter-java integration, AST, symbol/type resolution, sema, CLI, C++ unit tests | CI builds C++ frontend; parses + semantically checks all positive fixtures with zero false errors; reports expected diagnostics on all negative fixtures; uploads logs | ✅ Complete (CI green: 15/15 unit tests, fixture checks, Android stub jar check; javac-style diagnostics and `-Xlint` warnings) |
| M2 — IR + DEX backend | Typed IR, desugaring, register allocation, DEX serializer, self-verifier | Generated DEX passes `verify_dex.py` + `dexdump`; differential report has zero `BLOCKING` diffs on core + java7 fixtures; runtime harness matches reference | 🚧 DEX verification clean (0 issues across 10 files); 1320 blocking differential diffs remain in id ordering, member sets, metadata, and annotations |
| M3 — Java 8/11/17 features | Lambdas, default methods, `var`, records, sealed classes, pattern `instanceof`, switch expressions, text blocks | Differential gate extended to java8/java11/java17 fixture groups with zero blocking diffs | Pending |
| M4 — Maven/AAR dependency resolver | POM parsing, transitive resolution, caching, JAR/AAR class-file index | Compiler resolves AndroidX/Material coordinates in CI and type-checks sources against external APIs; offline cached mode works | Pending |
| M5 — Android JNI integration | JNI bridge, Java/Kotlin API, cancellation/progress, Android library build | CI builds `libcppjava2dex.so` for all ABIs and passes host JNI shim + Android unit tests | Pending |
| M6 — Incremental engine & LSP | Content caches, DepGraph, selective rebuild, JSON-RPC LSP server | Incremental edit recompiles only affected classes (asserted in CI); LSP integration tests pass diagnostics/definition/hover/completion | Pending |
| M7 — Optimization & fidelity | Canonical instruction selection, debug info fidelity, multidex, byte-identical canonical subset | Byte-identical output achieved on pinned canonical subset; documented classification of all remaining differences | Pending |

## 2. Java language feature matrix

Legend: ✅ supported / 🚧 in progress / ⬜ planned / ❌ out of scope.

| Feature | Java 7 | Java 8 | Java 11 | Java 17 | Milestone |
|---|---|---|---|---|---|
| Classes, interfaces, enums, annotations | ⬜ | ⬜ | ⬜ | ⬜ | M1/M2 |
| Inheritance, polymorphism, overloading/overriding | ⬜ | ⬜ | ⬜ | ⬜ | M1/M2 |
| Generics, bounds, wildcards, erasure, bridges | ⬜ | ⬜ | ⬜ | ⬜ | M1/M2 |
| Nested/inner/anonymous/local classes | ⬜ | ⬜ | ⬜ | ⬜ | M1/M2 |
| Exceptions, try/catch/finally, synchronized | ⬜ | ⬜ | ⬜ | ⬜ | M1/M2 |
| Diamond, multi-catch, try-with-resources, string switch | ⬜ | — | — | — | M2 |
| Lambdas, method references, default/static interface methods | — | ⬜ | ⬜ | ⬜ | M3 |
| Repeated & type annotations | — | ⬜ | ⬜ | ⬜ | M3 |
| `var` local inference, private interface methods, nestmates | — | — | ⬜ | ⬜ | M3 |
| Records, sealed classes, pattern `instanceof`, text blocks, switch expressions | — | — | — | ⬜ | M3 |
| Modules (`module-info.java`) | — | ❌ | ❌ | ❌ | Out of scope (Android DEX has no module format) |

## 3. DEX backend feature matrix

| Feature | Status | Milestone |
|---|---|---|
| Header, Adler-32, SHA-1, map list | ⬜ | M2 |
| Canonical sorted string/type/proto/field/method ids | ⬜ | M2 |
| class_def, class_data, code_item, static_values | ⬜ | M2 |
| Core instruction formats & register allocation | ⬜ | M2 |
| Exception tables & finally lowering | ⬜ | M2 |
| Annotations & debug info | ⬜ | M2/M3 |
| Desugaring (lambdas, default methods, switches, TWR, records) | ⬜ | M3 |
| Multidex | ⬜ | M7 |

## 4. Unsupported features (current)

- Kotlin source compilation (only Java sources are in scope; Kotlin/JNI is the integration layer).
- Annotation processors generating new source files at compile time (future extension point).
- `module-info.java` / JPMS module descriptors.
- Incremental annotation processing and Kotlin symbol processing.
- Full Java standard library implementation (Android `android.jar` + desugared core library provide runtime APIs; we resolve their signatures, not their implementations).

## 5. Known discrepancies and issue log

Populated from actual differential reports after each CI run; entries record: fixture, difference category (`BLOCKING`/`ORDERING`/`OPTIMIZATION`/`EXPECTED_SYNTHETIC`), root cause, fix status, and CI run URL.

| ID | Fixture | Category | Description | Root cause | Status |
|---|---|---|---|---|---|
| D-01 | core, java7, java8, java11, java17 | BLOCKING | 1320 diffs dominated by `ids` (1062), `member_set` (83), `class_metadata` (63), `code_metadata` (59), `annotations` (25) | Native DEX id tables and class/annotation metadata are not yet canonicalized to javac+d8 output | Open (M2/M3) |
| D-02 | all | — | 0 DEX verification issues across 10 files; frontend CI green (run 51944282015) | Proto interning, `const`/`goto` encodings, record class flags, qualified type resolution, note signature formatting fixed | Fixed |

## 6. Iteration protocol

For each milestone: implement → push → run CI → inspect actual logs and artifacts → classify discrepancies → fix root causes → repeat until acceptance criteria pass. Never weaken tests or hide failures to force green CI. Update this file with implemented/unsupported features and known discrepancies after every CI iteration.
