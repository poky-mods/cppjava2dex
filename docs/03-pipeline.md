# Compiler Pipeline and Data Flow

## 1. End-to-end flow

```
Sources (.java) + Options + Dependency coords
        │
        ▼
[0] Input & Config ──► SourceManager (UTF-8, unicode escapes, hashes)
        │
        ▼
[1] Incremental Parse (tree-sitter-java) ──► CST ──► AST (AstArena)
        │                                      └──► Syntax Diagnostics
        ▼
[2] Dependency Resolution ──► Maven/AAR/JAR cache ──► ClassIndex (external APIs)
        │
        ▼
[3] Symbol Declaration Pass ──► Package/Class/Member SymbolTable
        │
        ▼
[4] Type Hierarchy Pass ──► Supertypes, interfaces, inheritance, bridges needed
        │
        ▼
[5] Body Semantic Analysis ──► Type-annotated AST + Semantic Diagnostics
        │  (name lookup, overload resolution, conversions, definite assignment,
        │   access checks, override checks, exception analysis)
        ▼
[6] IR Lowering ──► IrModule (typed CFG per method, local slots)
        │
        ▼
[7] Desugaring & Optimization ──► IrModule' + synthetic classes/methods
        │  (lambdas, default methods, try-with-resources, switches, records, ...)
        ▼
[8] Register Allocation & Instruction Selection ──► DexCode per method
        │
        ▼
[9] DEX Assembly ──► Canonical sorted identifier tables, annotations, debug info,
        │            map list, Adler-32 + SHA-1, optional multidex split
        ▼
[10] Self-Verification ──► DexVerificationReport (structure, sorting, offsets)
        │
        ▼
Output: classes.dex[, classes2.dex, ...] + diagnostics.json + timing report
```

IDE/LSP path branches after stage [5] (or after [1] for syntax-only diagnostics) and never invokes stages [6]–[10].

## 2. Data representations

| Stage | Primary data | Ownership | Key invariant |
|---|---|---|---|
| Source | `SourceBuffer` (bytes + line index + hash) | `SourceManager` | Immutable after load; overlays versioned |
| CST | tree-sitter `TSNode` | `TSTree` per file | Incremental edit reuse |
| AST | `AstArena` + 32-bit node refs | `CompilerContext` | Every node carries `SourceRange` |
| Symbols | `SymbolTable` + `ClassIndex` | `CompilerContext` | Stable `SymbolId` (32-bit) |
| Types | `TypeId` interned in `TypeArena` | `CompilerContext` | Canonical descriptors derivable from `TypeId` |
| IR | `IrModule` → `IrClass` → `IrMethod` → `IrBlock` → `IrInst` | `CompilerContext` | SSA-like values with explicit local slots; CFG dominance valid |
| Code | `DexCode` (registers, insns, tries, debug) | `DexBuilder` | Branch targets aligned to 16-bit code units |
| DEX | `std::vector<uint8_t>` per dex file | `DexArtifact` | Sorted ids, valid checksum/signature/map |

## 3. Pass ordering and dependencies

Passes are strictly ordered to avoid circular resolution:
1. **Declaration collection** registers all top-level and nested type names without resolving their supertypes.
2. **Hierarchy resolution** resolves `extends`/`implements`/`permits`, detects inheritance cycles, and computes the transitive supertype closure.
3. **Member signature collection** registers field and method signatures (including erased generic descriptors) for every type, so call sites can resolve overloads regardless of source order.
4. **Body checking** resolves expressions and statements using the complete member index.
5. **IR lowering** assumes a fully type-checked AST; any `TypeError` node is a hard failure for codegen of that unit (other units may still produce diagnostics).

## 4. Cancellation and progress

`CancelToken` is an atomic flag checked:
- between source files in parse, sema, IR, and codegen;
- every N basic blocks / IR instructions during allocation and serialization;
- before each network request in dependency resolution (with socket timeouts).

`ProgressSink` receives `(Phase, completed_units, total_units, message)` events. JNI forwards these to a Java callback on a background thread; the Java side marshals to the main thread if UI updates are needed.

## 5. Error recovery strategy

- **Syntax**: tree-sitter `ERROR`/`MISSING` nodes are mapped to diagnostics; the adapter skips to the nearest enclosing declaration/statement boundary and synthesizes an error AST node so later passes can continue.
- **Name/type**: unresolved names produce `TypeError` with the expected kind; downstream checks short-circuit on `TypeError` to avoid cascading diagnostics.
- **Codegen**: a unit with semantic errors is excluded from DEX output; diagnostics are still reported for all units.
- **Diagnostics limit**: configurable cap (default 200) with a summary diagnostic when exceeded to protect mobile memory.

## 6. Determinism rules

- All emitted tables are built from sorted vectors with explicit comparator tie-breakers; never iterate unordered containers when emitting bytes.
- String pool insertion order does not affect output because final `string_ids` are sorted canonically.
- Synthetic symbol names use deterministic counters scoped per class (`$lambda$0`, `access$000`), not global addresses or thread IDs.
- Register allocation uses deterministic liveness order (block index, instruction index, value id).
- Debug info and source paths are normalized relative to the project root; optional `--strip-debug` removes them for reproducible builds.

## 7. IDE incremental path

For an edit at byte range `[start, end)`:
1. `SourceManager` produces a new `SourceBuffer` and content hash.
2. tree-sitter `ts_tree_edit` + `ts_parser_parse` returns a new CST reusing unchanged subtrees.
3. AST diff identifies changed declaration IDs; unchanged declarations reuse cached `Symbol` and `Type` records.
4. `DepGraph` computes the transitive closure of dependents whose *public signature* changed; body-only edits stop at the enclosing class.
5. Diagnostics are recomputed for invalidated units and published with stable diagnostic IDs; LSP `publishDiagnostics` merges unchanged files.
