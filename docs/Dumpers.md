# Standalone Runtime Dumpers (`Sx::Dumper`) & Zero-Pip CLI (`tools/sx_cli.py`)

Complete reference for the **100% standalone runtime IL2CPP dumping subsystem** (`include/SxIL2CPP/Dumper/DumperCommon.hpp`, `include/SxIL2CPP/Dumper/Dumper.hpp`, umbrella `./SxIL2CPP_v2/dumper.h`) and its companion **zero-pip Python 3.10+ offline CLI** (`tools/sx_cli.py`).

> **Zero Core Dependency:** Link `SxIL2CPP::Dumper` and `#include "./SxIL2CPP_v2/dumper.h"` — `Sx::Dumper` works **with or without `Sx::Init()`**, never touches `Core/`, `API/`, or `System/` wrappers, resolves `il2cpp_*` exports directly from PE/ELF/Mach-O (including obfuscated affixes and Android 7+ split-APK paths), holds **zero mutable global state** (concurrent-call safe), and streams through fixed flat buffers (~6 MiB peak RSS, iOS Jetsam-safe).

> **See also:** [APIReference.md](APIReference.md) · [GettingStarted.md](GettingStarted.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) · [BinaryAnalysis.md](BinaryAnalysis.md) · [Platforms.md](Platforms.md) · [Obsidian Vault — Dumper Pipeline](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [Obsidian Vault — Offline CLI (sx_cli)](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md)

---

## Table of Contents

1. [Dumper & CLI Cross-Reference Matrix](#1-dumper--cli-cross-reference-matrix)
2. [Runtime Dumper Entry Points & Output Sinks (`Dumper/Dumper.hpp`)](#2-runtime-dumper-entry-points--output-sinks-dumperdumperhpp)
3. [Callback Typedefs, `ClassSummary` & Result Structs (`Dumper/DumperCommon.hpp`)](#3-callback-typedefs-classsummary--result-structs-dumperdumpercommonhpp)
4. [Complete Options Reference (`NormalOptions`, `AdvancedOptions`, `JsonOptions`, `PipelineOptions`)](#4-complete-options-reference-normaloptions-advancedoptions-jsonoptions-pipelineoptions)
5. [Pattern Collision Linter, JSON Schema v1 & Canonical Parity](#5-pattern-collision-linter-json-schema-v1--canonical-parity)
6. [Zero-Pip Offline CLI (`tools/sx_cli.py`)](#6-zero-pip-offline-cli-toolssx_clipy)
7. [Real-World C++20 & CLI Workflows](#7-real-world-c20--cli-workflows)

---

## 1. Dumper & CLI Cross-Reference Matrix

| Component | Source / Tool | Primary Collaborators | Role in Workflow | Related Docs & Vault Notes |
| --- | --- | --- | --- | --- |
| `Sx::Dumper::RunPipeline` / `Normal` / `Advanced` / `Json` / `StreamJsonToCallback` | `Dumper/Dumper.hpp`, `Dumper/DumperCommon.hpp` | `DevBridge` (`GET /dump`), `Platform::Paths::WritableDir()`, `sx_cli.py` | Single-pass standalone extraction of live IL2CPP assemblies, classes, RVAs, slots, attributes, canonical patterns & collision lint | [Dumper Pipeline](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md) · [Paths](../obsidian_vault/02%20-%20Platform%20&%20Core/Paths.md) |
| Canonical Pattern Emitter & Collision Linter | `Sx::Dumper` (`LintPatterns`) | `Sx::MetadataIndex`, `Sx::NameClassifier`, `Sx::Field::Pattern`, `Sx::Method::Pattern`, `Sx::Class::FieldPattern` | Byte-for-byte canonical pattern parity with runtime `API/` queries + `// [COLLISION xN]` / `"unique": false` detection | [ResolverAndPatterns.md](ResolverAndPatterns.md) · [MetadataIndex](../obsidian_vault/03%20-%20API%20&%20Reflection/MetadataIndex.md) · [NameClassifier](../obsidian_vault/03%20-%20API%20&%20Reflection/NameClassifier.md) |
| `sx_cli.py diff` | `tools/sx_cli.py` | `Sx::Dumper::Json`, `Sx::NameClassifier` heuristics, `Sx::BindingSet`, `Sx::Profile` | Semantic two-pass patch-day rename tracking & Broken Binding Report across BeeByte/Obfuz updates | [Obfuscation & Pattern Matching](../obsidian_vault/01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Surviving BeeByte Recipe](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md) |
| `sx_cli.py sdkgen` (+ `--matrix`) | `tools/sx_cli.py` | `Sx::Mirror`, `Sx::ClassQuery` / `FieldQuery` / `MethodQuery`, multi-platform `dump.json` | Generates `/W4 /WX`-clean C++20 `Mirror` structs or `constexpr` offset headers proven unique across Win + Android + iOS | [ResolverAndPatterns.md](ResolverAndPatterns.md) · [Mirror](../obsidian_vault/03%20-%20API%20&%20Reflection/Mirror.md) · [Query v2](../obsidian_vault/03%20-%20API%20&%20Reflection/Query%20v2.md) |
| `sx_cli.py export` | `tools/sx_cli.py` | IDA Pro, Ghidra, Binary Ninja, x64dbg, Cheat Engine, Frida; `Sx::Binary::ImageView` / `GlobalMetadataView` | Generates symbol/signature/RVA/offset/pattern scripts for all 6 RE tools from `dump.json` | [BinaryAnalysis.md](BinaryAnalysis.md) · [Binary ImageView](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md) · [Binary GlobalMetadata](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20GlobalMetadata.md) |
| `sx_cli.py connect` | `tools/sx_cli.py` | `Sx::DevBridge` (`POST /rpc`, `GET /dump`, `GET /`) | Live interactive REPL, single-shot JSON-RPC 2.0, and zero-device-storage streaming dump download over USB (`adb forward` / `iproxy`) | [DevBridgeAndTooling.md](DevBridgeAndTooling.md) · [DevBridge](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) |

---

## 2. Runtime Dumper Entry Points & Output Sinks (`Dumper/Dumper.hpp`)

Controlled by `SX_ENABLE_DUMPER` (defaults to **`1`** in `config.h`). Every function attaches/detaches its thread automatically and uses zero global mutable state.

```cpp
namespace Sx::Dumper {
    Result         Normal(const char* outputPath = "./", const NormalOptions& options = {});
    Result         Advanced(const char* outputPath = "./", const AdvancedOptions& options = {});
    Result         Json(const char* outputPath = "./", const JsonOptions& options = {});
    Result         StreamJsonToCallback(StreamWriteCallback writeChunk,
                                        void*               userData,
                                        const JsonOptions&  options = {});
    PipelineResult RunPipeline(const PipelineOptions& options);
}
```

### Output Sinks & Generated Artifacts

| Entry Point / Sink | Generated Output | What It Emits |
| --- | --- | --- |
| `Normal(path, opts)` / `PipelineOptions::NormalPath` | `dump[-<ver>].cs` | Classic fast C# pseudo-header: namespaces, inheritance, interfaces, fields with hex offsets, literal constants, properties, methods with RVAs/VAs, and optional reflection parameter defaults. |
| `Advanced(path, opts)` / `PipelineOptions::AdvancedPath` | `dump-advanced[-<ver>].cs` | Full RE pseudo-header adding `[Attribute]` lines & field values, canonical field & method patterns (optionally `OBF(R"(...)")`-wrapped), **Pattern Collision Linter** (`// [COLLISION xN]`), instance sizes, metadata tokens, vtable slots, events, and compiler-generated types. |
| `Json(path, opts)` / `PipelineOptions::JsonPath` | `dump[-<ver>].json` | Streamed flat **JSON Schema v1** (`schemaVersion`, `meta`, `images[]`, `classes[]`, per-member `pattern` & `unique` flags, offsets, RVAs, vtable slots, literal values). Atomic per-class scratch formatting ensures valid JSON even if IL2CPP throws mid-class. |
| `StreamJsonToCallback(cb, ud, opts)` / `PipelineOptions::JsonStreamCallback` | In-memory chunks | Streams exact JSON Schema v1 chunks directly to `StreamWriteCallback` with **zero disk I/O** — powers `DevBridge`'s `GET /dump?mode=json` over USB. |
| `PipelineOptions::CallbackSink` | `ClassSummary` per class | Zero-allocation per-class metadata summary callback delivered during `RunPipeline`'s single metadata walk. |

> **Single-Pass Efficiency:** Prefer `RunPipeline()` whenever you need more than one output format. It walks IL2CPP metadata **once**, sharing the per-class `PatternCollisionTable` and reflection parameter-default cache across all 1..5 enabled sinks simultaneously.

### `outputPath` Naming Rules

- **Directory path** (e.g., `"./dumps/"` or `Sx::Platform::Paths::WritableDir().c_str()`): auto-generates `dump-<Application.version>.cs`, `dump-advanced-<Application.version>.cs`, or `dump-<Application.version>.json` (set `VersionInFileName = false` to omit `-<ver>`).
- **Explicit file path** (e.g., `"C:/dumps/game.json"`): writes directly to that exact path.
- **Mobile Sandbox Note:** Never pass `"./"` on Android or Non-JB iOS — pass `Sx::Platform::Paths::WritableDir().c_str()` or stream directly over USB with `DevBridge`.

---

## 3. Callback Typedefs, `ClassSummary` & Result Structs (`Dumper/DumperCommon.hpp`)

### Callback Typedefs

| Typedef | Exact Signature | Behavior |
| --- | --- | --- |
| `LogCallback` | `using LogCallback = void (*)(const char* line);` | Receives one finished progress or error line at a time (no trailing `\n`). |
| `StreamWriteCallback` | `using StreamWriteCallback = void (*)(const char* data, size_t len, void* userData);` | Receives consecutive UTF-8 JSON byte chunks from `StreamJsonToCallback` or `PipelineOptions::JsonStreamCallback`. |
| `ClassSummaryCallback` | `using ClassSummaryCallback = void (*)(const ClassSummary& cls, void* userData);` | Zero-allocation per-class callback invoked by `RunPipeline`. All `const char*` fields inside `cls` are valid strictly for the duration of the callback. |

### `struct ClassSummary`

| Field | Type | Default | Description |
| --- | --- | --- | --- |
| `Id`, `ClassIndex` | `uint32_t` | `0` | 0-based sequential dump index and index within the declaring image. |
| `Image`, `Namespace`, `Name`, `FullName` | `const char*` | `nullptr` | Assembly name (e.g., `"Assembly-CSharp.dll"`), namespace, short name, and qualified name (`"Namespace.Outer.Inner"`). |
| `DeclaringType`, `Parent` | `const char*` | `nullptr` | Enclosing outer type (`nullptr` if top-level) and qualified base class (`nullptr` if none). |
| `Flags`, `Token`, `InstanceSize` | `uint32_t` | `0` | ECMA-335 `TypeAttributes`, metadata TypeDef token, and managed instance byte size. |
| `FieldCount`, `MethodCount`, `PropertyCount`, `EventCount` | `uint32_t` | `0` | Declared member counts on this class. |
| `PatternCollisions` | `uint32_t` | `0` | Colliding field/method patterns inside this class. |
| `IsEnum`, `IsValueType`, `IsInterface` | `bool` | `false` | Type classification flags. |
| `FieldPattern` | `const char*` | `nullptr` | Class-wide canonical field pattern `"{...}"` (empty if disabled). |

### `struct Result` & `struct PipelineResult`

| Struct | Member | Type | Description |
| --- | --- | --- | --- |
| `Result` | `Success` / `explicit operator bool() const noexcept` | `bool` | `true` iff dump completed and flushed cleanly. |
| `Result` | `Images`, `Classes`, `Skipped`, `PatternCollisions` | `uint32_t` | Images written, classes written, classes cut short due to IL2CPP read exceptions, and total pattern collisions. |
| `Result` | `Bytes` / `Seconds` | `uint64_t` / `double` | Total written/streamed byte count and wall-clock duration in seconds. |
| `Result` | `Path[520]` / `Error[256]` | `char[]` | UTF-8 absolute output path (empty for callback streaming) and failure reason (empty on success). |
| `PipelineResult` | `Success` / `explicit operator bool() const noexcept` | `bool` | `true` iff every enabled sink succeeded. |
| `PipelineResult` | `Images`, `Classes`, `Skipped`, `PatternCollisions`, `CallbackCount` | `uint32_t` | Shared single-pass walk counters plus count delivered to `CallbackSink`. |
| `PipelineResult` | `Seconds` | `double` | Total single-pass wall time. |
| `PipelineResult` | `Normal`, `Advanced`, `Json` | `Result` | Per-sink `Result` structs populated for each enabled sink. |
| `PipelineResult` | `Error[256]` | `char[256]` | Top-level failure diagnostic (empty on success). |

---

## 4. Complete Options Reference (`NormalOptions`, `AdvancedOptions`, `JsonOptions`, `PipelineOptions`)

| Field | Type | Default | `NormalOptions` | `AdvancedOptions` | `JsonOptions` | `PipelineOptions` | Description |
| --- | --- | --- | :---: | :---: | :---: | :---: | --- |
| `ModuleName` | `const char*` | `SX_GAME_ASSEMBLY_NAME` | Yes | Yes | Yes | Yes | Target IL2CPP module (`nullptr`/empty = platform default: `GameAssembly.dll` / `libil2cpp.so` / `UnityFramework`). |
| `VersionInFileName` | `bool` | `true` | Yes | Yes | Yes | Yes | Append `-<Application.version>` to auto-generated file names when path is a directory. |
| `ImageFilter` | `const char*` | `nullptr` | Yes | Yes | Yes | Yes | Case-sensitive substring filter on image name (e.g., `"Assembly-CSharp"`); `nullptr` dumps all images. |
| `ParameterDefaults` | `bool` | `true` | Yes | Yes | Yes | Yes | Read parameter default values via IL2CPP reflection (`String value = "None"`). |
| `Log` | `LogCallback` | `nullptr` | Yes | Yes | Yes | Yes | Optional progress & error line callback. |
| `Attributes` | `bool` | `true` | — | Yes | — | Yes | Emit `[Attribute]` lines (instantiates attribute objects in the game; set `false` for strictly read-only early-boot dumps). |
| `AttributeValues` | `bool` | `true` | — | Yes | — | Yes | Read instance fields of constructed attributes (`[Tooltip(tooltip = "Speed")]`). |
| `FieldPatterns` | `bool` | `true` | — | Yes | Yes | Yes | Emit class `fieldPattern` and per-field canonical pattern `Pattern: {...}`. |
| `MethodPatterns` | `bool` | `true` | — | Yes | Yes | Yes | Emit per-method canonical `SignaturePattern: {...}`. |
| `ObfWrapPatterns` | `bool` | `false` | — | Yes | — | Yes | Wrap patterns in `OBF(R"({...})")` in `Advanced` output. |
| `CompilerGenerated` | `bool` | `true` | — | Yes | Yes | Yes | Include compiler-generated types (`<>c`, `<Start>d__12`, etc.). |
| `LintPatterns` | `bool` | `true` | — | Yes | Yes | Yes | Run per-class `PatternCollisionTable` linter (`// [COLLISION xN]` in `Advanced`, `"unique": false` in `Json`). |
| `Compact` / `CompactJson` | `bool` | `false` | — | — | `Compact` | `CompactJson` | Emit single-line minified JSON (`true`) vs. readable indented JSON (`false`). |
| `NormalPath` / `AdvancedPath` / `JsonPath` | `const char*` | `nullptr` | — | — | — | Yes | Enable any subset of file sinks (`nullptr` = disabled). |
| `CallbackSink` / `CallbackUserData` | `ClassSummaryCallback` / `void*` | `nullptr` | — | — | — | Yes | Enable zero-alloc per-class summary callback sink. |
| `JsonStreamCallback` / `JsonStreamUserData` | `StreamWriteCallback` / `void*` | `nullptr` | — | — | — | Yes | Enable chunked in-memory JSON streaming sink. |

---

## 5. Pattern Collision Linter, JSON Schema v1 & Canonical Parity

### Pattern Collision Linter

When `LintPatterns == true`, `Sx::Dumper` runs an O(1)-clear per-class `PatternCollisionTable` across every class's fields and methods:
- In **`Advanced`**, any field or method whose canonical pattern matches another member in the same class is annotated with `// [COLLISION xN]` (where `N` is the collision multiplicity), warning you immediately that a runtime `FieldQuery::Pattern(...).Unique()` / `MethodQuery::Pattern(...).Unique()` would be ambiguous and needs `.Nth(...)` or additional constraints.
- In **`Json`**, every field and method emits `"unique": true` or `"unique": false`, and `Result::PatternCollisions` / `ClassSummary::PatternCollisions` records exact totals.

### 1:1 Canonical Pattern Parity with `API/`

`Sx::Dumper` emits the **exact same unquoted canonical syntax** expected by `Sx::Field::Pattern()`, `Sx::Method::Pattern()`, `Sx::Class::FieldPattern()`, `FieldQuery::Pattern()`, and `MethodQuery::Pattern()`:
- **Field:** `{private, Single, health}` or `{private, Single, nullptr}` (when the identifier is obfuscated according to `Sx::NameClassifier`).
- **Method:** `{public, Void, TakeDamage, {Single}}` or `{public, Void, nullptr, {Single, Vector3}}`.
- **Class:** `{{private, Single, nullptr}, {public, Int32, nullptr}}`.
- **Type Rules:** Enum types normalize to `ENUM`; open generic params (`Var`/`MVar`) normalize to `nullptr`; `ByRef` preserves trailing `&`; `SzArray` (`T[]`) stays distinct from multi-dimensional `Array` (`T[,]`).

### Streamed JSON Schema v1 Layout

- `schemaVersion`: `1`
- `meta`: `game`, `version`, `unityVersion`, `platform`, `arch`, `moduleName`, `moduleBase`
- `images[]`: `{ index, name, classCount }`
- `classes[]`: class identity (`id`, `classIndex`, `image`, `namespace`, `name`, `fullName`, `declaringType`, `parent`, `interfaces[]`, `flags`, `token`, `instanceSize`, `isEnum`, `isValueType`, `isInterface`, `fieldPattern`), `fields[]` (`name`, `type`, `offset`, `flags`, `isStatic`, `isLiteral`, `literalValue`, `pattern`, `unique`), `methods[]` (`name`, `returnType`, `params[]`, `rva`, `va`, `slot`, `flags`, `isStatic`, `isVirtual`, `pattern`, `unique`), `properties[]`, and `events[]`.

---

## 6. Zero-Pip Offline CLI (`tools/sx_cli.py`)

`tools/sx_cli.py` requires **Python 3.10+ standard library ONLY** (**zero `pip install`**, works identically on Windows, Linux, and macOS) and consumes JSON Schema v1 dumps produced by `Sx::Dumper::Json()`, `RunPipeline()`, or `DevBridge`.

### Exit Codes

| Exit Code | Meaning |
| --- | --- |
| `0` | Subcommand succeeded (`diff`, `sdkgen`, `export`, `connect` RPC/dump/clean REPL exit). |
| `1` | Runtime connection, HTTP/socket, or JSON-RPC error response in `connect` (unhandled I/O or malformed dump JSON in `diff`/`sdkgen`/`export` also exits non-zero). |
| `2` | Invalid CLI arguments (`argparse`) or invalid `--params` JSON in `connect`. |

---

### Subcommand 1: `diff` — Semantic Update Matcher & Broken Binding Report

Tracks renamed and BeeByte/Obfuz-obfuscated classes, fields, and methods across game updates using a two-pass semantic matcher:
- **Pass 1:** Exact anchors for non-obfuscated classes (matching `Sx::NameClassifier` heuristics: non-ASCII, confusables `[Il1O0o]`, BeeByte uppercase patterns, and high-entropy uppercase identifiers).
- **Pass 2:** Greedy globally-unique bipartite matching scored on normalized parent (`0.16`), interface set Jaccard (`0.10`), field type multiset Jaccard + ordered field sequence LCS (`0.34`), method signature multiset Jaccard (`0.26`), instance size / field offset / token stability (`0.10`), and image / declaring-type context (`0.04`). Enums score on literal values (`0.60`), non-obfuscated `(name, value)` pairs (`0.25`), image (`0.10`), and token (`0.05`).
- **Member Matching:** Matches fields & methods inside paired classes via (1) exact non-obfuscated name, (2) unique canonical pattern (`confidence: 0.96`), and (3) normalized structural type/signature + offset/vtable-slot/index proximity.

```bash
python tools/sx_cli.py diff <old_dump> <new_dump> [--out <report.json>] [--bindings <bindings.json>] [--min-confidence 0.55]
```

| Argument / Flag | Required | Default | Description |
| --- | :---: | --- | --- |
| `old_dump` | Yes | — | Baseline (older) `dump.json`. |
| `new_dump` | Yes | — | Target (newer) `dump.json`. |
| `--out <path>` | No | `None` | Writes full JSON report (`schemaVersion: 1`, `oldMeta`, `newMeta`, `summary`, `classRenames`, `fieldRenames`, `methodRenames`, `removedClasses`, `addedClasses`, `brokenBindings`). |
| `--bindings <path>` | No | `None` | Validates a bindings/overrides JSON manifest against `new_dump`, emitting severity-tagged `renamed`, `owner_renamed`, `offset_shifted`, `ambiguous`, `missing_class`, and `missing` entries. |
| `--min-confidence <float>` | No | `0.55` | Minimum Pass 2 semantic match score (`0.0`–`1.0`). |

---

### Subcommand 2: `sdkgen` — C++20 `Sx::Mirror` & `constexpr` Offsets Generator (+ `--matrix`)

Generates warning-free (`/W4 /WX`) C++20 headers from one dump or a **cross-platform `--matrix` intersection** across Windows, Android, Linux, and iOS dumps.

```bash
python tools/sx_cli.py sdkgen <dump> --out <file_or_dir> [--matrix <dump2> ...] [--filter <csv>] [--mode mirror|offsets] [--include-header include.h] [--namespace GameSDK]
```

| Argument / Flag | Required | Default | Description |
| --- | :---: | --- | --- |
| `dump` | Yes | — | Primary `dump.json`. |
| `--out <path>` | Yes | — | Single `.h`/`.hpp`/`.hxx` file path, OR a directory (generates one `.hpp` per namespace plus umbrella `SDK.hpp`). |
| `--matrix <dump2> [dump3 ...]` | No | `[]` | Additional platform dumps for cross-platform alignment: warns on stripped members (`// [MATRIX WARNING]`), logs per-platform offsets (`// [MATRIX OFFSETS]`), and synthesizes parenthesized `::Sx::ClassQuery{}` builders proven unique across **every** supplied platform dump. |
| `--filter <csv>` | No | `None` | Comma-separated case-insensitive substring filter matched against image, namespace, class name, and fullName (compiler-generated types excluded). |
| `--mode <mirror\|offsets>` | No | `mirror` | `mirror`: emits `Sx::Mirror<T, Base>` structs (`SX_MIRROR_CLASS`, `SX_MIRROR_FIELD`, `SX_MIRROR_STATIC_FIELD`, `SX_MIRROR_METHOD`, `SX_MIRROR_STATIC_METHOD`, `enum class`, automatic `FieldQuery::Nth` / `MethodQuery::Nth` disambiguation for colliding patterns, and C++/Win32/Mirror reserved-name escaping). `offsets`: emits pure `inline constexpr` `kToken`, `kInstanceSize`, `Fields::*`, and `Methods::*_RVA` namespaces. |
| `--include-header <path>` | No | `include.h` | Include path emitted in `#include "..."` for `mirror` mode. |
| `--namespace <ns>` | No | `GameSDK` | Root C++ namespace for generated code. |

---

### Subcommand 3: `export` — 6-Target Reverse-Engineering Script Exporter

Exports deduplicated method RVAs, sanitized symbol names, signatures, canonical patterns, vtable slots, and field offsets to all **6 major RE suites**:

```bash
python tools/sx_cli.py export --target <ida|ghidra|binja|x64dbg|ce|frida> <dump> --out <path> [--filter <csv>]
```

| Argument / Flag | Required | Default | Description |
| --- | :---: | --- | --- |
| `--target` | Yes | — | One of `ida`, `ghidra`, `binja`, `x64dbg`, `ce`, `frida`. |
| `dump` | Yes | — | Input `dump.json`. |
| `--out <path>` | Yes | — | Output script file path. |
| `--filter <csv>` | No | `None` | Optional comma-separated substring filter on image/namespace/class name. |

| `--target` | Format | Generated Script Capabilities |
| --- | --- | --- |
| `ida` | IDAPython (`.py`) | Creates missing functions (`ida_funcs.add_func`), sets forced names (`ida_name.set_name`), attaches repeatable comments (`idc.set_func_cmt`) with signature, pattern & vtable slot. |
| `ghidra` | Ghidra Python (`.py`) | Creates functions/labels (`createFunction`/`createLabel`) and attaches `PLATE_COMMENT` signatures & patterns via `currentProgram`. |
| `binja` | Binary Ninja Python (`.py`) | Creates user functions (`create_user_function`), defines `SymbolType.FunctionSymbol`, and sets function comments on `bv`. |
| `x64dbg` | x64dbg Script (`.txt`) | Emits `lblset <module>+<RVA>, "<sym>"` and `cmtset <module>+<RVA>, "<sig>"` commands ending with `ret`. |
| `ce` | Cheat Engine Lua (`.lua`) | Populates `SxModule`, `SxMethods`, `SxOffsets` tables and calls `SxRegisterSymbols()` (`registerSymbol`). |
| `frida` | Frida JS Helper (`.js`) | Exports `SX_DUMP` and `SxFrida` helper with `.moduleBase()`, `.rva()`, `.addr()`, `.offset()`, `.hook()`, `.readInt32()`, `.readFloat()`, `.readPointer()`. |

---

### Subcommand 4: `connect` — Live `Sx::DevBridge` REPL, RPC & Streaming Dump Client

```bash
python tools/sx_cli.py connect <host:port> [--token <str>] [--cmd <method>] [--params <json>] [--dump-out <path>] [--dump-mode json|advanced|normal] [--check-root] [--timeout 15.0]
```

| Argument / Flag | Required | Default | Description |
| --- | :---: | --- | --- |
| `host` | Yes | — | Target `host:port` or `http://...` URL (e.g., `127.0.0.1:9229`). |
| `--token <str>` | No | `None` | Bearer (`Authorization: Bearer <token>`) and `?token=` authentication token. |
| `--cmd <method>` | No | `None` | Single-shot JSON-RPC 2.0 method call (see all 13 methods in [DevBridgeAndTooling.md](DevBridgeAndTooling.md)). |
| `--params <json>` | No | `None` | JSON object string passed as `params` to `--cmd`. |
| `--dump-out <path>` | No | `None` | Streams live dump from `GET /dump` in 64 KiB chunks directly to host disk (auto-extends timeout to `>= 120s`). |
| `--dump-mode <mode>` | No | `json` | `json`, `advanced`, or `normal` (used with `--dump-out`). |
| `--check-root` | No | `False` | Also verifies `GET /` before invoking `--cmd`. |
| `--timeout <sec>` | No | `15.0` | HTTP request timeout in seconds. |

**Interactive REPL Commands** (when neither `--cmd` nor `--dump-out` is passed): `ping`, `info`, `logs`, `hooks`, `telemetry`, `images`, `scenes`, `search <query>`, `inspect <ClassFullName>`, `query <json_params>`, `dump [json|advanced|normal] [out_file]`, `rpc <method> [json_params]`, `help`, `quit` (`exit`, `q`).

---

## 7. Real-World C++20 & CLI Workflows

### Example 1: Single-Pass Multi-Sink Pipeline (Zero `Sx::Init()` Required)

```cpp
#include "./SxIL2CPP_v2/dumper.h"
#include <cstdio>

void DumpAllFormatsOnce(const char* writableDir) {
    Sx::Dumper::PipelineOptions pipe{};
    pipe.ImageFilter     = "Assembly-CSharp"; // nullptr dumps all loaded assemblies
    pipe.NormalPath      = writableDir;       // -> dump-<ver>.cs
    pipe.AdvancedPath    = writableDir;       // -> dump-advanced-<ver>.cs
    pipe.JsonPath        = writableDir;       // -> dump-<ver>.json
    pipe.LintPatterns    = true;              // annotates // [COLLISION xN] & "unique": false
    pipe.CompactJson     = false;
    pipe.Log             = [](const char* line) { std::printf("[Dumper] %s\n", line); };
    pipe.CallbackSink    = [](const Sx::Dumper::ClassSummary& cls, void* /*ud*/) {
        if (cls.PatternCollisions > 0) {
            std::printf("  collision warning: %s (%u colliding patterns)\n",
                        cls.FullName, cls.PatternCollisions);
        }
    };

    Sx::Dumper::PipelineResult res = Sx::Dumper::RunPipeline(pipe);
    if (!res) {
        std::printf("Dump failed: %s\n", res.Error);
        return;
    }
    std::printf("Walked %u images, %u classes (%u skipped, %u collisions) in %.2fs\n",
                res.Images, res.Classes, res.Skipped, res.PatternCollisions, res.Seconds);
}
```

### Example 2: End-to-End Patch-Day Diff → Cross-Platform `--matrix` SDK Gen → RE Scripts

```bash
# 1. Stream live dumps from Android & iOS over USB without touching device storage
adb forward tcp:9229 tcp:9229
python tools/sx_cli.py connect 127.0.0.1:9229 --dump-out dumps/android_v2.json

iproxy 9229 9229
python tools/sx_cli.py connect 127.0.0.1:9229 --dump-out dumps/ios_v2.json

# 2. Diff v1 vs v2 to track BeeByte renames & detect broken bindings
python tools/sx_cli.py diff dumps/win_v1.json dumps/win_v2.json \
    --bindings config/bindings.json \
    --out reports/v2_diff.json \
    --min-confidence 0.60

# 3. Generate a single cross-platform C++20 Sx::Mirror SDK verified unique on Win + Android + iOS
python tools/sx_cli.py sdkgen dumps/win_v2.json \
    --matrix dumps/android_v2.json dumps/ios_v2.json \
    --out include/GameSDK/ \
    --filter "Game.,Assembly-CSharp" \
    --mode mirror \
    --include-header "./SxIL2CPP_v2/include.h" \
    --namespace GameSDK

# 4. Generate IDA, Ghidra, Binary Ninja, and Frida scripts from the same dump.json
python tools/sx_cli.py export --target ida    dumps/win_v2.json     --out re/ida_script.py    --filter "Assembly-CSharp"
python tools/sx_cli.py export --target ghidra dumps/win_v2.json     --out re/ghidra_script.py --filter "Assembly-CSharp"
python tools/sx_cli.py export --target binja  dumps/win_v2.json     --out re/binja_script.py  --filter "Assembly-CSharp"
python tools/sx_cli.py export --target frida  dumps/android_v2.json --out re/sx_frida.js      --filter "Game."
```
