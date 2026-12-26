# Config and Umbrella Headers

`config.h` controls target OS/CPU selection and optional feature toggles, while the 11 root umbrella headers let you include either the entire library at once or only the layers you need. Use them to cut compile times and turn opt-in tools on or off cleanly.

```cpp
// All-in-one drop-in header (zero -I flags required)
#include "./SxIL2CPP_v2/include.h"
```

Headers: `config.h`, `include.h`, `core.h`, `api.h`, `system.h`, `unity.h`, `hooks.h`, `inspector.h`, `dumper.h`, `binary.h`, `diagnostics.h`, `devbridge.h`

## Quick Examples

### 1. Single drop-in include with `Sx::` shortcuts

```cpp
#include "./SxIL2CPP_v2/include.h"

void PrintPlayerName(Sx::Object player) {
    // include.h exposes Sx::String, Sx::Array, Sx::List, Sx::byte, etc.
    Sx::String name = player.GetField<Sx::String>("displayName");
    if (name) {
        SX_LOG_INFO("Demo", "Player: %s", name.ToUtf8().c_str());
    }
}
```

### 2. Modular includes for faster builds

```cpp
// Pull only Core + Platform + Patch and Hooking (skips Unity/System/Inspector)
#include "./SxIL2CPP_v2/core.h"
#include "./SxIL2CPP_v2/hooks.h"

// Or include opt-in tooling modules or the standalone dumper (zero Sx::Init() dependency)
#include "./SxIL2CPP_v2/binary.h"
#include "./SxIL2CPP_v2/diagnostics.h"
#include "./SxIL2CPP_v2/devbridge.h"
#include "./SxIL2CPP_v2/dumper.h"
```

### 3. Passing build toggles via compiler flags

```cmake
# Recommended: set toggles globally so every .cpp file sees the same ABI
target_compile_definitions(my_mod PRIVATE
    SX_ENABLE_PROFILES=1
    SX_ENABLE_COROUTINES=1
    SX_INIT_TIMEOUT_MS=20000
)
```

## Key APIs

| Header or Macro | What it does |
|---|---|
| `config.h` | Auto-detects OS/CPU (`SX_PLATFORM_*`, `SX_ARCH_*`), iOS hook mode, feature toggles, and init defaults. |
| `include.h` | Pulls in all umbrellas plus opt-in `Binary/*`, `Diagnostics/*`, `DevBridge/*`, and 22 `Sx::*` aliases. |
| `core.h` | Includes `config.h`, `Platform/*` (6), `Core/*` (15), and `Memory/Patch.hpp`. |
| `api.h` | Includes `core.h` plus `API/*` (15) metadata handles, `Query`, `MetadataIndex`, and `Mirror`. |
| `system.h` | Includes `api.h` plus `System/*` (13) managed types (`String`, `Array`, `List`, `Dictionary`, math). |
| `unity.h` | Includes `system.h` plus `Unity/*` (9) gameplay, lifecycle, snapshot, physics, and rendering helpers. |
| `hooks.h` | Includes `core.h` plus `Hooking/*` (5) (`Hook`, `VTableHook`, `Quiescence`, `HookHub`, `SmartRouter`). |
| `inspector.h` | Includes `api.h` plus `Inspector/*` (2) live object inspection and GC heap scanning. |
| `dumper.h` | Includes `config.h` plus `Dumper/*` (2); 100% standalone with no `Sx::Init()` needed. |
| `binary.h` | Includes `core.h` plus opt-in `Binary/*` (5) (`ImageView`, `Pattern`, `XRefEngine`, `GlobalMetadata`, `ExportRecovery`). |
| `diagnostics.h` | Includes `core.h` plus opt-in `Diagnostics/*` (3) (`CrashGuard`, `Tracer`, `Watch`). |
| `devbridge.h` | Includes `core.h` plus opt-in `DevBridge/DevBridge.hpp` (1) localhost HTTP/WebSocket explorer. |
| `SX_AUTO_DETECT_PLATFORM` | Defaults to `1`; set to `0` to manually pick one `SX_PLATFORM_*` and one `SX_ARCH_*` macro. |
| `SX_IOS_JAILBROKEN` / `SX_IOS_USE_SUBSTRATE` | Defaults to `0` / `0`. `0` uses Titanox (Non-JB, 6 HW hooks max); `1` uses Dobby or Substrate. |
| `SX_ENABLE_LOGGING` / `HOOKS` / `DUMPER` | Default `1`. Set to `0` to compile out logging, native hooks, or the runtime dumper. |
| `SX_ENABLE_PROFILES` / `DEVBRIDGE` / `CRASHGUARD` | Default `0` (zero-cost stubs). Opt-in binding cache/hotfixes, live HTTP/WS explorer, and crash logs. |
| `SX_ENABLE_BINARY_ANALYSIS` / `COROUTINES` / `TRACER` / `WATCH` | Default `0`. Opt-in binary RE, C++20 coroutines, call profiler, and field-write watchpoints. |
| `SX_DEBUG_CHECKS` | Defaults to `1` in Debug (`!NDEBUG`), `0` in Release. Controls `SX_CHECK_*` runtime checks. |
| `SX_INIT_TIMEOUT_MS` / `SX_GAME_ASSEMBLY_NAME` | Default `15000` ms and OS runtime name (`GameAssembly.dll`, `libil2cpp.so`, `UnityFramework`). |

## Good to Know

- Set `SX_ENABLE_*` and `SX_IOS_*` macros in your build system (`-D` / CMake) instead of per-file `#define`s so all translation units agree.
- Do not ship `SX_ENABLE_DEVBRIDGE=1` in Release builds; it opens a local developer server meant only for debugging.
- When `SX_AUTO_DETECT_PLATFORM` is `0`, you must define **exactly one** `SX_PLATFORM_*` and **exactly one** `SX_ARCH_*` or the build stops with `#error`.

## See Also

- [Platform Helpers](../platform/Platform.md)
- [Initializer](../core/Initializer.md)
- [OS Setup Guides](../../setup/Windows.md) ([Linux](../../setup/Linux.md), [Android](../../setup/Android.md), [iOS](../../setup/iOS.md))
- [Back to All Features](../../APIReference.md)
