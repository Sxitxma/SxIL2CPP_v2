# Runtime Dumpers (`Sx::Dumper`) & Offline CLI (`tools/sx_cli.py`)

`Sx::Dumper` extracts live IL2CPP assemblies, classes, field offsets, method RVAs, attributes, and match patterns directly from a running game. Its companion CLI `tools/sx_cli.py` runs offline with Python 3.10+ (zero `pip install`) to diff game updates, generate C++20 headers, export scripts for reverse-engineering tools, and talk to `Sx::DevBridge`.

Include `#include "./SxIL2CPP_v2/dumper.h"` (or `#include "./SxIL2CPP_v2/include.h"`). Controlled by `SX_ENABLE_DUMPER` (default `1` in `config.h`).

> [!TIP]
> `Sx::Dumper` is 100% standalone — it works with or without `Sx::Init()`, streams through small flat buffers (~6 MiB peak RAM, safe on iOS), and keeps zero mutable global state.

> **See also:** [All 80 Features Index](APIReference.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) · [BinaryAnalysis.md](BinaryAnalysis.md)

## Feature Guides

Each dumping and offline workflow tool below has its own short guide with quick examples. For the full catalog, see the [All 80 Features Index](APIReference.md).

| Feature Guide | Header / Tool | What it covers |
| --- | --- | --- |
| [Runtime Dumpers (`Sx::Dumper`)](features/tooling/Dumper.md) | `Dumper/Dumper.hpp`, `Dumper/DumperCommon.hpp` | `Normal`, `Advanced`, `Json`, `StreamJsonToCallback`, and `RunPipeline` |
| [Offline CLI (`tools/sx_cli.py`)](features/tooling/OfflineCLI.md) | `tools/sx_cli.py` | Zero-pip `diff`, `sdkgen`, `export` (6 RE tools), and `connect` |

---

## 1. Runtime Dumpers (`Dumper/Dumper.hpp` & `Dumper/DumperCommon.hpp`)

`Dumper/Dumper.hpp` exposes the 5 dumping entry points and their options structs; `Dumper/DumperCommon.hpp` defines the shared `Result`, `PipelineResult`, `ClassSummary`, and callback types (`LogCallback`, `StreamWriteCallback`, `ClassSummaryCallback`). Use them to dump readable C# headers, machine-readable JSON for `tools/sx_cli.py`, or stream JSON directly over USB with zero disk writes. → Full guide: [Runtime Dumpers (`Sx::Dumper`)](features/tooling/Dumper.md)

| Entry point (`Sx::Dumper`) | Output | What it produces |
| --- | --- | --- |
| `Normal(path, opts)` | `dump[-<ver>].cs` | Fast C# pseudo-header with classes, fields + hex offsets, properties, and method RVAs |
| `Advanced(path, opts)` | `dump-advanced[-<ver>].cs` | Adds `[Attribute]` values, field/method match patterns, vtable slots, tokens, and collision lint |
| `Json(path, opts)` | `dump[-<ver>].json` | Streamed JSON Schema v1 used by `tools/sx_cli.py` (`diff`, `sdkgen`, `export`) |
| `StreamJsonToCallback(cb, ud, opts)` | In-memory chunks | Streams exact JSON Schema v1 to a callback with zero disk I/O (used by `DevBridge`) |
| `RunPipeline(opts)` | 1–5 sinks in one pass | Walks IL2CPP metadata once and feeds `Normal`, `Advanced`, `Json`, `CallbackSink`, and `JsonStreamCallback` together |

### Common Options (`NormalOptions`, `AdvancedOptions`, `JsonOptions`, `PipelineOptions`)

| Option | Default | Applies to | What it controls |
| --- | --- | --- | --- |
| `ModuleName` | `SX_GAME_ASSEMBLY_NAME` | All | Target binary (`GameAssembly.dll`, `libil2cpp.so`, `UnityFramework`) |
| `ImageFilter` | `nullptr` | All | Only dump images containing this substring (e.g. `"Assembly-CSharp"`); `nullptr` = all |
| `VersionInFileName` | `true` | All | Appends `-<Application.version>` when `outputPath` is a folder |
| `ParameterDefaults` | `true` | All | Reads default parameter values via reflection |
| `Log` | `nullptr` | All | `void(*)(const char* line)` progress/error callback |
| `Attributes` / `AttributeValues` | `true` | `Advanced`, `Pipeline` | Emits `[Attribute]` lines and field values (set `false` for strictly read-only early boot) |
| `FieldPatterns` / `MethodPatterns` | `true` | `Advanced`, `Json`, `Pipeline` | Emits exact match patterns accepted by `Sx::FieldQuery` / `MethodQuery` |
| `LintPatterns` | `true` | `Advanced`, `Json`, `Pipeline` | Flags colliding patterns inside a class (`// [COLLISION xN]` in `.cs`, `"unique": false` in `.json`) |
| `ObfWrapPatterns` | `false` | `Advanced`, `Pipeline` | Wraps emitted patterns in `OBF(R"({...})")` |
| `Compact` / `CompactJson` | `false` | `Json` / `Pipeline` | Single-line minified JSON (`true`) vs indented (`false`) |
| `NormalPath` / `AdvancedPath` / `JsonPath` | `nullptr` | `Pipeline` | Enable any subset of file outputs (`nullptr` = off) |
| `CallbackSink` / `JsonStreamCallback` | `nullptr` | `Pipeline` | Per-class `ClassSummary` callback and chunked JSON stream callback |

**Must know:**

- **Mobile paths:** Never pass `"./"` on Android or iOS — pass `Sx::Platform::Paths::WritableDir().c_str()` or stream straight to your PC via `DevBridge`.
- **Single-pass pipeline:** Prefer `RunPipeline()` whenever you need more than one format so IL2CPP metadata is only walked once.
- **Pattern collision lint:** When `LintPatterns == true`, any duplicate pattern in the same class is tagged `// [COLLISION xN]` (`.cs`) or `"unique": false` (`.json`), telling you a runtime query needs `.Nth(...)` or extra filters (see [ResolverAndPatterns.md](ResolverAndPatterns.md)).

### Quick C++ Examples

**1. Dump JSON for `sx_cli.py`:**

```cpp
#include "./SxIL2CPP_v2/dumper.h"
#include <cstdio>

void DumpGameJson(const char* outDir) {
    Sx::Dumper::JsonOptions opts{};
    opts.ImageFilter  = "Assembly-CSharp"; // nullptr = all images
    opts.LintPatterns = true;

    Sx::Dumper::Result res = Sx::Dumper::Json(outDir, opts);
    if (res) {
        std::printf("Wrote %u classes (%u collisions) -> %s\n", res.Classes, res.PatternCollisions, res.Path);
    }
}
```

**2. Single-pass multi-format pipeline + collision callback:**

```cpp
#include "./SxIL2CPP_v2/dumper.h"
#include <cstdio>

void DumpAllInOnePass(const char* outDir) {
    Sx::Dumper::PipelineOptions pipe{};
    pipe.ImageFilter  = "Assembly-CSharp";
    pipe.NormalPath   = outDir;
    pipe.AdvancedPath = outDir;
    pipe.JsonPath     = outDir;
    pipe.CallbackSink = [](const Sx::Dumper::ClassSummary& cls, void*) {
        if (cls.PatternCollisions > 0) {
            std::printf("[warn] %s has %u colliding patterns\n", cls.FullName, cls.PatternCollisions);
        }
    };
    Sx::Dumper::PipelineResult res = Sx::Dumper::RunPipeline(pipe);
    std::printf("Done=%d classes=%u time=%.2fs\n", (bool)res, res.Classes, res.Seconds);
}
```

**3. Stream JSON in memory with zero disk I/O:**

```cpp
#include "./SxIL2CPP_v2/dumper.h"
#include <string>

std::string CaptureJsonInMemory() {
    std::string json;
    Sx::Dumper::JsonOptions opts{};
    opts.ImageFilter = "Assembly-CSharp";
    opts.Compact     = true;
    Sx::Dumper::StreamJsonToCallback(
        [](const char* data, size_t len, void* ud) { static_cast<std::string*>(ud)->append(data, len); },
        &json, opts);
    return json;
}
```

---

## 2. Zero-Pip Offline CLI (`tools/sx_cli.py`)

`tools/sx_cli.py` uses only the Python 3.10+ standard library (no `pip install`). It reads `dump.json` files from `Sx::Dumper::Json` or `DevBridge` and handles update diffing, C++ SDK generation, RE script export, and live remote debugging. → Full guide: [Offline CLI (`tools/sx_cli.py`)](features/tooling/OfflineCLI.md)

| Subcommand | What it does |
| --- | --- |
| `diff` | Tracks renamed/obfuscated classes, fields, and methods across two game versions + validates bindings |
| `sdkgen` | Generates C++20 `Sx::Mirror` structs or `constexpr` offset headers (supports multi-platform `--matrix`) |
| `export` | Exports symbols, signatures, RVAs, and offsets to IDA, Ghidra, Binary Ninja, x64dbg, Cheat Engine, and Frida |
| `connect` | Interactive REPL, single-shot JSON-RPC, and USB dump downloader for `Sx::DevBridge` |

### `diff` — Track Game Updates & Broken Bindings

Compares an older and newer `dump.json` to match renamed or BeeByte/Obfuz-obfuscated classes and members by structure, patterns, and sizes. Optionally pass `--bindings` to get a report of renamed, shifted, ambiguous, or missing bindings.

| Flag | Default | What it does |
| --- | --- | --- |
| `old_dump` `new_dump` | *(required)* | Older baseline and newer target `dump.json` files |
| `--out <file>` | `None` | Writes full JSON report (`classRenames`, `fieldRenames`, `methodRenames`, `brokenBindings`) |
| `--bindings <file>` | `None` | Checks your bindings/overrides JSON against `new_dump` |
| `--min-confidence <f>` | `0.55` | Minimum structural match score (`0.0`–`1.0`) |

```bash
python tools/sx_cli.py diff dumps/v1.json dumps/v2.json \
    --bindings config/bindings.json \
    --out reports/v2_diff.json \
    --min-confidence 0.60
```

### `sdkgen` — Generate C++20 `Mirror` or Offset Headers

Generates warning-free C++20 headers from one `dump.json` — or passes multiple platform dumps via `--matrix` so every generated query is proven unique across Windows, Android, and iOS.

| Flag | Default | What it does |
| --- | --- | --- |
| `dump` | *(required)* | Primary `dump.json` |
| `--out <path>` | *(required)* | Single `.hpp` file, or a folder (one `.hpp` per namespace + umbrella `SDK.hpp`) |
| `--matrix <d2> ...` | `[]` | Extra platform dumps to cross-check stripped members, offsets, and query uniqueness |
| `--filter <csv>` | `None` | Comma-separated substring filter on image, namespace, or class name |
| `--mode <mirror\|offsets>` | `mirror` | `mirror` emits `Sx::Mirror` structs; `offsets` emits `inline constexpr` offset/RVA namespaces |
| `--include-header <path>` | `include.h` | Header path placed in `#include "..."` for `mirror` mode |
| `--namespace <ns>` | `GameSDK` | Root C++ namespace |

```bash
python tools/sx_cli.py sdkgen dumps/win_v2.json \
    --matrix dumps/android_v2.json dumps/ios_v2.json \
    --out include/GameSDK/ \
    --filter "Game.,Assembly-CSharp" \
    --mode mirror \
    --include-header "./SxIL2CPP_v2/include.h" \
    --namespace GameSDK
```

### `export` — Export Scripts for 6 Reverse-Engineering Tools

Generates ready-to-load symbol, signature, pattern, and offset scripts from `dump.json` (pass optional `--filter <csv>` to narrow to specific assemblies or namespaces).

| `--target` | Tool | Output |
| --- | --- | --- |
| `ida` | IDA Pro | IDAPython `.py` (creates functions, names, repeatable signature/pattern comments) |
| `ghidra` | Ghidra | Ghidra Python `.py` (functions/labels + plate comments) |
| `binja` | Binary Ninja | Python `.py` (user functions, symbols, comments) |
| `x64dbg` | x64dbg | Script `.txt` (`lblset` / `cmtset` at `<module>+<RVA>`) |
| `ce` | Cheat Engine | Lua `.lua` (`SxMethods`, `SxOffsets`, `SxRegisterSymbols()`) |
| `frida` | Frida | JS helper `.js` (`SX_DUMP` + `SxFrida.rva/addr/offset/hook/read*`) |

```bash
python tools/sx_cli.py export --target ida    dumps/win_v2.json --out re/ida_names.py    --filter "Assembly-CSharp"
python tools/sx_cli.py export --target ghidra dumps/win_v2.json --out re/ghidra_names.py --filter "Assembly-CSharp"
python tools/sx_cli.py export --target binja  dumps/win_v2.json --out re/binja_names.py  --filter "Assembly-CSharp"
python tools/sx_cli.py export --target x64dbg dumps/win_v2.json --out re/x64dbg_syms.txt --filter "Assembly-CSharp"
python tools/sx_cli.py export --target ce     dumps/win_v2.json --out re/ce_offsets.lua  --filter "Assembly-CSharp"
python tools/sx_cli.py export --target frida  dumps/android.json --out re/sx_frida.js    --filter "Game."
```

### `connect` — Live `DevBridge` REPL & USB Dump Client

Connects over HTTP to a running `Sx::DevBridge` instance (see [DevBridgeAndTooling.md](DevBridgeAndTooling.md)) to run interactive commands (`ping`, `info`, `logs`, `hooks`, `telemetry`, `images`, `scenes`, `search`, `inspect`, `query`, `dump`, `rpc`), invoke one-shot RPCs (`--cmd` + `--params`), or download a live dump straight to your PC (`--dump-out`, `--dump-mode json|advanced|normal`, `--token`, `--timeout`, `--check-root`).

```bash
# Interactive REPL (after adb forward / iproxy)
python tools/sx_cli.py connect 127.0.0.1:9229 --token local-dev-token

# Download live dump.json directly to desktop (0 phone storage used)
python tools/sx_cli.py connect 127.0.0.1:9229 --token local-dev-token --dump-out dumps/live.json --dump-mode json
```
