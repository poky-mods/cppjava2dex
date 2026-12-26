# IDE / LSP Integration Design

## 1. Reuse principle

The LSP server is a **consumer of the compiler frontend**, not a separate parser. It links `frontend`, `ast`, `sema`, `deps`, and `incremental`, and never links `ir`, `codegen`, or `dex`. This keeps the IDE engine small and fast while guaranteeing that IDE diagnostics match compiler diagnostics exactly.

```
Editor ──JSON-RPC 2.0 (stdio / socket)──► LspServer
                                            │
                    ┌───────────────────────┼───────────────────────┐
                    ▼                       ▼                       ▼
             DocumentStore          IncrementalFrontend       ClassIndex (deps)
             (versions, overlays)   (tree-sitter + sema)      (JAR/AAR APIs)
                    └───────────────────────┼───────────────────────┘
                                            ▼
                                  Feature Providers
```

## 2. Transport and protocol

- LSP 3.17 over JSON-RPC 2.0 (`Content-Length: N\r\n\r\n<json>`), stdio for desktop/IDE clients and Unix/TCP socket for on-device IDE integration.
- `nlohmann/json` for parsing/serialization; all messages validated with explicit error responses (`-32700` parse error, `-32601` method not found, `-32603` internal error).
- `ServerCapabilities`: `textDocumentSync = Incremental`, `definitionProvider`, `referencesProvider`, `hoverProvider`, `completionProvider` (trigger chars `.`, `<`, `@`), `signatureHelpProvider` (`(`, `,`), `documentSymbolProvider`, `semanticTokensProvider`, `codeActionProvider` (quick fixes: add missing import, create class/method).

## 3. Document synchronization

- `didOpen`: load text into `SourceManager` as an overlay, parse CST, lower AST, run declaration + body sema, publish diagnostics.
- `didChange`: apply `TextDocumentContentChangeEvent` (range or full) using tree-sitter `ts_tree_edit` + `ts_parser_parse`, update AST/symbol cache via `DepGraph`, debounce dependent analysis (150 ms), cancel superseded analyses.
- `didSave` / `didClose`: invalidate overlays, optionally persist cache.
- `workspace/didChangeWatchedFiles`: update `ClassIndex` when dependency artifacts or other project files change.

## 4. Feature implementations

| Feature | Implementation |
|---|---|
| Syntax diagnostics | tree-sitter `ERROR`/`MISSING` nodes → `Diagnostic` with source range |
| Undefined symbol / missing import | Failed name lookup in `sema`; suggestion from `ClassIndex` package index (quick fix: add import) |
| Type checking / invalid arguments | `sema` overload resolution failure → diagnostic listing candidate signatures |
| Missing methods/fields | Member lookup failure on resolved receiver type |
| Go-to-definition | `SymbolId` attached to identifier AST node → declaration `SourceLocation` (works across sources and dependency class files as read-only locations) |
| Find references | Reverse `DepGraph` + symbol occurrence index; include/exclude declaration option |
| Hover | Render `Symbol` + `Type` (erased + generic), modifiers, Javadoc if available |
| Completion | Scope-visible symbols + imports + `ClassIndex` types; context-sensitive (expression vs type vs member access vs annotation) |
| Signature help | Active overload set + parameter index from AST cursor path |
| Document symbols / semantic tokens | AST declaration walk with token classification from `Symbol` kinds |

## 5. Performance strategy

- Fast path on edit: syntax diagnostics from CST immediately (< 10 ms), then semantic diagnostics for the edited file (< 200 ms).
- Lazy dependent recomputation with cancellation: if another edit arrives, cancel in-flight analysis and restart from the new document version.
- Reuse cached `Symbol`/`Type` records for unchanged declarations (see `docs/07-incremental-strategy.md`).
- Avoid loading all dependency class-file bodies: index names/signatures lazily and cache on disk.

## 6. Diagnostic mapping to LSP

Compiler `Diagnostic` fields map directly: `severity` → `DiagnosticSeverity` (Error/Warning/Information/Hint), `code` → string code (e.g. `CJ3001`), `SourceLocation` → `Range` (0-based line/character, UTF-16 code unit offsets as required by LSP — conversion from UTF-8 byte offsets is handled by `SourceManager`), `notes` → `relatedInformation`.

## 7. On-device IDE usage (JNI)

The same `IncrementalFrontend` is exposed through the JNI bridge (`nativeAnalyzeDocument`, `nativeGetHover`, `nativeGetCompletion`) so an Android IDE app can provide code intelligence without spawning a separate LSP process. The standalone `cppjava2dex-lsp` binary is built for CI/host integration tests and desktop editor workflows.
