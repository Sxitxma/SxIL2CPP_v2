---
title: Offline CLI (tools/sx_cli.py)
tags:
  - tooling
  - cli
  - python
  - diff
  - sdkgen
  - export
  - devbridge
  - obfuscation
aliases:
  - sx_cli.py
  - Offline CLI
  - sx_cli
layer: tooling
header: tools/sx_cli.py
namespace: Host CLI (Python 3.10+ stdlib)
toggle: Always available (host tool, zero pip install)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Offline CLI (`tools/sx_cli.py`)

## Plain-English Overview

`tools/sx_cli.py` is the unified host-side companion CLI for **SxIL2CPP_v2**. Written strictly with the **Python 3.10+ standard library** (`zero pip install`, zero external packages), it runs identically on Windows, Linux, and macOS and turns JSON Schema v1 dumps produced by [Dumper Pipeline](Dumper%20Pipeline.md) or [DevBridge](DevBridge.md) into actionable reverse-engineering deliverables:

1. **`diff`** — Semantically matches renamed and BeeByte-obfuscated classes, fields, and methods across game updates and outputs a **Broken Binding Report**.
2. **`sdkgen`** — Generates warning-free (`/W4 /WX`) C++20 [Sx::Mirror](../03%20-%20API%20&%20Reflection/Mirror.md) or `constexpr` offset headers, with **`--matrix` cross-platform intersection** that synthesizes [Sx::ClassQuery](../03%20-%20API%20&%20Reflection/Query%20v2.md) builders proven unique across Windows, Android, and iOS simultaneously.
3. **`export`** — Generates ready-to-load symbol/comment/offset scripts for **6 reverse-engineering tools**: IDA Pro, Ghidra, Binary Ninja, x64dbg, Cheat Engine, and Frida.
4. **`connect`** — Zero-dependency HTTP JSON-RPC 2.0 client, interactive REPL, and streaming dump downloader for a live [DevBridge](DevBridge.md) server.

> [!NOTE]
> **Host Requirements & Target Platform Compatibility**
> - **Location:** `tools/sx_cli.py`
> - **Dependencies:** Python **3.10+** standard library only (`argparse`, `json`, `urllib.request`, `hashlib`, `re`, `pathlib`, etc.) — **zero `pip install`**.
> - **Input Format:** JSON Schema v1 files from `Sx::Dumper::Json()`, `Sx::Dumper::RunPipeline()`, or `DevBridge` `GET /dump?mode=json`.
> - **Target Dumps Supported:** Dumps from all 4 platforms — **Windows** (`x64`/`x86`), **Linux** (`x64`/`arm64`), **Android** (`arm64`/`arm32`/`x86_64`/`x86`), and **iOS** (`arm64`/`arm64e`).

---

## Complete Subcommand & Flag Reference

### 1. `diff` — Semantic Update Matcher & Broken Binding Report

Matches classes, fields, and methods between two game builds even when 100% of symbol names are randomized by BeeByte or Obfuz. Uses a two-pass engine:
- **Pass 1:** Exact anchors for non-obfuscated classes (using the same obfuscation classifier heuristics as [NameClassifier](../03%20-%20API%20&%20Reflection/NameClassifier.md)).
- **Pass 2:** Greedy globally-unique bipartite matching scored on normalized parent type (`0.16`), interface set Jaccard (`0.10`), field type multiset Jaccard + ordered field sequence LCS (`0.34`), method signature multiset Jaccard (`0.26`), instance size / field offsets / token stability (`0.10`), and image / declaring-type context (`0.04`); enums are scored on literal value sets (`0.60`), non-obfuscated `(name, value)` pairs (`0.25`), image (`0.10`), and token (`0.05`).
- **Member Matching:** Matches fields and methods inside each paired class by (1) exact non-obfuscated name, (2) unique canonical pattern (`confidence: 0.96`), then (3) structural type/signature + offset/slot/index proximity.

```bash
python tools/sx_cli.py diff <old_dump> <new_dump> [options]
```

| Argument / Flag | Required | Default | Description |
|---|---|---|---|
| `old_dump` | Yes | — | Path to the baseline (older) `dump.json`. |
| `new_dump` | Yes | — | Path to the target (newer) `dump.json`. |
| `--out <path>` | No | `None` | Write full JSON diff report (`schemaVersion: 1`, `summary`, `classRenames`, `fieldRenames`, `methodRenames`, `removedClasses`, `addedClasses`, `brokenBindings`). |
| `--bindings <path>` | No | `None` | Validate a bindings/overrides JSON manifest against `new_dump` and report `renamed`, `owner_renamed`, `offset_shifted`, `ambiguous`, `missing_class`, or `missing` items. |
| `--min-confidence <float>` | No | `0.55` | Minimum semantic match score (`0.0`–`1.0`) for Pass 2 class pairing. |

### 2. `sdkgen` — C++20 `Sx::Mirror` & `constexpr` Offsets Generator (+ `--matrix`)

Generates compile-clean C++20 headers from one primary dump or an intersection of multiple platform dumps (`--matrix`).

```bash
python tools/sx_cli.py sdkgen <dump> --out <file_or_dir> [options]
```

| Argument / Flag | Required | Default | Description |
|---|---|---|---|
| `dump` | Yes | — | Path to primary `dump.json`. |
| `--out <path>` | Yes | — | Single `.h`/`.hpp`/`.hxx` file path, OR a directory (emits one `.hpp` per namespace + umbrella `SDK.hpp`). |
| `--matrix <dump2> [dump3 ...]` | No | `[]` | Additional platform `dump.json` files (e.g., Android + iOS). Aligns classes semantically across platforms, warns on platform-stripped members (`[MATRIX WARNING]`), logs per-platform offsets (`[MATRIX OFFSETS]`), and synthesizes parenthesized `Sx::ClassQuery` expressions proven unique across **all** supplied dumps. |
| `--filter <csv>` | No | `None` | Comma-separated case-insensitive substring filter matched against image, namespace, class name, and fullName (compiler-generated types excluded automatically). |
| `--mode <mirror\|offsets>` | No | `mirror` | `mirror`: emits `Sx::Mirror<T, Base>` structs (`SX_MIRROR_CLASS`, `SX_MIRROR_FIELD`, `SX_MIRROR_STATIC_FIELD`, `SX_MIRROR_METHOD`, `SX_MIRROR_STATIC_METHOD`, `enum class`, automatic `FieldQuery::Nth`/`MethodQuery::Nth` collision disambiguation). `offsets`: emits pure `inline constexpr` `kToken`, `kInstanceSize`, `Fields::*`, and `Methods::*_RVA` namespaces. |
| `--include-header <path>` | No | `include.h` | Header path emitted in `#include "..."` for `mirror` mode. |
| `--namespace <ns>` | No | `GameSDK` | Root C++ namespace for generated code. |

> [!TIP]
> **Obfuscated & Colliding Member Handling in `sdkgen`**
> - **Obfuscated class names:** Synthesizes a parenthesized `::Sx::ClassQuery{}` combining `.Inherits()`, `.Implements()`, `.HasFieldMultiset()`, `.HasMethod()`, `.IsValueType()`, optional `.HasFieldCount()`, and `.Unique()`, simulated against every dump in `--matrix` to prove uniqueness.
> - **Obfuscated fields/methods:** Uses `FieldQuery{}.Pattern("...").Unique()` / `MethodQuery{}.Pattern("...").Unique()` when unique and consistent across all matrix dumps; falls back automatically to `.Nth(rank)` with a `// [LINTER WARNING]` comment on pattern collisions or overloads.
> - **Safe C++ identifiers:** Escapes C++ keywords, Windows macro collisions (`min`, `max`, `GetObject`, `SendMessage`, `Yield`, etc.), and `Sx::Mirror` reserved member names (`Raw`, `Valid`, `Cast`, `As`, `New`, etc.), hashing obfuscated symbols into deterministic `ObfClass_<sha1>` / `field_<sha1>` identifiers.

### 3. `export` — 6-Target Reverse-Engineering Script Exporter

Exports deduplicated method RVAs, sanitized symbols, signatures, canonical patterns, vtable slots, and instance field offsets for all 6 major RE suites.

```bash
python tools/sx_cli.py export --target <target> <dump> --out <path> [--filter <csv>]
```

| Argument / Flag | Required | Default | Description |
|---|---|---|---|
| `--target` | Yes | — | One of `ida`, `ghidra`, `binja`, `x64dbg`, `ce`, `frida`. |
| `dump` | Yes | — | Path to `dump.json`. |
| `--out <path>` | Yes | — | Destination script path. |
| `--filter <csv>` | No | `None` | Optional comma-separated substring filter on image/namespace/class name. |

#### Export Target Matrix

| `--target` | Output Format | What the Generated Script Does |
|---|---|---|
| `ida` | IDAPython (`.py`) | Creates missing functions (`ida_funcs.add_func`), applies forced names (`ida_name.set_name`), and writes signature + canonical pattern + vtable slot repeatable comments (`idc.set_func_cmt`). |
| `ghidra` | Ghidra Python (`.py`) | Creates functions or labels (`createFunction`/`createLabel`) and attaches `PLATE_COMMENT` signatures & patterns via `currentProgram`. |
| `binja` | Binary Ninja Python (`.py`) | Creates user functions (`create_user_function`), defines `SymbolType.FunctionSymbol`, and annotates comments on `bv`. |
| `x64dbg` | x64dbg Script (`.txt`) | Emits `lblset <module>+<RVA>, "<sym>"` and `cmtset <module>+<RVA>, "<sig>"` commands ending with `ret`. |
| `ce` | Cheat Engine Lua (`.lua`) | Populates `SxModule`, `SxMethods`, `SxOffsets` tables and invokes `SxRegisterSymbols()` (`registerSymbol`) automatically. |
| `frida` | Frida JS/TS Helper (`.js`) | Exports `SX_DUMP` and `SxFrida` helper object with `.moduleBase()`, `.rva()`, `.addr()`, `.offset()`, `.hook()`, `.readInt32()`, `.readFloat()`, `.readPointer()`. |

### 4. `connect` — Live `Sx::DevBridge` REPL, Single-Shot RPC & Dump Client

Connects directly to a running [DevBridge](DevBridge.md) instance (local PC, `adb forward` Android USB, or `iproxy` iOS USB) using `Authorization: Bearer <token>` and `?token=` headers.

```bash
python tools/sx_cli.py connect <host:port> [options]
```

| Argument / Flag | Required | Default | Description |
|---|---|---|---|
| `host` | Yes | — | Target `host:port` or URL (e.g., `127.0.0.1:9229`). |
| `--token <str>` | No | `None` | Optional Bearer / query authentication token. |
| `--cmd <method>` | No | `None` | Single-shot JSON-RPC 2.0 method name (e.g., `info`, `classes.search`, `object.inspect`). |
| `--params <json>` | No | `None` | JSON object string passed as `params` to `--cmd`. |
| `--dump-out <path>` | No | `None` | Stream dump directly from `GET /dump` to disk (64 KiB chunks, zero device storage needed on mobile!). |
| `--dump-mode <mode>` | No | `json` | Dump mode for `--dump-out`: `json`, `advanced`, or `normal`. |
| `--check-root` | No | `False` | Also verify `GET /` (embedded Web UI) before invoking `--cmd`. |
| `--timeout <sec>` | No | `15.0` | HTTP request timeout in seconds (streaming dumps automatically extend to `>= 120s`). |

#### Interactive REPL Commands (`connect` without `--cmd` / `--dump-out`)

| REPL Command | Maps to RPC / Route | Example |
|---|---|---|
| `ping` / `info` / `logs` | `ping`, `info`, `logs.recent` | `info` |
| `hooks` / `telemetry` | `hooks.list`, `hooks.telemetry` | `telemetry` |
| `images` / `scenes` | `images.list`, `scenes.list` | `scenes` |
| `search <query>` | `classes.search` | `search Player` |
| `inspect <ClassFullName>` | `class.inspect` | `inspect Game.PlayerController` |
| `query <json_params>` | `query.run` | `query {"inherits":"MonoBehaviour","fieldTypes":["Single"]}` |
| `dump [json\|advanced\|normal] [out]` | `GET /dump?mode=...` | `dump json live.json` |
| `rpc <method> [json_params]` | Any JSON-RPC 2.0 method | `rpc object.inspect {"handle":"h_1"}` |
| `help` / `quit` (`exit`, `q`) | Built-in | `quit` |

---

## Real-World Workflow Examples

### Patch-Day Update Diff + Cross-Platform SDK Regeneration

```bash
# 1. Diff v1.4 vs v1.5 and check which bindings broke
python tools/sx_cli.py diff dumps/v1.4.json dumps/v1.5.json \
    --bindings config/my_bindings.json \
    --out reports/v1.5_diff.json \
    --min-confidence 0.60

# 2. Generate cross-platform Sx::Mirror SDK proven unique across Win64 + Android + iOS
python tools/sx_cli.py sdkgen dumps/win64_v1.5.json \
    --matrix dumps/android_arm64_v1.5.json dumps/ios_arm64_v1.5.json \
    --out include/GameSDK/ \
    --filter "Assembly-CSharp" \
    --mode mirror \
    --include-header "./SxIL2CPP_v2/include.h" \
    --namespace MyGameSDK

# 3. Export symbols for IDA and Frida
python tools/sx_cli.py export --target ida   dumps/win64_v1.5.json --out re/ida_v1.5.py   --filter "Assembly-CSharp"
python tools/sx_cli.py export --target frida dumps/android_arm64_v1.5.json --out re/frida.js --filter "Game."
```

### Live Android / iOS USB Extraction via `connect`

```bash
# Android USB: adb forward tcp:9229 tcp:9229
# iOS USB:     iproxy 9229 9229

# Stream dump.json straight from device RAM to host PC
python tools/sx_cli.py connect 127.0.0.1:9229 --token dev-secret --dump-out dumps/ios_live.json

# Run a single-shot structural query on the live game
python tools/sx_cli.py connect 127.0.0.1:9229 --token dev-secret \
    --cmd query.run --params '{"inherits":"MonoBehaviour","fieldCountMin":5}'
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Beware C++ `<:` Digraphs in Generated Code**
> `sdkgen` explicitly wraps generated `::Sx::ClassQuery{}`, `::Sx::FieldQuery{}`, and `::Sx::MethodQuery{}` expressions in parentheses (e.g., `(::Sx::ClassQuery{}...)`) so macro arguments never split on commas inside initializer lists and `<::Sx::...` never triggers C++ `<:` digraph parsing errors. Keep parenthesized expressions intact when hand-editing generated SDKs.

> [!TIP]
> **Use `--matrix` Early When Shipping Multi-Platform Mods**
> Unity's Managed Stripping Level often strips platform-specific methods or shifts struct padding between Win64, Android ARM64, and iOS ARM64. Passing all platform dumps via `--matrix` catches stripped members at codegen time instead of runtime.

---

## Cross-References (XRefs)

- **Dump Producers:** [Dumper Pipeline](Dumper%20Pipeline.md) · [DevBridge](DevBridge.md)
- **Generated C++20 Targets:** [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md) · [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) · [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [Profile](../02%20-%20Platform%20&%20Core/Profile.md) · [NameClassifier](../03%20-%20API%20&%20Reflection/NameClassifier.md)
- **Concepts:** [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
- **Recipes:** [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md) · [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
