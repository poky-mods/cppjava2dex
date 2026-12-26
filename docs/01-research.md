# Technical Research — Native C++ Java-to-DEX Compiler

Status: Baseline research (Stage 1). Sources are authoritative specifications and upstream project documentation; no code has been written yet.

## 1. Scope and central problem

We need a native C++ compiler that accepts Android-targeted Java source and produces valid, executable DEX files without invoking `javac`, Gradle, D8, R8, or any JVM at runtime. The same frontend must serve IDE code intelligence. This is a full compiler, not a syntax-directed string translator: Java requires name resolution, overload resolution, generic type checking, definite assignment, control-flow analysis, and desugaring before code generation.

The practical strategy is **phased reimplementation**: reproduce `javac` frontend semantics and D8's Java-bytecode-to-DEX lowering directly in C++, using a proven incremental C parser (tree-sitter-java) as the lexical/syntactic foundation, and validating every phase differentially against pinned official tools inside GitHub Actions.

## 2. Java language specifications and version features

| Version | Language features that affect the compiler | Android/DEX implications |
|---|---|---|
| Java 7 (API 19+ desugared, native on newer ART) | Diamond `<>`, multi-catch, try-with-resources, strings in `switch`, binary literals, underscores in numerics | Requires synthetic locals, `AutoCloseable` `close()` calls, suppressed exceptions, `hashCode`-based string switch tables |
| Java 8 | Lambdas, method references, default/static interface methods, repeated annotations, type annotations, `java.util.function` / streams API | ART < API 26 lacks default interface methods and lambda `invokedynamic`; D8 desugars lambdas into synthetic static methods + accessor classes and default methods into companion `$DefaultImpls`-style dispatch. Our backend must implement equivalent desugaring |
| Java 9 | Module declarations (`module-info.java`), private interface methods, diamond with anonymous classes, `List.of` etc. | Modules are irrelevant to Android DEX; private interface methods compile to `invoke-direct`/`invoke-static` on interface (DEX supports since API 26 / desugared otherwise) |
| Java 10 | `var` local type inference | Local-only inference; requires flow-sensitive type propagation into the IR |
| Java 11 | `var` in lambda parameters, nest-based access control (`NestHost`/`NestMembers`) | DEX has no nest attributes; private nestmate access needs synthetic accessors, as in D8 |
| Java 14/16/17 | Records, sealed classes (`permits`), pattern matching for `instanceof`, text blocks, local interfaces/enums/records, `switch` expressions (preview in 14, final in 17) | Records need generated fields, canonical constructor, `equals`/`hashCode`/`toString`, accessors; sealed classes need permitted-subclass metadata for the frontend; pattern `instanceof` needs flow-scoped bindings; text blocks need escape processing |

**JLS references**: Chapters 3 (Lexical), 4 (Types, Values, Variables), 5 (Conversions), 6 (Names), 7 (Packages), 8 (Classes), 9 (Interfaces), 10 (Arrays), 13 (Binary Compatibility), 14 (Statements), 15 (Expressions), 16 (Definite Assignment).

**JVMS references**: Chapter 4 (ClassFile format, constant pool, attributes, verification), Chapter 5 (Loading/Linking/Initialization), Chapter 6 (Instruction set). Even though we emit DEX directly, JVMS class-file semantics define the source-level meaning of initialization order, access control, overriding, and binary descriptors.

## 3. DEX format and ART verification

Authoritative source: AOSP "Dalvik executable format" and "Dalvik bytecode format" (`source.android.com/docs/core/runtime/dex-format`, `dex-bytecode`).

### 3.1 File layout
`header_item` (0x70 bytes) followed by five **strictly sorted** identifier tables (`string_ids`, `type_ids`, `proto_ids`, `field_ids`, `method_ids`), `class_defs`, `data`, and a `map_list` at `map_off`.

Header fields: `magic` (`dex\n035\0` for standard DEX 035; `037`/`038` for newer features such as call sites / hidden API), `checksum` = Adler-32 of the entire file starting at byte 0x0C, `signature` = SHA-1 of the entire file starting at byte 0x20, `file_size`, `header_size` = 0x70, `endian_tag` = 0x12345678, `link_size`/`link_off`, `map_off`, section sizes/offsets, `data_size`/`data_off`.

Sorting invariants (ART verifier enforces these):
- `string_ids` sorted by MUTF-8 string content (UTF-16 code unit order, **not** raw byte order for supplementary characters).
- `type_ids` sorted by `descriptor_idx` (the referenced string index).
- `proto_ids` sorted by `return_type_idx`, then by `parameters_off` content.
- `field_ids` sorted by `class_idx`, then `name_idx`, then `type_idx`.
- `method_ids` sorted by `class_idx`, then `name_idx`, then `proto_idx`.

### 3.2 Class data and code
`class_def_item` holds `class_idx`, `access_flags`, `superclass_idx`, `interfaces_off`, `source_file_idx`, `annotations_off`, `class_data_off`, `static_values_off`. `class_data_item` encodes static fields, instance fields, direct methods, and virtual methods as uleb128 count + delta-encoded index/access_flags pairs. Direct methods are `private`, `static`, constructors, and (pre-API 26 desugaring) non-virtual; virtual methods are everything else.

`code_item`: `registers_size`, `ins_size`, `outs_size`, `tries_size`, `debug_info_off`, `insns_size` (in 16-bit code units), `insns[]`, 4-byte padding when `tries_size > 0` and `insns_size` is odd, `try_item[]`, `encoded_catch_handler_list`.

Instructions are 16-bit code units with format descriptors (`10x`, `12x`, `11n`, `11x`, `22x`, `23x`, `12b`, `22b`, `31c`, `11c`, `21c`, `31i`, `21i`, `35c`, `3rc`, `45cc`, `4rcc`, `51l`). Long/double values occupy two consecutive registers. DEX is register-based and requires static register typing at verification; `invoke-kind` must match method kind (`virtual`, `direct`, `static`, `interface`, `super`).

### 3.3 ART verification constraints
The verifier checks header magic/size/checksum/signature, `map_list` consistency, bounds and sorting of all sections, valid type descriptors, valid access flags, code alignment, valid branch targets and exception handler ranges, register-index bounds, type compatibility at merge points, constructor initialization before `this` use, and `finally` handler structure. A structurally valid DEX that violates any of these will be rejected at install or first use with a `VerifyError`/`DexVerify` failure. Therefore structural verification in CI is necessary but not sufficient; we also need runtime execution checks.

### 3.4 Multidex
DEX 035 limits the string/type/field/method index space to 16 bits (`65535`). Multidex splits classes across `classes.dex`, `classes2.dex`, ... with deterministic class-to-dex assignment, shared string pooling per dex, and `META-INF/DEX_COMPANION` considerations. On Android 5.0+ (API 21+), the platform loads multiple DEX files from an APK natively; below API 21 a multidex support library is required.

## 4. Java-to-DEX translation strategies

Three possible architectures were evaluated:

1. **Source → JVM class files → DEX (D8 model)**: `javac` produces class files; D8 parses them into its IR, desugars, optimizes, and writes DEX.成熟 and robust, but requires a class-file writer and full bytecode semantics.
2. **Source → custom typed IR → DEX directly (chosen)**: parse Java into our AST, resolve symbols/types, lower to a typed stack-neutral IR, run desugaring and optimization passes, then emit DEX instructions from the IR. Avoids writing a class-file backend while preserving full control of register allocation and DEX serialization.
3. **Source → DEX AST/textual translation**: rejected; cannot implement Java semantics (overload resolution, generics, control flow, definite assignment) correctly.

Strategy 2 still requires modeling JVM-visible artifacts that DEX exposes: synthetic classes/methods/fields, bridge methods for generics and covariant overrides, inner-class attributes (`InnerClasses`, `EnclosingMethod`), annotations with runtime/build visibility, generic `Signature` metadata where needed, and debug info. Our IR therefore carries a **class-model layer** mirroring the class-file concepts that D8 consumes, even when no `.class` bytes are written.

### 4.1 Desugaring requirements
| Feature | Lowering |
|---|---|
| Lambdas | Generate synthetic static implementation method + `invokedynamic`-equivalent lambda class/method handle; for API < 26 generate a real synthetic class implementing the functional interface |
| Method references | Same as lambdas with direct delegate invocation (static, bound instance, unbound instance, constructor) |
| Default/static interface methods | Static companion dispatch + interface method rewriting for older ART |
| Try-with-resources | Synthetic close calls + suppressed-exception handling |
| String switch | Hash-based dispatch with `equals` verification |
| Enum switch | Synthetic `$SwitchMap$...` int array |
| `var` / type inference | Resolved in sema before IR; no runtime artifact |
| Records | Generated fields, canonical constructor, accessors, `equals`/`hashCode`/`toString` |
| Text blocks | Constant folding at lexing/parsing time |
| `instanceof` patterns | Flow-scoped binding variable; desugared to `instanceof` + cast |
| Nested/private access | Synthetic accessors (`access$000`) when DEX access rules require |

## 5. Dependency and API resolution

Android builds consume:
- **android.jar** (framework stubs, versioned by `compileSdk`), plus `core-lambda-stubs.jar` / desugared core library (`coreLibraryDesugaring`).
- **JAR** artifacts from Maven Central / Google Maven (`com.google.maven`, `androidx`, `com.google.android.material`).
- **AAR** artifacts (Android Archives): ZIP containing `classes.jar`, `AndroidManifest.xml`, `R.txt`, `res/`, `proguard.txt`, `public.txt`, optional `api` jars and native libs.

Maven resolution requires: POM inheritance (`<parent>`), `<dependencyManagement>` / BOM imports, property interpolation, scopes (`compile`, `runtime`, `provided`, `system`, `test`, `import`), optional dependencies, exclusions, version ranges (rare, should be rejected or conservatively handled), nearest-wins conflict mediation, and SHA-1/SHA-256 integrity verification. Artifact metadata must be indexed into class/field/method/annotation/generic-signature records so the frontend can resolve types **before** code generation.

API visibility matters: `android.jar` stub classes throw `RuntimeException("Stub!")` at runtime; they are compile-time API descriptors only. `@hide`/hidden APIs are absent from public stubs.

## 6. Incremental compilation and IDE analysis

Incremental compilers (rustc, javac, Roslyn, Bazel, Gradle incremental Java) share a common design: content-hashed source units, a persisted symbol/type index, a dependency graph at file/class/member granularity, and selective invalidation. For mobile constraints:
- Tree-sitter's incremental reparse reuses unchanged subtrees on edits, giving sub-millisecond reparsing for typical edits.
- Symbol tables can be versioned per compilation unit; a changed method body invalidates only that unit's IR and code item, while a changed public signature invalidates dependents.
- Persistent caches should live in the app-private cache directory with a schema version, checksums, and atomic writes.
- LSP document synchronization (`didOpen`/`didChange`/`didSave`/`didClose`) feeds the same incremental parser; diagnostics are computed on a debounced background thread with cancellation tokens.

## 7. JNI and Android integration constraints

- JNI is a stable ABI boundary; never expose C++ STL types directly. Use opaque 64-bit handles to native project/unit objects and plain value types (UTF-8 byte arrays, int arrays) across the boundary.
- All native objects created for a JNI call must be destroyed in `Destroy`/`close()` (RAII + explicit lifetime management), with thread-safe handle registry and weak references where appropriate.
- Long-running compilation must run on a background native thread with an atomic cancellation flag and periodic progress callbacks; never block the Android main thread.
- Exceptions: translate C++ exceptions into Java `RuntimeException`/`CompilationException` with diagnostic details; never let a C++ exception cross the JNI boundary.
- Android filesystem: use `Context.getCacheDir()` / `getFilesDir()` / scoped storage; no assumptions about executable temp files (`noexec` on some devices) — compile fully in-process.
- Native library size: static linking of tree-sitter-java + our compiler + zlib (miniz) should stay in the low single-digit MB; LLVM (tens of MB) is unsuitable.

## 8. Survey of existing projects

| Project | Language | License | Reuse decision |
|---|---|---|---|
| tree-sitter + tree-sitter-java | C / JS grammar | MIT | **Adopt** incremental parser runtime + Java grammar; generate C parser in CI or commit generated `parser.c` |
| zlib / miniz | C | Zlib / MIT | **Adopt** Adler-32, SHA-1 (or tiny SHA-1 implementation), and ZIP/JAR/AAR decompression |
| nlohmann/json | C++ | MIT | **Adopt** for POM/LSP/JSON config (header-only, but compile-time cost; alternatives considered) |
| libcurl / cpp-httplib | C / C++ | curl license / MIT | **Adopt** libcurl (Android-compatible, system-provided on device or built in CI) for Maven HTTP |
| LLVM | C++ | Apache-2.0 with LLVM Exceptions | **Reject** for runtime: binary size and memory too high for Android; not needed for Java-to-DEX |
| AOSP `art/libdexfile` | C++ | Apache-2.0 | **Reference/verify only**: read-only DEX validator structures inform our verifier; do not bundle ART into the app |
| AOSP `dx` / `d8` / `r8` | Java | Apache-2.0 | **CI reference only**: cannot be embedded or invoked by the native compiler |
| Eclipse JDT Core | Java | EPL-2.0 | **Reference only**: semantics/diagnostics benchmark; cannot be embedded |
| ASM | Java | BSD-3-Clause | **CI reference only**: class-file inspection in differential tooling |
| DexLib2 (smali) | Java | Apache-2.0 | **CI reference only**: independent DEX reader to cross-check our serializer |
| JavaParser | Java | Apache-2.0 | **Reference only**: AST design inspiration |
| `dexter` / custom C DEX writers | C/C++ | varies | **Reference only**: generally incomplete, unmaintained, or limited to toy subsets |

## 9. Key risks and mitigations

1. **Byte-identical output is not automatic**: D8/R8 output varies with version, flags, optimization, and input class-file ordering. Even with identical IR, instruction selection and register allocation may differ. We target **structural/semantic equivalence and identical observable behavior** as the primary gate, and byte-identity only on a pinned canonical fixture subset with normalized serialization. Every difference must be classified (error vs ordering vs metadata vs implementation choice).
2. **Java 17 feature breadth**: records, sealed classes, pattern matching, and switch expressions add substantial frontend work. Track explicitly in the feature matrix; no silent partial support.
3. **ART verification**: implement an independent DEX verifier in Python for CI and test generated DEX with `dexdump`/`d8` validation plus on-device execution where available.
4. **Toolchain-free local development**: all compilation is CI-only (see `AGENTS.md`); local work is limited to editing, static checks, and pure-Python tooling.

## 10. References

- JLS 17: https://docs.oracle.com/javase/specs/jls/se17/html/index.html
- JVMS 17 Ch. 4: https://docs.oracle.com/javase/specs/jvms/se17/html/jvms-4.html
- DEX format: https://source.android.com/docs/core/runtime/dex-format
- Dalvik bytecode: https://source.android.com/docs/core/runtime/dex-bytecode.html
- D8: https://developer.android.com/studio/command-line/d8
- LSP 3.17: https://microsoft.github.io/language-server-protocol/specifications/lsp/3.17/specification/
- tree-sitter-java (MIT): https://github.com/tree-sitter/tree-sitter-java
