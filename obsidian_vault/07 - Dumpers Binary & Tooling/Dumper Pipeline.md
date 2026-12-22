---
title: Dumper Pipeline (Sx::Dumper)
tags:
  - dumper
  - tooling
  - standalone
  - patterns
  - json-schema
  - jetsam-safe
aliases:
  - Sx::Dumper
  - DumperCommon
  - RunPipeline
  - StreamJsonToCallback
layer: tooling
header: include/SxIL2CPP/Dumper/Dumper.hpp, include/SxIL2CPP/Dumper/DumperCommon.hpp
namespace: Sx::Dumper
toggle: SX_ENABLE_DUMPER (default 1)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Dumper Pipeline (`Sx::Dumper`)

## Plain-English Overview

`Sx::Dumper` is a **100% standalone, thread-safe, single-pass runtime IL2CPP dumper** that extracts every loaded assembly, class, field, offset, constant, property, event, method, RVA, vtable slot, attribute, and canonical obfuscation-resilient pattern directly from a running Unity IL2CPP game.

Unlike traditional dumpers that buffer huge syntax trees or JSON DOMs in RAM (and crash mobile apps under iOS Jetsam), `Sx::Dumper` streams every byte through fixed flat scratch buffers (~6 MiB peak RSS even with all three file sinks active simultaneously). Even better, **`RunPipeline()` walks IL2CPP metadata once** and fans out into up to **5 simultaneous sinks** (`Normal` `.cs`, `Advanced` `.cs`, `Json` `.json`, `JsonStreamCallback` chunk callback, and zero-allocation `ClassSummary` callback).

> [!NOTE]
> **Opt-In Toggle, Standalone Isolation & 4-Platform Support**
> - **Headers:** `include/SxIL2CPP/Dumper/DumperCommon.hpp`, `include/SxIL2CPP/Dumper/Dumper.hpp`
> - **Umbrellas:** `#include "./SxIL2CPP_v2/dumper.h"` (**standalone**, zero Core/API/System dependency) or `#include "./SxIL2CPP_v2/include.h"`
> - **CMake Target:** `SxIL2CPP::Dumper` (can be linked completely independently without `SxIL2CPP::Core` or `Sx::Init()`)
> - **Toggle:** `SX_ENABLE_DUMPER` — defaults to **`1`** in [config.h](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md)
> - **Global State & Concurrency:** Holds **zero mutable global state**, resolves its own `il2cpp_*` exports directly from the loaded IL2CPP binary (PE, ELF, or Mach-O — including obfuscated export affixes), automatically attaches/detaches its thread, and is safe to invoke concurrently from any thread.
> - **Windows (`x64`/`x86`):** Resolves `GameAssembly.dll` (or custom `ModuleName`).
> - **Linux (`x64`/`arm64`):** Resolves `libil2cpp.so` via `dl_iterate_phdr`.
> - **Android (Root & Non-Root, `arm64`/`arm32`/`x86_64`/`x86`):** Handles Android 7+ split-APK `base.apk!/lib/.../libil2cpp.so` paths cleanly; pair with [Paths::WritableDir()](../02%20-%20Platform%20&%20Core/Paths.md) for non-root output.
> - **iOS (JB & Non-JB, `arm64`/`arm64e`):** Resolves `UnityFramework` (with main binary fallback); fixed streaming buffers guarantee iOS Jetsam safety with zero Objective-C dependencies.

---

## Architecture: Single-Pass Multi-Sink Pipeline

```mermaid
flowchart LR
    IL["Live IL2CPP Module<br/>(Direct il2cpp_* Exports)"] --> Walk["Single-Pass Class Walker<br/>+ Pattern Collision Linter"]
    Walk --> S1["Normal Sink<br/>dump-&lt;ver&gt;.cs"]
    Walk --> S2["Advanced Sink<br/>dump-advanced-&lt;ver&gt;.cs"]
    Walk --> S3["Json File Sink<br/>dump-&lt;ver&gt;.json (Schema v1)"]
    Walk --> S4["JsonStreamCallback<br/>(Zero-Disk HTTP / DevBridge)"]
    Walk --> S5["CallbackSink<br/>(Zero-Alloc ClassSummary)"]
```

---

## Complete Function, Type & Options Reference

### Callback Type Aliases (`DumperCommon.hpp`)

| Alias | Signature | Purpose |
|---|---|---|
| `LogCallback` | `void (*)(const char* line)` | Optional progress/error sink receiving one finished line at a time without a trailing newline. |
| `StreamWriteCallback` | `void (*)(const char* data, size_t len, void* userData)` | Zero-allocation streaming chunk sink for in-memory or HTTP transfer without disk I/O. |
| `ClassSummaryCallback` | `void (*)(const ClassSummary& cls, void* userData)` | Zero-allocation per-class callback invoked during `RunPipeline` for custom analyzers or live UI feeds. |

### `struct ClassSummary` (`DumperCommon.hpp`)

Lightweight, zero-allocation summary of one class delivered to `PipelineOptions::CallbackSink`. All `const char*` pointers remain valid only for the duration of the callback invocation.

| Field | Type | Default | Description |
|---|---|---|---|
| `Id` | `uint32_t` | `0` | 0-based sequential class index within the dump. |
| `ClassIndex` | `uint32_t` | `0` | Index of the class within its declaring image. |
| `Image` | `const char*` | `nullptr` | Image/assembly name (e.g., `"Assembly-CSharp.dll"`). |
| `Namespace` | `const char*` | `nullptr` | Class namespace (empty string for global namespace). |
| `Name` | `const char*` | `nullptr` | Unqualified class name. |
| `FullName` | `const char*` | `nullptr` | Qualified name (`"Namespace.Outer.Inner"` or `"Outer.Inner"`). |
| `DeclaringType` | `const char*` | `nullptr` | Enclosing class full name, or `nullptr` if top-level. |
| `Parent` | `const char*` | `nullptr` | Qualified parent class name, or `nullptr` if none. |
| `Flags` | `uint32_t` | `0` | ECMA-335 `TypeAttributes` bitmask. |
| `Token` | `uint32_t` | `0` | Metadata TypeDef token. |
| `InstanceSize` | `uint32_t` | `0` | Managed instance byte size. |
| `FieldCount` | `uint32_t` | `0` | Number of fields declared on the class. |
| `MethodCount` | `uint32_t` | `0` | Number of methods declared on the class. |
| `PropertyCount` | `uint32_t` | `0` | Number of properties declared on the class. |
| `EventCount` | `uint32_t` | `0` | Number of events declared on the class. |
| `PatternCollisions` | `uint32_t` | `0` | Colliding field/method patterns inside this class. |
| `IsEnum` | `bool` | `false` | `true` if the class is an enum. |
| `IsValueType` | `bool` | `false` | `true` if the class is a struct/value type. |
| `IsInterface` | `bool` | `false` | `true` if the class is an interface. |
| `FieldPattern` | `const char*` | `nullptr` | Class-wide canonical field pattern `"{...}"` (empty if disabled). |

### `struct Result` (`DumperCommon.hpp`)

Returned by `Normal()`, `Advanced()`, `Json()`, and `StreamJsonToCallback()`, and embedded per sink inside `PipelineResult`.

| Member | Type | Default | Description |
|---|---|---|---|
| `Success` | `bool` | `false` | `true` if the dump completed and flushed cleanly. |
| `Images` | `uint32_t` | `0` | Number of images (assemblies) written. |
| `Classes` | `uint32_t` | `0` | Number of classes written. |
| `Skipped` | `uint32_t` | `0` | Classes cut short because IL2CPP threw while reading them. |
| `PatternCollisions` | `uint32_t` | `0` | Total colliding field/method patterns across dumped classes. |
| `Bytes` | `uint64_t` | `0` | Total bytes written to file or streamed to callback. |
| `Seconds` | `double` | `0.0` | Wall-clock duration in seconds. |
| `Path[520]` | `char[520]` | `{}` | UTF-8 absolute path of the written file (empty for callback streaming). |
| `Error[256]` | `char[256]` | `{}` | Human-readable failure message (empty on success). |
| `explicit operator bool() const noexcept` | `bool` | — | Returns `Success`. |

### `struct PipelineResult` (`DumperCommon.hpp`)

Returned by `RunPipeline()`.

| Member | Type | Default | Description |
|---|---|---|---|
| `Success` | `bool` | `false` | `true` when every enabled sink succeeded. |
| `Images` | `uint32_t` | `0` | Number of images walked. |
| `Classes` | `uint32_t` | `0` | Total classes processed. |
| `Skipped` | `uint32_t` | `0` | Classes interrupted by IL2CPP read exceptions. |
| `PatternCollisions` | `uint32_t` | `0` | Total colliding field/method patterns across all classes. |
| `CallbackCount` | `uint32_t` | `0` | Number of classes delivered to `CallbackSink`. |
| `Seconds` | `double` | `0.0` | Total wall-clock duration of the single-pass pipeline. |
| `Normal` | `Result` | `{}` | Per-sink stats when `NormalPath` was set. |
| `Advanced` | `Result` | `{}` | Per-sink stats when `AdvancedPath` was set. |
| `Json` | `Result` | `{}` | Per-sink stats when `JsonPath` or `JsonStreamCallback` was set. |
| `Error[256]` | `char[256]` | `{}` | Top-level failure diagnostic (empty on success). |
| `explicit operator bool() const noexcept` | `bool` | — | Returns `Success`. |

### Options Structs (`Dumper.hpp`)

#### `struct NormalOptions`

| Field | Type | Default | Description |
|---|---|---|---|
| `ModuleName` | `const char*` | `SX_GAME_ASSEMBLY_NAME` | Target IL2CPP module name (`nullptr`/empty uses platform default). |
| `VersionInFileName` | `bool` | `true` | Generates `dump-<Application.version>.cs` when `outputPath` is a directory. |
| `ImageFilter` | `const char*` | `nullptr` | Substring filter on image name (e.g., `"Assembly-CSharp"`); `nullptr` dumps all images. |
| `ParameterDefaults` | `bool` | `true` | Emits default parameter values via reflection (e.g., `String value = "None"`). |
| `Log` | `LogCallback` | `nullptr` | Optional progress/error line callback. |

#### `struct AdvancedOptions`

| Field | Type | Default | Description |
|---|---|---|---|
| `ModuleName` | `const char*` | `SX_GAME_ASSEMBLY_NAME` | Target IL2CPP module name. |
| `VersionInFileName` | `bool` | `true` | Generates `dump-advanced-<Application.version>.cs` when `outputPath` is a directory. |
| `ImageFilter` | `const char*` | `nullptr` | Substring filter on image name; `nullptr` = all. |
| `Attributes` | `bool` | `true` | Emits `[Attribute]` annotations on classes, fields, and methods (instantiates attribute objects in the game). |
| `AttributeValues` | `bool` | `true` | Reads instance fields of every constructed attribute (e.g., `[Tooltip(tooltip = "Speed")]`). |
| `FieldPatterns` | `bool` | `true` | Appends canonical `Pattern: {...}` at the end of every field line. |
| `MethodPatterns` | `bool` | `true` | Emits `// SignaturePattern: {...}` above every method. |
| `ObfWrapPatterns` | `bool` | `false` | Wraps emitted patterns as `OBF(R"({...})")`. |
| `CompilerGenerated` | `bool` | `true` | Includes compiler-generated types (`<>c`, `<Start>d__12`, etc.). |
| `ParameterDefaults` | `bool` | `true` | Reads parameter defaults via reflection. |
| `LintPatterns` | `bool` | `true` | Detects per-class colliding patterns and annotates `// [COLLISION xN]`. |
| `Log` | `LogCallback` | `nullptr` | Optional progress/error line callback. |

#### `struct JsonOptions`

| Field | Type | Default | Description |
|---|---|---|---|
| `ModuleName` | `const char*` | `SX_GAME_ASSEMBLY_NAME` | Target IL2CPP module name. |
| `VersionInFileName` | `bool` | `true` | Generates `dump-<Application.version>.json` when `outputPath` is a directory. |
| `ImageFilter` | `const char*` | `nullptr` | Substring filter on image name; `nullptr` = all. |
| `FieldPatterns` | `bool` | `true` | Emits class-level `fieldPattern` and per-field `pattern`. |
| `MethodPatterns` | `bool` | `true` | Emits per-method signature `pattern`. |
| `CompilerGenerated` | `bool` | `true` | Includes compiler-generated types. |
| `ParameterDefaults` | `bool` | `true` | Includes parameter default values via reflection. |
| `LintPatterns` | `bool` | `true` | Emits `"unique": true\|false` per member and tallies `PatternCollisions`. |
| `Compact` | `bool` | `false` | `true` = single-line minified JSON; `false` = readable indented JSON. |
| `Log` | `LogCallback` | `nullptr` | Optional progress/error line callback. |

#### `struct PipelineOptions`

| Field | Type | Default | Description |
|---|---|---|---|
| `ModuleName` | `const char*` | `SX_GAME_ASSEMBLY_NAME` | Target IL2CPP module name. |
| `VersionInFileName` | `bool` | `true` | Appends `Application.version` when a sink path is a directory. |
| `ImageFilter` | `const char*` | `nullptr` | Substring filter on image name; `nullptr` = all. |
| `NormalPath` | `const char*` | `nullptr` | Folder or file path for `Normal` sink (`nullptr` = disabled). |
| `AdvancedPath` | `const char*` | `nullptr` | Folder or file path for `Advanced` sink (`nullptr` = disabled). |
| `JsonPath` | `const char*` | `nullptr` | Folder or file path for `Json` file sink (`nullptr` = disabled). |
| `CallbackSink` | `ClassSummaryCallback` | `nullptr` | Zero-alloc per-class summary callback (`nullptr` = disabled). |
| `CallbackUserData` | `void*` | `nullptr` | Opaque context pointer forwarded to `CallbackSink`. |
| `JsonStreamCallback` | `StreamWriteCallback` | `nullptr` | Chunked JSON stream callback (`nullptr` = disabled). |
| `JsonStreamUserData` | `void*` | `nullptr` | Opaque context pointer forwarded to `JsonStreamCallback`. |
| `Attributes` | `bool` | `true` | `Advanced`: emit `[Attribute]` lines. |
| `AttributeValues` | `bool` | `true` | `Advanced`: emit attribute field values. |
| `FieldPatterns` | `bool` | `true` | `Advanced` / `Json` / `CallbackSink`: generate field patterns. |
| `MethodPatterns` | `bool` | `true` | `Advanced` / `Json`: generate method signature patterns. |
| `ObfWrapPatterns` | `bool` | `false` | `Advanced`: wrap patterns in `OBF(R"({...})")`. |
| `CompilerGenerated` | `bool` | `true` | Include compiler-generated types (`<>c`, etc.). |
| `ParameterDefaults` | `bool` | `true` | Read parameter defaults via reflection. |
| `LintPatterns` | `bool` | `true` | Run per-class Pattern Collision & Fragility Linter. |
| `CompactJson` | `bool` | `false` | Minify JSON output when `true`. |
| `Log` | `LogCallback` | `nullptr` | Optional progress/error line callback. |

### Free Functions (`Dumper.hpp`)

```cpp
namespace Sx::Dumper {
    Result Normal(const char* outputPath = "./", const NormalOptions& options = {});
    Result Advanced(const char* outputPath = "./", const AdvancedOptions& options = {});
    Result Json(const char* outputPath = "./", const JsonOptions& options = {});
    Result StreamJsonToCallback(StreamWriteCallback writeChunk,
                                void*               userData,
                                const JsonOptions&  options = {});
    PipelineResult RunPipeline(const PipelineOptions& options);
}
```

- **`outputPath` convention:** Pass a directory (`"./dumps/"`, `Paths::WritableDir().c_str()`) to auto-name `dump[-<ver>].cs`, `dump-advanced[-<ver>].cs`, or `dump[-<ver>].json`; or pass an explicit file path (`"C:/dumps/game.json"`) to write directly to that file.

---

## Streamed JSON Schema v1 & Canonical Pattern Parity

`Json()` and `StreamJsonToCallback()` emit **JSON Schema v1** (`"schemaVersion": 1`), which is consumed directly by [Offline CLI (sx_cli)](Offline%20CLI%20%28sx_cli%29.md):

- Top-level keys: `schemaVersion` (`1`), `meta` (`game`, `version`, `unityVersion`, `platform`, `arch`, `moduleName`, `moduleBase`), `images[]` (`index`, `name`, `classCount`), and `classes[]`.
- Per-class atomic formatting: each class is formatted into a single reused scratch buffer before emission so even if IL2CPP throws mid-class, the emitted JSON document remains 100% syntactically valid.
- **1:1 Byte-for-Byte Pattern Parity with `API/`:** `Sx::Dumper` produces the exact same canonical **unquoted** patterns as [Sx::Field::Pattern()](../03%20-%20API%20&%20Reflection/Field.md), [Sx::Method::Pattern()](../03%20-%20API%20&%20Reflection/Method.md), and [Sx::Class::FieldPattern()](../03%20-%20API%20&%20Reflection/Class.md):
  - Field: `{private, Single, health}` or `{private, Single, nullptr}` (when obfuscated)
  - Method: `{public, Void, TakeDamage, {Single}}` or `{public, Void, nullptr, {Single, Vector3}}`
  - Class: `{{private, Single, nullptr}, {public, Int32, nullptr}}`
  - Enums serialize as `ENUM`, open generic parameters (`Var`/`MVar`) serialize as `nullptr`, `ByRef` preserves `&`, and `SzArray` (`T[]`) stays distinct from multi-dimensional `Array` (`T[,]`).

---

## Real-World C++20 Examples

### 1. Single-Pass Multi-Sink Pipeline (Zero `Sx::Init()` Required)

```cpp
#include "./SxIL2CPP_v2/dumper.h"
#include <cstdio>

void RunFullDump(const char* outDir) {
    Sx::Dumper::PipelineOptions pipe{};
    pipe.NormalPath    = outDir;
    pipe.AdvancedPath  = outDir;
    pipe.JsonPath      = outDir;
    pipe.ImageFilter   = "Assembly-CSharp"; // nullptr dumps all assemblies
    pipe.LintPatterns  = true;
    pipe.CompactJson   = false;
    pipe.Log           = [](const char* line) { std::printf("%s\n", line); };
    pipe.CallbackSink  = [](const Sx::Dumper::ClassSummary& cls, void* /*ud*/) {
        if (cls.PatternCollisions > 0) {
            std::printf("[WARN] %s has %u pattern collisions (%u fields, %u methods)\n",
                        cls.FullName, cls.PatternCollisions, cls.FieldCount, cls.MethodCount);
        }
    };

    Sx::Dumper::PipelineResult res = Sx::Dumper::RunPipeline(pipe);
    if (!res) {
        std::printf("Pipeline failed: %s\n", res.Error);
        return;
    }

    std::printf("Dumped %u classes (%u skipped, %u collisions) in %.2fs\n",
                res.Classes, res.Skipped, res.PatternCollisions, res.Seconds);
    std::printf("  Normal   : %s (%llu bytes)\n", res.Normal.Path,
                static_cast<unsigned long long>(res.Normal.Bytes));
    std::printf("  Advanced : %s (%llu bytes)\n", res.Advanced.Path,
                static_cast<unsigned long long>(res.Advanced.Bytes));
    std::printf("  JSON     : %s (%llu bytes)\n", res.Json.Path,
                static_cast<unsigned long long>(res.Json.Bytes));
}
```

### 2. Zero-Disk In-Memory Streaming (`StreamJsonToCallback`)

```cpp
#include "./SxIL2CPP_v2/dumper.h"
#include <string>

std::string DumpAssemblyJsonToMemory(const char* imageFilter) {
    std::string payload;
    payload.reserve(1024 * 1024);

    Sx::Dumper::JsonOptions opts{};
    opts.ImageFilter = imageFilter;
    opts.Compact     = true;
    opts.LintPatterns = true;

    auto res = Sx::Dumper::StreamJsonToCallback(
        [](const char* data, size_t len, void* ud) {
            static_cast<std::string*>(ud)->append(data, len);
        },
        &payload,
        opts);

    return res ? payload : std::string{};
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **`Attributes = true` Instantiates Managed Objects**
> When `AdvancedOptions::Attributes` (or `PipelineOptions::Attributes`) is `true`, IL2CPP constructs custom attribute objects via reflection to read `[Tooltip(...)]` / `[SerializeField]` values. On unstable or early-boot runtimes (before Unity finishes loading scenes), set `Attributes = false` to keep dumping purely read-only metadata traversal.

> [!WARNING]
> **Never Dump to `./` on Android or Non-JB iOS**
> On mobile sandboxes, `./` is typically read-only. Pass `Sx::Platform::Paths::WritableDir().c_str()` (from [Paths](../02%20-%20Platform%20&%20Core/Paths.md)) or stream directly over USB with [DevBridge](DevBridge.md) (`GET /dump?mode=json`).

> [!TIP]
> **Prefer `RunPipeline` Over Calling `Normal` + `Advanced` + `Json` Separately**
> Calling all three standalone functions walks the entire IL2CPP metadata table 3 times. `RunPipeline()` walks metadata **once**, shares the `PatternCollisionTable` and reflection parameter-default cache across all sinks, and caps per-file buffer sizes so peak RSS stays Jetsam-safe (~6 MiB).

---

## Cross-References (XRefs)

- **Downstream Consumer:** [Offline CLI (sx_cli)](Offline%20CLI%20%28sx_cli%29.md) (`diff`, `sdkgen --matrix`, `export`) · [DevBridge](DevBridge.md) (`GET /dump`)
- **Canonical Pattern Parity:** [Field](../03%20-%20API%20&%20Reflection/Field.md) · [Method](../03%20-%20API%20&%20Reflection/Method.md) · [Class](../03%20-%20API%20&%20Reflection/Class.md) · [NameClassifier](../03%20-%20API%20&%20Reflection/NameClassifier.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
- **Platform Storage & Modules:** [Paths](../02%20-%20Platform%20&%20Core/Paths.md) · [DynLib](../02%20-%20Platform%20&%20Core/DynLib.md) · [Config & Umbrellas](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md)
- **Recipes:** [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md) · [Recipe - Non-Root Android & BlueStacks Setup](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md) · [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
