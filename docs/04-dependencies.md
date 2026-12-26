# Third-Party Dependency Evaluation

## 1. Evaluation criteria

- **License**: permissive and Android-compatible (MIT, Apache-2.0, BSD, Zlib, curl); copyleft or EPL-only Java tools are excluded from the runtime.
- **Portability**: builds cleanly for `android-arm`, `android-arm64`, `android-x86_64` via NDK CMake, and for Linux/macOS host CI.
- **Android compatibility**: no POSIX-only APIs unavailable on Bionic, no fork/exec requirement, acceptable native library size and memory.
- **Maintenance**: active upstream, recent releases, responsive issue tracker.
- **Performance**: incremental capability, low startup overhead, allocation behavior.

## 2. Candidate matrix

| Library | Version (pinned target) | Language | License | Android | Maintenance | Perf | Decision |
|---|---|---|---|---|---|---|---|
| tree-sitter | 0.24.x | C | MIT | Excellent (pure C, no exceptions) | Active | Incremental parse, sub-ms edits | **Adopt** |
| tree-sitter-java | 0.23.x (Java 17 grammar) | JS grammar → generated C | MIT | Excellent | Active | Incremental | **Adopt** |
| miniz | 2.2.0 | C | MIT | Excellent (single C file) | Low-activity but stable | Fast inflate/deflate | **Adopt** (ZIP/JAR/AAR, Adler-32) |
| zlib | 1.3.1 | C | Zlib | Excellent (NDK provides) | Active | Fast | **Adopt as system option** (Adler-32, SHA-1 via tiny internal impl or OpenSSL/BoringSSL) |
| nlohmann/json | 3.11.3 | C++ header | MIT | Good (C++17) | Active | Adequate; compile-time cost | **Adopt** (config, LSP, POM metadata JSON) |
| libcurl | 8.x (NDK / system) | C | curl license | Good (with CMake find_package) | Active | Mature HTTP/TLS | **Adopt** for Maven HTTP |
| pugixml | 1.14 | C++ | MIT | Excellent | Active | Fast DOM XML | **Adopt** for Maven POM parsing |
| doctest | 2.4.11 | C++ header | MIT | Excellent | Active | Fast compile | **Adopt** for C++ unit tests |
| LLVM | 18.x | C++ | Apache-2.0 + LLVM Exceptions | Poor (20–40 MB .so, high RAM) | Active | Excellent | **Reject** for runtime; may be used only as CI reference |
| AOSP `art/libdexfile` | AOSP main | C++ | Apache-2.0 | Platform-internal, not stable NDK API | Active | Good | **Reference only** (verification rules); do not bundle |
| AOSP `dx` / `d8` / `r8` | pinned build-tools | Java | Apache-2.0 | JVM-only | Active | Mature | **CI reference only** — forbidden at runtime |
| Eclipse JDT Core | 4.3x | Java | EPL-2.0 | JVM-only | Active | Mature | **CI reference/benchmark only** |
| ASM | 9.x | Java | BSD-3-Clause | JVM-only | Active | Fast | **CI reference only** (class-file inspection) |
| DexLib2 | 2.6.x | Java | Apache-2.0 | JVM-only | Low | Mature | **CI reference only** (independent DEX reader) |
| JavaParser | 3.26.x | Java | Apache-2.0 | JVM-only | Active | Good | **Reference only** (AST design) |
| tinyxml2 | 10.x | C++ | Zlib | Excellent | Active | Lightweight | Alternative to pugixml; pugixml preferred for XPath-like queries |

## 3. Final runtime dependency set

1. **tree-sitter 0.24.x + tree-sitter-java 0.23.x (MIT)** — incremental Java 17 CST.
2. **miniz 2.2.0 (MIT)** — JAR/AAR ZIP reading, Adler-32.
3. **pugixml 1.14 (MIT)** — Maven POM XML.
4. **nlohmann/json 3.11.3 (MIT)** — configuration, LSP JSON-RPC, CI report interchange.
5. **libcurl 8.x (curl license)** — HTTPS Maven artifact retrieval with TLS and timeouts.
6. **SHA-1**: small self-contained implementation (public-domain style, ~100 LOC) or BoringSSL `SHA1()` on Android; required for DEX file signature and Maven SHA-1 verification.
7. **doctest 2.4.11 (MIT)** — test-only.

Total expected native shared-library size: ~2–4 MB (arm64, stripped, `-Os`), well within Android constraints.

## 4. Fetch and reproducibility policy

- All third-party sources are pinned by version/tag and hash in `third_party/deps.cmake` and resolved via CMake `FetchContent` **only inside CI** (or by the developer's explicit opt-in CI build). The local development environment never downloads or builds toolchains.
- Vendored generated parser (`native/src/frontend/generated/parser.c`) can be committed to avoid requiring Node.js in CI, with a documented regeneration command using pinned tree-sitter-cli in a dedicated CI job.
- License notices for all adopted dependencies are collected in `THIRD_PARTY_NOTICES.md`.

## 5. Compliance note

No JDK, Gradle, Android SDK/NDK, d8/r8, ECJ, ASM, or DexLib2 code is linked into the shipped native library or invoked at runtime. These tools exist solely in GitHub Actions jobs A and C for reference compilation and independent differential validation.
