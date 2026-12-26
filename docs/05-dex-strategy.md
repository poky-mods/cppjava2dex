# DEX Generation Strategy

## 1. Output contract

For each compilation unit set, produce one or more DEX files (`classes.dex`, `classes2.dex`, ...) that:
- conform to DEX 035 (magic `dex\n035\0`) for maximum ART compatibility (API 19+), with an option to emit 037/038 when required by newer features;
- pass our internal structural verifier and independent CI verification (`dexdump`, DexLib2-based checks);
- load and execute on ART with correct observable behavior;
- are byte-reproducible for identical inputs, options, and pinned toolchain version.

## 2. Serialization architecture

`DexBuilder` collects model objects in memory, assigns canonical indices, then serializes in spec order:

```
header_item (0x70)
string_ids[]       ── sorted by MUTF-8 / UTF-16 code-unit order
type_ids[]         ── sorted by descriptor string_idx
proto_ids[]        ── sorted by return_type_idx, then parameter list
field_ids[]        ── sorted by class_idx, name_idx, type_idx
method_ids[]       ── sorted by class_idx, name_idx, proto_idx
class_defs[]       ── sorted by class_idx (canonical: declaration order hashed → stable)
data               ── aligned 4-byte items:
   type_lists, annotation_set_ref_lists, annotation_sets, annotations,
   class_data_items, code_items, debug_info_items, string_data_items,
   encoded_arrays, map_list
```

**Two-pass layout**: pass 1 computes exact sizes and offsets for every variable-length item; pass 2 writes bytes into a pre-sized buffer. This avoids post-hoc offset patching and makes checksum/signature computation straightforward.

### Checksum and signature
- `checksum` at header offset 8 = Adler-32 of bytes `[0x0C, file_size)`.
- `signature` at header offset 12 = SHA-1 of bytes `[0x20, file_size)`.
- Both are written last; `header_size` = `0x70`, `endian_tag` = `0x12345678`.

### MUTF-8
DEX strings use Modified UTF-8: NUL encoded as `0xC0 0x80`, supplementary characters encoded as CESU-8 surrogate pairs, no 4-byte sequences. `string_data_item` uses `uleb128` UTF-16 length followed by MUTF-8 bytes and a NUL terminator. Sorting uses UTF-16 code-unit order, which differs from raw MUTF-8 byte order for supplementary characters — the comparator must decode to UTF-16 units.

## 3. Identifier and class model

- **type_ids** include all class/interface/enum/array/primitive descriptors referenced by fields, methods, signatures, annotations, and instructions. Primitives use single-letter descriptors (`V Z B S C I J F D`).
- **proto_ids** deduplicate `(return_type, shorty_descriptor, parameters_off)`. `shorty_descriptor` maps `J`→`J`, `D`→`D`, reference/array→`L`, others to their letter.
- **class_defs** carry `access_flags` (public/final/abstract/synthetic/annotation/enum/interface), `superclass_idx` (`NO_INDEX` only for `java/lang/Object`), `interfaces_off`, `source_file_idx`, `annotations_off` (class annotations, InnerClasses, EnclosingMethod, Signature), `class_data_off`, `static_values_off`.

`class_data_item` field/method ordering:
- static fields, instance fields (sorted by canonical name/type for determinism);
- direct methods (constructors, private, static), virtual methods (public/protected/package instance);
- each entry: `uleb128 diff_idx`, `uleb128 access_flags`, and for methods with code `uleb128 code_off`; abstract/native methods have `code_off = 0`.

## 4. Instruction encoding and register allocation

### Register model
- Registers are 16-bit indices (DEX 035 allows up to 65535, though verifier and `outs_size` constrain practical counts).
- `long`/`double` occupy consecutive register pairs `(r, r+1)`; `r` must be even for parameters in some instruction formats and pair-aligned for `const-wide`/`invoke-wide` handling.
- Method parameters occupy the highest `ins_size` registers: for an instance method, `this` is at `registers_size - ins_size`; subsequent parameters follow in declaration order, taking 1 or 2 slots.
- `outs_size` = max argument register slots of any `invoke-*`/`filled-new-array` instruction in the method.

### Linear-scan allocation
1. Build CFG from IR; compute liveness over SSA-like values (handle phi by coalescing with a dedicated local slot).
2. Assign live intervals with deterministic ordering by `(block_id, inst_id, value_id)`.
3. Allocate registers with pair-aware free-list search; spill to a deterministic stack-like scratch region only if pressure exceeds budget (rare for typical Java methods; if unavoidable, fail with a clear diagnostic rather than emit invalid code).
4. Reserve parameter registers first, then allocate locals/temporaries in `[0, registers_size - ins_size)`.

### Instruction selection
Canonical opcode selection rules (deterministic, minimal encoding):
- `const/4` for -8..7, `const/16` for -32768..32767, `const` otherwise; `const-wide/16`, `const-wide/32`, `const-wide` for 64-bit.
- `sget*/iget*/sput*/iput*` chosen by field kind and access width (`-object`, `-wide`, `-boolean`, `-byte`, `-char`, `-short`, `-int`, `-long`, `-float`, `-double`).
- `invoke-virtual` for non-private instance methods, `invoke-direct` for constructors/private/super calls, `invoke-static`, `invoke-interface`, `invoke-super` where required; `invoke-virtual/range` / `invoke-*/range` when register index > 15 or argument count > 5.
- Branches: `if-*z`, `if-*`, `goto`, `goto/16`, `goto/32`, `packed-switch`, `sparse-switch`.
- Arithmetic: 2-address `add-int/2addr` etc. when destination equals first source, else 3-address `add-int`; canonical commutative operand ordering to maximize 2-address form.

## 5. Exception handling

- Each IR try region becomes one or more `try_item` entries (`start_addr`, `insn_count`, `handler_off`), with ranges trimmed to exclude empty regions and sorted by `start_addr`.
- `encoded_catch_handler_list` (`uleb128 size` + handlers) contains `encoded_catch_handler` entries: `sleb128 handler_count` (negative means a catch-all follows; `abs(handler_count)` typed pairs), then `abs(handler_count)` pairs of `(uleb128 type_idx, uleb128 handler_addr)`, then `uleb128 catch_all_addr` if `handler_count <= 0`.
- `finally` is lowered into duplicated handler blocks on all normal and exceptional exits with a deterministic local slot for the pending throwable; ART verifier requires valid handler ranges and reachable handlers.
- 4-byte padding inserted between `insns[]` and `tries[]` when `tries_size > 0` and `insns_size` is odd.

## 6. Annotations and debug info

- `annotations_directory_item`: class annotations, field annotations, method annotations, parameter annotations; each `annotation_item` has `visibility` (`BUILD = 0`, `RUNTIME = 1`, `SYSTEM = 2`) and `encoded_annotation` (type_idx, name_idx → `encoded_value`).
- `encoded_value` covers primitives, strings, types, enums, arrays, annotations, null, and method handles (DEX 038).
- `debug_info_item`: `line_start`, `parameters_size`, `parameter_names` (`uleb128p1`), and a state machine emitting `DBG_LINE_NUMBER`, `DBG_LOCAL_VARIABLE`, `DBG_START_LOCAL`, `DBG_END_LOCAL`, `DBG_RESTART_LOCAL`, `DBG_SET_PROLOGUE_END`, `DBG_SET_EPILOGUE_BEGIN`, `DBG_SET_FILE`, terminated by `0x00`.
- Debug info is optional (`--strip-debug`) and omitted for synthetic members where appropriate.

## 7. Multidex

Triggered when any identifier table exceeds 65535 entries or total size approaches the 16-bit offset limit. Partitioning algorithm:
1. Assign each source class to a dex file using a deterministic greedy bin-pack by estimated index cost (string/type/proto/field/method contributions).
2. Keep tightly coupled classes (inner/outer, anonymous, synthetic) in the same dex.
3. Build each dex independently with its own canonical sorted tables and checksum/signature.
4. Emit `classes.dex`, `classes2.dex`, ... plus a manifest of class-to-dex assignment for differential comparison.

## 8. Verification and differential checks

`tools/verify_dex.py` independently parses our emitted DEX (and reference DEX) and checks:
- magic, header size, endian tag, file size, Adler-32, SHA-1;
- `map_off` consistency and item type ordering;
- strictly sorted identifier tables and valid index bounds;
- `class_data_item` monotonic field/method indices and valid `code_off`;
- instruction alignment, branch target bounds, try/handler bounds, padding;
- annotation and debug-info structural sanity.

`tools/diff_dex.py` compares reference vs native DEX at binary and structural levels (see `docs/09-ci-differential-strategy.md`).

## 9. ART compatibility targets

| Target | DEX version | Notes |
|---|---|---|
| API 19–25 (KitKat–Nougat) | 035 | Full desugaring required for lambdas, default interface methods, Java 8+ APIs |
| API 26–33 (Oreo–Tiramisu) | 035/037 | Native lambda/default-method support; 037 for newer features |
| API 34+ (Upside Down Cake+) | 035/038 | 038 for call sites / hidden API metadata; 035 remains valid |
