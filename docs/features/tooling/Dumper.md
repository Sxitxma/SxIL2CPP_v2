# Runtime Dumpers (`Sx::Dumper`)

`Sx::Dumper` extracts live assemblies, classes, fields, hex offsets, method RVAs, attributes, and match patterns directly from a running IL2CPP game. Use it to generate readable C# dumps (`dump.cs`), collision-checked advanced dumps, or streamed `dump.json` files for `tools/sx_cli.py`.

- **Include:** `#include "./SxIL2CPP_v2/dumper.h"` (or `#include "./SxIL2CPP_v2/include.h"`). Controlled by `SX_ENABLE_DUMPER` (`1` by default in `config.h`).
- **Headers:** `include/SxIL2CPP/Dumper/Dumper.hpp`, `include/SxIL2CPP/Dumper/DumperCommon.hpp`

## Quick Examples

### 1. Dump `dump.json` for offline tools

```cpp
#include "./SxIL2CPP_v2/dumper.h"
#include <cstdio>

void DumpGameJson(const char* outDir) {
    Sx::Dumper::JsonOptions opts{};
    opts.ImageFilter  = "Assembly-CSharp"; // nullptr dumps every loaded image
    opts.LintPatterns = true;

    Sx::Dumper::Result res = Sx::Dumper::Json(outDir, opts);
    if (res) {
        std::printf("Wrote %u classes (%u collisions) -> %s\n",
                    res.Classes, res.PatternCollisions, res.Path);
    }
}
```

### 2. Run all formats in a single pass with a class callback

```cpp
#include "./SxIL2CPP_v2/dumper.h"
#include <cstdio>

void DumpAllFormats(const char* outDir) {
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
    std::printf("Done=%d classes=%u time=%.2fs\n", static_cast<bool>(res), res.Classes, res.Seconds);
}
```

### 3. Stream JSON into memory with zero disk writes

```cpp
#include "./SxIL2CPP_v2/dumper.h"
#include <string>

std::string DumpJsonToString() {
    std::string out;
    Sx::Dumper::JsonOptions opts{};
    opts.ImageFilter = "Assembly-CSharp";
    opts.Compact     = true;
    Sx::Dumper::StreamJsonToCallback(
        [](const char* data, size_t len, void* ud) { static_cast<std::string*>(ud)->append(data, len); },
        &out, opts);
    return out;
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `Sx::Dumper::Normal(outputPath, opts)` | Writes a fast C# `dump.cs` with classes, field offsets, properties, and method RVAs |
| `Sx::Dumper::Advanced(outputPath, opts)` | Adds `[Attribute]` values, field/method patterns, vtable slots, tokens, and collision tags |
| `Sx::Dumper::Json(outputPath, opts)` | Streams JSON Schema v1 (`dump.json`) used by `tools/sx_cli.py` |
| `Sx::Dumper::StreamJsonToCallback(cb, ud, opts)` | Streams JSON chunks straight to a `StreamWriteCallback` without touching disk |
| `Sx::Dumper::RunPipeline(opts)` | Walks loaded classes once and feeds up to 5 outputs (`Normal`, `Advanced`, `Json`, `CallbackSink`, `JsonStreamCallback`) |
| `NormalOptions` / `AdvancedOptions` / `JsonOptions` / `PipelineOptions` | Configure `ModuleName`, `ImageFilter`, `VersionInFileName`, `ParameterDefaults`, `Attributes`, `FieldPatterns`, `MethodPatterns`, `LintPatterns`, `ObfWrapPatterns`, `Compact`/`CompactJson`, and `Log` |
| `Result` / `PipelineResult` / `ClassSummary` | Report counts (`Images`, `Classes`, `Skipped`, `PatternCollisions`, `Bytes`, `Seconds`, `Path`, `Error`) and per-class summaries |

## Good to Know

- Completely standalone: works with or without `Sx::Init()`, holds no mutable global state, and streams through small flat buffers safe for iOS memory limits.
- On Android and iOS, pass `Sx::Platform::Paths::WritableDir().c_str()` instead of `"./"`, or stream over USB with `Sx::DevBridge`.
- Set `Attributes = false` in `AdvancedOptions` or `PipelineOptions` if you want a strictly read-only dump early during boot without constructing attribute instances.

## See Also

- [OfflineCLI](OfflineCLI.md) — diff `dump.json` updates, generate C++20 `Mirror` SDKs, and export to RE tools
- [DevBridge](DevBridge.md) — stream dumps over USB directly to your PC
- [Paths](../platform/Paths.md) — get a writable output folder on Windows, Linux, Android, and iOS
- [Query](../api/Query.md) — use emitted field and method patterns at runtime
- [Back to All Features](../../APIReference.md)
