# Architecture and Component Responsibilities

## 1. Architectural principles

1. **Pure native core**: every compilation stage from lexing to DEX bytes is C++17 (C++20 where CI toolchains support it, default C++17 for Android NDK r26+ portability). Java/Kotlin exist only in the Android integration layer.
2. **Frontend/backend separation**: the frontend + semantic analysis produce a reusable `CompilationUnit` and `SymbolTable` that can be consumed independently by the DEX backend or the LSP engine.
3. **Explicit IR boundary**: no AST-direct-to-DEX translation. AST → typed IR → desugaring/optimization → register allocation → DEX serialization.
4. **Deterministic output**: stable ordering, canonical string/identifier sorting, no hash-map iteration order in emitted data, reproducible builds given identical inputs and options.
5. **Cancellation and progress as first-class parameters**: every long-running pass accepts an `AtomicCancelToken` and `ProgressSink`.
6. **Mobile-first resource profile**: arena/pool allocation for AST/IR nodes, compact 32-bit indices instead of pointers in persistent structures, minimal file I/O, bounded memory budgets.

## 2. Module map

```
native/
  include/compiler/
    common/          Status, SourceLocation, Diagnostic, CancelToken, Progress, Options, Hash
    ast/             AstNode, Decl, Stmt, Expr, TypeSyntax, AstArena
    sema/            Symbol, Type, Scope, SymbolTable, TypeChecker, OverloadResolver
    ir/              IrModule, IrFunction, IrBlock, IrInst, IrValue, IrType, CFG
    dex/             DexFile, DexWriter, DexIds, DexCode, DexAnnotations, DexDebug
    deps/            MavenResolver, Pom, Artifact, ClassFileIndex, ZipReader
    incremental/     FileHash, DepGraph, CacheStore, IncrementalDriver
    lsp/             JsonRpc, DocumentStore, LspServer, Features
    frontend/        SourceManager, Lexer, Parser, TreeSitterAdapter
    Compiler.h       Orchestrator facade
  src/<same layout>
  cli/main.cpp
  jni/               JNI bridge (compiled into libcppjava2dex.so)
  tests/             doctest unit + fixture-driven tests
android/             Gradle Android library (Java/Kotlin API only)
tools/               Python differential/verification tooling (CI + local static checks)
tests/fixtures/      Java source fixtures + manifest.json
docs/                Research, design, roadmap
.github/workflows/   CI pipelines
```

## 3. Component responsibilities

### 3.1 SourceManager (`frontend`)
- Owns source buffers (UTF-8 with BOM handling, Unicode escape translation per JLS 3.3 for ASCII-only pipeline compatibility).
- Maps byte offsets ↔ line/column, supports overlays for unsaved LSP documents.
- Computes stable content hashes for incremental invalidation.

### 3.2 Lexer / Parser (`frontend`)
- **tree-sitter-java** (MIT) provides incremental, error-recovering parsing with a Java 17 grammar, producing a concrete syntax tree (CST).
- `TreeSitterAdapter` walks the CST and lowers it into our compact typed `AST` in an `AstArena`.
- Tree-sitter error nodes become `Diagnostic`s with recovery (skip to synchronization point), enabling IDE diagnostics while typing.
- Text blocks and numeric literals are normalized at this stage.
- Rationale: writing and maintaining a Java 17 GLR parser from scratch is high-risk; tree-sitter is a C library with a proven incremental parse API and permissive license.

### 3.3 AST (`ast`)
- Arena-allocated nodes with 32-bit child indices; separate `Decl`, `Stmt`, `Expr`, `TypeSyntax` hierarchies.
- Preserves source spans for diagnostics, hover, go-to-definition, and debug info.
- Represents modifiers, annotations, type parameters/bounds, records, sealed `permits`, lambdas, method references, switch expressions, pattern `instanceof`, text blocks.

### 3.4 Symbol & Type System (`sema`)
- `Symbol` kinds: package, class, interface, enum, record, annotation, type parameter, field, method, constructor, local, parameter, binding variable.
- `Type`: primitive, reference (class/interface/array/type-variable/wildcard/intersection/union), method, void, error (for recovery).
- Descriptor computation for both JVM (`Ljava/lang/String;`, `(II)V`) and DEX (identical field/method descriptor syntax).
- Generic signatures preserved as structured metadata (JLS/JVMS `Signature` grammar) for bridge method generation and IDE hover.
- Symbol tables are per-compilation-unit plus a global `ClassIndex` populated from sources and dependency archives.

### 3.5 Semantic Analysis (`sema`)
- Multi-pass resolution:
  1. Package/import resolution and compilation-unit type declarations.
  2. Supertype hierarchy construction, cycle detection, member inheritance.
  3. Member signature resolution (fields, methods, constructors, overload sets).
  4. Body checking: name lookup, type checking, conversions (widening, narrowing, boxing/unboxing, capture, lambda target typing), overload resolution, definite assignment, reachability, checked exceptions, access control, override checks.
- Produces a fully type-annotated AST (`Type` attached to every expression) used by IR generation and IDE features.
- Diagnostics carry codes (`CJ2001` etc.), severity, spans, and notes; error types prevent cascading failures.

### 3.6 Dependency & API Resolver (`deps`)
- Resolves Maven coordinates (`group:artifact:version[:classifier]`) against Maven Central and Google Maven.
- Parses POM XML (inheritance, dependencyManagement, properties, scopes, exclusions) and reads `maven-metadata.xml`.
- Downloads artifacts with SHA-1 verification and caches them under the app cache directory.
- Reads JAR/AAR ZIPs and parses class-file headers (constant pool, fields, methods, attributes, annotations, generic signatures) into the `ClassIndex`.
- Feeds external API metadata to `sema` before compilation begins.

### 3.7 Intermediate Representation (`ir`)
- Typed, three-address-like IR in SSA-ish form with explicit local slots for debug info: `Alloc`, `LoadLocal`, `StoreLocal`, `Const`, `Binary`, `Unary`, `Convert`, `Cast`, `FieldGet`, `FieldPut`, `ArrayGet`, `ArrayPut`, `Invoke`, `New`, `NewArray`, `CheckCast`, `InstanceOf`, `Branch`, `Jump`, `Switch`, `Return`, `Throw`, `Monitor`, `Phi` (or explicit merge via locals).
- Structured CFG with basic blocks, exception edges, and try-region annotations.
- Lowering from typed AST handles short-circuit operators, ternary, `switch`, loops, `try/catch/finally`, `synchronized`, string concatenation, array initializers, and field/constructor initialization order (static initializers, instance initializers, constructor chaining).

### 3.8 Codegen & Desugaring (`codegen`)
- Passes over IR:
  1. **Desugaring**: lambdas/method references → synthetic methods and classes; default/static interface methods; try-with-resources; string/enum switch; nestmate private accessors; records; string concat.
  2. **Normalization**: canonicalize constant loads, split wide literals, insert checkcasts, eliminate unreachable blocks.
  3. **Register allocation**: linear-scan over live intervals with 2-slot reservation for `long`/`double`; deterministic tie-breaking; computes `registers_size`, `ins_size`, `outs_size`.
  4. **Instruction selection**: map IR ops to DEX instruction formats with canonical opcode choice (minimal encoding, deterministic).
  5. **Exception table construction**: convert structured try/catch/finally regions into `try_item[]` + `encoded_catch_handler_list`, sorted by start address.

### 3.9 DEX Backend (`dex`)
- Accumulates strings, types, protos, fields, methods, class defs into canonical sorted tables with 16-bit index allocation.
- Serializes `header_item`, identifier sections, `class_def_item`, `class_data_item`, `code_item`, `annotations_directory_item`, `debug_info_item`, `map_list`, `static_values`.
- Computes Adler-32 checksum and SHA-1 signature over the exact byte ranges required by the spec.
- Multidex partitioning when a 16-bit index table overflows, with deterministic class assignment.
- Emits a `DexVerificationReport` (self-checks: sorting, offsets, alignment, bounds) before writing.

### 3.10 Diagnostics (`common`)
- Uniform `Diagnostic { Severity, Code, SourceLocation, Message, Details, Lint, vector<Note> }`.
- Human text renderer follows OpenJDK `javac` (`BasicDiagnosticFormatter` / `RichDiagnosticFormatter`):
  `<file>:<line>: error: <summary>` (or `warning: [lint] <summary>` / `note: `), followed by the
  source line and `^` caret, then 2-space-indented detail lines (`symbol:`, `location:`,
  `required:`, `found:`, `reason:`), and a final `N errors` / `N warnings` summary.
- javac-compatible controls: `-Xlint[:categories]` (`all`, `none`, `deprecation`, `unchecked`,
  `rawtypes`, `fallthrough`, `-category`), `-Xmaxerrs`, `-Xmaxwarns`, `-Xdiags:verbose|compact|legacy`,
  `-nowarn`, `-Werror`, plus the default `Note: Some input files use unchecked or unsafe operations.`
  and `-Xdiags:compact`'s simplified-diagnostics note.
- `Diagnostic::notes` carries related-location notes (e.g. `method add(int,int) declared here`),
  rendered with the declared file/line and source excerpt, and serialized in JSON.
- Renderers: human text (with source line caret), JSON (for LSP/CI), SARIF-compatible export option.
- Error recovery ensures multiple diagnostics per file rather than fail-fast.

### 3.11 Incremental Engine (`incremental`)
- Content hashes for sources, dependency artifacts, and options.
- Dependency graph at file and symbol granularity (class A references class B's members → edge A→B).
- Invalidation: changed file → reparse/recheck; changed public signature → invalidate dependents' sema/IR/codegen; body-only change → only that class's code item.
- Persistent cache with schema version, atomic file replacement, and LRU size cap.

### 3.12 JNI Bridge (`jni`) and Android Layer (`android`)
- Handle-based API: `nativeCreateProject`, `nativeDestroyProject`, `nativeAddSource`, `nativeSetOptions`, `nativeAddDependency`, `nativeResolveDependencies`, `nativeCompile`, `nativeCompileFile`, `nativeGetDiagnostics`, `nativeCancel`, `nativeGetProgress`, `nativeGenerateDex`.
- `HandleRegistry` with mutex-protected `shared_ptr` entries; cancellation via `atomic<bool>`; progress via JNI global ref callback invoked off the main thread.
- Java/Kotlin facade in `android/` provides idiomatic coroutines/Flow-friendly API.

### 3.13 LSP Engine (`lsp`)
- Reuses `SourceManager`, incremental parser, `SymbolTable`, and `ClassIndex`.
- JSON-RPC 2.0 over stdio/socket; document store with versioning.
- Capabilities: diagnostics, go-to-definition, find references, hover, completion, signature help, document symbols, semantic tokens, incremental sync.

## 4. Ownership and threading model

- `CompilerContext` owns arenas, `SourceManager`, `DiagnosticBag`, `ClassIndex`, and `Options`; created per compilation session.
- Parsing can run in parallel per file (tree-sitter is thread-safe for independent parsers); semantic analysis runs in ordered passes with a shared, mutex-protected `ClassIndex`; IR/codegen/DEX serialization run per class in parallel where safe, followed by deterministic ordered assembly.
- `CancelToken` checked at pass and per-file boundaries; `ProgressSink` reports phase + completed/total units.
- No global mutable state; deterministic output independent of thread scheduling.

## 5. Public C++ facade (sketch)

```cpp
namespace cj2d {
class Compiler {
public:
  explicit Compiler(Options opts);
  void addSource(std::string path, std::string text);
  void addDependency(ArtifactRef ref);
  CompilationResult compile(CancelToken token = {}, ProgressSink progress = {});
  std::vector<Diagnostic> diagnostics() const;
};
}
```

`CompilationResult` contains `bool success`, `std::vector<Diagnostic>`, `std::vector<DexArtifact>` (DEX bytes + metadata), and incremental statistics.
