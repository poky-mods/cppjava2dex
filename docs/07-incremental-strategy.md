# Incremental Compilation Strategy

## 1. Objective

Editing one Java source file must not trigger a full project rebuild unless the edit genuinely changes public API information used by other files. Target on a mid-range Android device: syntax diagnostics < 50 ms, single-file semantic diagnostics < 200 ms, incremental DEX regeneration of a single class < 250 ms.

## 2. Granularity and hashing

| Entity | Hash key | Invalidation effect |
|---|---|---|
| Source file | BLAKE3/SHA-256 of normalized UTF-8 bytes + path | Reparse CST; AST diff |
| Compilation options | Canonical JSON of options | Full invalidation |
| Dependency artifact | SHA-1 from Maven + POM hash | Rebuild `ClassIndex`; invalidate dependent symbols |
| Class declaration | Hash of public signature (supertypes, fields, method descriptors, annotations) | Invalidate dependent classes' sema/IR/codegen |
| Method body | Hash of body AST | Re-lower only that method's IR/code; no dependents |

Normalization: line endings normalized to `\n` before hashing so IDE edits that only change EOL do not invalidate caches.

## 3. Dependency graph

`DepGraph` is a directed graph of nodes `{SourceFile, ClassSymbol, MemberSymbol}` and edges:
- `A → B` when class A references type B (field type, supertype, parameter/return type, annotation, `instanceof`, cast, `new`).
- `A → m` when body of A invokes/reads member `m` of B.
- Implicit edges for inner/outer classes, anonymous classes, enum switch maps, and generated synthetic members.

Edges are recorded during semantic analysis (the only phase with resolved symbols), serialized with the cache, and reused on subsequent sessions.

## 4. Invalidation algorithm

```
changed = files whose content hash differs from previous session
for each changed file:
    reparse CST incrementally, rebuild AST
    diff public signatures of declared classes
    if signature changed:
        mark declared classes dirty (sema + IR + codegen)
        transitively mark dependents dirty via reverse DepGraph edges
    else:
        mark only changed method bodies dirty (IR + codegen for that class)
for each dirty class in topological order:
    re-run affected passes
reassemble DEX (canonical sorted tables; unchanged code_items reused by hash)
```

If a dependency artifact changes, all classes referencing symbols from that artifact are marked dirty via recorded edges; if the artifact is a core library (e.g., `android.jar` version change), full invalidation.

## 5. Persistent cache layout

```
<cacheDir>/cppjava2dex/
  cache.meta                 # schema version, options hash, timestamps
  sources/<hash>.bin         # normalized source bytes
  cst/<hash>.bin             # optional serialized tree-sitter CST
  sema/<class_hash>.bin      # symbol/type records + dep edges
  ir/<method_hash>.bin       # IR for method bodies
  code/<method_hash>.bin     # allocated DexCode
  deps/<group>/<artifact>/<version>/   # Maven artifacts + .sha1 + index.bin
```

- **Schema version** invalidates all caches on format change.
- **Atomic writes**: write to `.tmp` then `rename`; a crash never leaves a half-written cache entry.
- **LRU cap**: default 128 MB (configurable), evicting least-recently-used `code`/`ir` entries first, never `deps` unless explicitly cleared.
- **Integrity**: every cache entry stores a 32-bit checksum of its payload.

## 6. Memory budget for Android

| Component | Budget (typical project, 100 files) |
|---|---|
| Source buffers + line indexes | 4 MB |
| tree-sitter CSTs (incremental) | 8 MB |
| AST arena | 12 MB |
| Symbol/type tables + ClassIndex | 16 MB |
| IR + DexCode | 16 MB |
| DEX output buffers | 8 MB |
| Total working set | ~64 MB (cap 256 MB) |

Mitigations: release CSTs after AST lowering for non-IDE builds; use 32-bit indices instead of pointers; arena allocation with bulk free at session end; string interning; streaming ZIP parsing for large dependency archives.

## 7. Parallelism

- Parse: one tree-sitter parser per worker thread, files partitioned deterministically.
- Sema: declaration/hierarchy passes parallel per file with a locked global class index; body checking parallel per class after signatures are complete.
- IR/codegen: parallel per class; results collected by class index for deterministic assembly.
- Thread count = `min(hardware_concurrency, 4)` on Android to avoid thermal throttling and memory spikes; configurable.

## 8. IDE-specific incremental behavior

In LSP mode, caches stay warm across document versions:
- `didChange` applies tree-sitter edits to the existing CST, lowering only affected AST subtrees.
- Diagnostics are recomputed for the edited file first (fast path, < 50 ms), then dependents on a debounced timer (150 ms) with cancellation on newer edits.
- Completion/hover read the live `SymbolTable` and `ClassIndex` without running IR/codegen.
