# SxIL2CPP_v2 (vibecoded)

A cross-platform **C++20 toolkit for Unity IL2CPP games** (Unity 2018 through Unity 6+). Use it to find and wrap game classes, work with C# strings and collections safely, hook methods, read Unity scenes and cameras, and dump game metadata — even on heavily obfuscated builds.

## What It Offers

- **Drop-In or Modular Headers:** Include everything with `#include "./SxIL2CPP_v2/include.h"` or pick smaller headers (`core.h`..`devbridge.h`) — no extra `-I` flags needed, and no OS SDK or heavy STL headers leaked.
- **C#-Style Types & GC Safety:** Write natural C# values (`Sx::String`, `Sx::Array`, `Sx::List`, `Sx::Dictionary`, `Sx::HashSet`, `Sx::Queue`, `Sx::Stack`, `Sx::ManagedCallback`) with automatic GC write barriers (`GcWriteField`) and RAII GC handles (`GcRoot`, `GcPinned`, `GcWeakRef`).
- **Obfuscation-Safe Class Wrappers:** Build pointer-sized C++20 wrappers (`Sx::Mirror`) and cached `BindingSet` tables using structural queries (`ClassQuery`, `FieldQuery`, `MethodQuery`) instead of brittle raw names.
- **Zero-Slot-First Hooking:** `SmartRouter` picks `ICall` and `VTable` hooks first (0 native slots) before using `MinHook`, `Dobby`, `Titanox`, or `Substrate`, and `HookHub` lets multiple listeners share one hook slot.
- **Unity Helpers & Render Snapshots:** Safe `UnityObjectPtr` handles, zero-HW-hook frame/scene `Lifecycle`, lock-free `TripleSnapshot<T>` + `CameraProjection` for render threads, plus `Physics`, `Rendering`, and `Services`.
- **Standalone Dumper & Python CLI:** Dump `dump.cs`, `dump-advanced.cs`, and streamed `dump.json` in one pass via `dumper.h` (works without `Sx::Init()`), then run `tools/sx_cli.py` for update diffs, C++ SDK generation, and IDA/Ghidra/Binja/x64dbg/CE/Frida exports.
- **Memory Patching & Opt-In Dev Tools:** Always-on atomic `Sx::Memory::Patch`, plus opt-in `DevBridge`, `Profile`, `CrashGuard`, `Binary`, `Coro<T>`, `Tracer`, and `Watch` (all off by default).

## Supported Platforms & Setup Guides

| Platform | Architectures | Bundled Static Hook Backend | Setup Guide | Key Notes |
|---|---|---|---|---|
| **Windows** | `x64`, `x86` (`Win32`) | **MinHook** (`third_party/minhook/`) | [Windows](docs/setup/Windows.md) | VS 2022 (`SxIL2CPP_v2.props`) & CMake; Wine, Proton & Steam Deck detection. |
| **Linux** | `x64`, `arm64` | **Dobby** (`third_party/dobby/`) | [Linux](docs/setup/Linux.md) | CMake + static Dobby (or prebuilt cache); `LD_PRELOAD` & Steam Runtime. |
| **Android** | `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86` | **Dobby** (`third_party/dobby/`) | [Android](docs/setup/Android.md) | Root & non-root, split-APK, BlueStacks/MuMu/AVD ABI mismatch checks. |
| **iOS** | `arm64`, `arm64e` | **Titanox** (Non-JB, 6 HW hooks max) / **Dobby** or **ElleKit/Substrate** (JB) | [iOS](docs/setup/iOS.md) | `SX_IOS_JAILBROKEN=0` (Non-JB) or `1` (JB); `VTableHook`/`ICallHook` use 0 HW slots. |

> [!NOTE]
> All hooking backends are bundled statically inside `third_party/` with no external runtime dependencies. `VTableHook` and `ICallHook` never patch `.text` pages or spend Non-JB iOS hardware slots.

## Quick Start

### 1. Drop-In or Modular Include

```cpp
// Option A: Include everything (no -I flags needed; exposes Sx::* aliases)
#include "./SxIL2CPP_v2/include.h"

// Option B: Include only the modules you need for faster builds
// #include "./SxIL2CPP_v2/core.h"      // Platform, Init, GC, Bindings, Memory::Patch
// #include "./SxIL2CPP_v2/api.h"       // core.h + Class/Field/Method, Query, Mirror
// #include "./SxIL2CPP_v2/system.h"    // api.h + String, Array, List, Dictionary, Delegate
// #include "./SxIL2CPP_v2/unity.h"     // system.h + UnityObject, Lifecycle, Snapshot, Camera
// #include "./SxIL2CPP_v2/hooks.h"     // core.h + Hook, VTableHook, HookHub, SmartRouter
// #include "./SxIL2CPP_v2/inspector.h"   // api.h + ObjectInspector, ObjectScanner
// #include "./SxIL2CPP_v2/dumper.h"      // Standalone dumper (does not require Sx::Init())
// #include "./SxIL2CPP_v2/binary.h"      // core.h + opt-in Binary/* (ImageView, Pattern, XRefs, ExportRecovery)
// #include "./SxIL2CPP_v2/diagnostics.h" // core.h + opt-in Diagnostics/* (CrashGuard, Tracer, Watch)
// #include "./SxIL2CPP_v2/devbridge.h"   // core.h + opt-in DevBridge/* (localhost HTTP/WS live explorer)
```

### 2. C#-Style Types & Getting Raw Pointers

```cpp
// Natural C#-style values (temporary handles are GC-collectible)
Sx::String name = "Player1";
Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> payloads = {
    { "key", u8"byte arr" },
    { "sig", u8"SxIL2CPP" },
};
payloads["key"] = u8"updated bytes";

// Mixed arrays auto-box values through ManagedArg<Sx::Object>
Sx::Array<Sx::Object> args = { "Player1", 42, 3.14f, true };

// Get raw IL2CPP pointers with .Raw() and keep objects alive with GcRoot (.Get())
Il2CppString* rawName = name.Raw();
Sx::GcRoot<Il2CppObject> kept(payloads.Raw());
Il2CppObject* liveDict = kept.Get();
```

### 3. Resolve a Class & Hook a Method

```cpp
static Sx::Hook::SmartHookHandle g_dmgHook;

void OnTakeDamage(Sx::Hook::HookContext<void(Il2CppObject*, float, const MethodInfo*)>& ctx,
                  Il2CppObject* self, float amount, const MethodInfo* mi) {
    ctx.SkipOriginal();
    ctx.Original(self, amount * 0.5f, mi); // Cut incoming damage in half
}

void StartMod() {
    if (Sx::Init() != Sx::InitResult::Ok) return;
    Sx::ThreadGuard guard;

    auto playerCls = Sx::Image::AssemblyCSharp().GetClass("Game", "Player");
    if (Sx::Method m = playerCls.Method("TakeDamage", 1); m.Valid()) {
        g_dmgHook = Sx::Hook::SmartRouter::HookMethod<
            void(Il2CppObject*, float, const MethodInfo*)>(m, &OnTakeDamage);
    }
}
```

For obfuscated games where names are scrambled, wrap the class with [`Sx::Mirror`](docs/features/api/Mirror.md) and [`Sx::ClassQuery`](docs/features/api/Query.md) — or browse all 80 guides in [APIReference.md](docs/APIReference.md).

## Opt-In Features (`config.h`)

Core toggles (`SX_ENABLE_LOGGING`, `SX_ENABLE_HOOKS`, `SX_ENABLE_DUMPER`) are `1` by default, and `SX_DEBUG_CHECKS` defaults to `1` in Debug / `0` in Release. All extra dev and RE tools default to `0` and compile away to empty inline stubs until you enable them in `config.h` or via `-D` / CMake flags:

| Toggle | Default | Feature | What It Does |
|---|---|---|---|
| `SX_ENABLE_DEVBRIDGE` | `0` | [`Sx::DevBridge`](docs/features/tooling/DevBridge.md) | Localhost HTTP/WebSocket live explorer, 13 JSON-RPC commands & browser UI (dev only). |
| `SX_ENABLE_PROFILES` | `0` | [`Sx::Profile`](docs/features/core/Profile.md) | `buildId`-keyed startup binding cache and validated JSON hotfix overrides. |
| `SX_ENABLE_CRASHGUARD` | `0` | [`Sx::CrashGuard`](docs/features/tooling/CrashGuard.md) | Writes `sx_last_crash.txt` on fatal crashes (stacks, active hooks, last 64 logs). |
| `SX_ENABLE_BINARY_ANALYSIS` | `0` | [`Sx::Binary`](docs/BinaryAnalysis.md) | SIMD IDA & ARM64 pattern scan, XRefs, `global-metadata.dat`, stripped export recovery. |
| `SX_ENABLE_COROUTINES` | `0` | [`Sx::Unity::Coro<T>`](docs/features/unity/Coroutine.md) | C++20 frame-paced Unity coroutines (`NextFrame`, `WaitSeconds`, `co_await Task`). |
| `SX_ENABLE_TRACER` | `0` | [`Sx::Tracer`](docs/features/tooling/Tracer.md) | Zero-HW-slot method call profiler exporting Chrome/Perfetto JSON. |
| `SX_ENABLE_WATCH` | `0` | [`Sx::Watch`](docs/features/tooling/Watch.md) | Live field-change diffs plus 4-platform hardware/page write traps. |

## Documentation (`docs/`)

### Start Here: Master Feature Index (`80` Individual Feature Pages)

- **[docs/APIReference.md — All 80 Features (Searchable Index)](docs/APIReference.md):** Press `Ctrl+F` to jump straight to any class, header, macro, or CLI tool — every single feature has its own short guide under `docs/features/` with quick copy-paste examples (for example: [`Sx::String`](docs/features/system/String.md), [`Sx::Dictionary`](docs/features/system/Dictionary.md), [`Sx::Mirror`](docs/features/api/Mirror.md), [`SmartRouter`](docs/features/hooking/SmartRouter.md), [`Lifecycle`](docs/features/unity/Lifecycle.md), [`Dumper`](docs/features/tooling/Dumper.md)).

### Subsystem Overview Guides

| Guide | What It Covers |
|---|---|
| [GettingStarted.md](docs/GettingStarted.md) | Setup, `include.h` vs modular headers, `config.h`, `Sx::Init`/`InitAsync`, `Result`, `ThreadGuard`, `Log`, `Core/*`. |
| [Platforms.md](docs/Platforms.md) | Cross-platform builds, CMake targets, `Platform/*` helpers, and OS/emulator quirks. |
| [ResolverAndPatterns.md](docs/ResolverAndPatterns.md) | `Domain`/`Image`/`Class`/`Field`/`Method`, `Query`, `MetadataIndex`, `NameClassifier`, `Mirror`, and `Bindings`. |
| [ManagedTypesAndGC.md](docs/ManagedTypesAndGC.md) | `GcRoot`/`GcPinned`/`GcWeakRef`, `String`, `Array`, `List`, `Dictionary`, `Collections`, `ManagedArg`, `Delegate`, `ModernTypes`, `Math`. |
| [Hooking.md](docs/Hooking.md) | `SmartRouter`, `HookHub`, `VTableHook`, `ICallHook`, `ScopedHook`, `Quiescence`, Non-JB iOS Titanox, and `Memory::Patch`. |
| [UnityHelpers.md](docs/UnityHelpers.md) | `UnityObjectPtr`, `Lifecycle`, `TripleSnapshot`, `Screen`/`CameraProjection`, `Engine`, `Physics`, `Rendering`, `Services`, `Coro<T>`, `Dispatcher`. |
| [Dumpers.md](docs/Dumpers.md) | Standalone `Sx::Dumper` (`Normal`, `Advanced`, `Json`, `RunPipeline`) and `tools/sx_cli.py` (`diff`, `sdkgen`, `export`, `connect`). |
| [DevBridgeAndTooling.md](docs/DevBridgeAndTooling.md) | `ObjectInspector`, `ObjectScanner`, `DevBridge`, `Profile`, `CrashGuard`, `Tracer`, and `Watch`. |
| [BinaryAnalysis.md](docs/BinaryAnalysis.md) | `ImageView`, `FunctionIndex`, IDA & ARM64 pattern scanning, `XRefEngine`, `GlobalMetadataView`, and `ExportRecovery`. |

### Per-OS Setup Guides (`docs/setup/`)

| Platform | Guide | Covers |
|---|---|---|
| **Windows** | [Windows.md](docs/setup/Windows.md) | `x64`/`x86`, VS 2022 (`SxIL2CPP_v2.props`) & CMake, static MinHook, safe `DllMain`, Proton/Steam Deck. |
| **Linux** | [Linux.md](docs/setup/Linux.md) | `x86_64`/`aarch64`, CMake + static Dobby, `LD_PRELOAD`, Steam Runtime, local `DevBridge`. |
| **Android** | [Android.md](docs/setup/Android.md) | Root & non-root, `arm64-v8a`/`armeabi-v7a`/`x86_64`/`x86`, Gradle/CMake/`ndk-build`, BlueStacks & split-APK. |
| **iOS** | [iOS.md](docs/setup/iOS.md) | Non-JB sideloaded `.ipa` (Titanox 6-hook rules) & JB Rootless/Rootful Theos (Dobby/ElleKit/Substrate). |

## Repository Layout

```text
SxIL2CPP_v2/
├── config.h                     # Platform/arch detection, iOS mode, and feature toggles
├── include.h                    # Single drop-in header + Sx::* type aliases
├── core.h / api.h / system.h / unity.h / hooks.h / inspector.h / dumper.h
├── binary.h / diagnostics.h / devbridge.h
├── include/SxIL2CPP/            # 77 thin C++20 headers across 12 subsystems
├── src/                         # Library source files
├── third_party/                 # Bundled static hook backends (minhook, dobby, titanox)
├── tools/sx_cli.py              # Zero-pip Python 3.10+ CLI (diff, sdkgen, export, connect)
├── scripts/                     # Dobby prebuild scripts (prebuild_dobby.sh / .ps1)
├── build/                       # Android.mk, Application.mk, SxIL2CPP_v2.theos.mk
├── tests/                       # Cross-platform mock IL2CPP test suite
├── docs/
│   ├── APIReference.md          # Searchable master index linking all 80 feature guides
│   ├── features/                # 80 individual per-feature guides across 7 groups
│   ├── setup/                   # 4 per-OS setup guides (Windows, Linux, Android, iOS)
│   └── *.md                     # 9 subsystem overview guides
└── LICENSE                      # MIT License
```

## License & Credits

- **Author:** [Sxitxma](https://github.com/Sxitxma)
- **License:** [MIT License](LICENSE)
- **Bundled Third-Party Libraries:**
  - [MinHook](third_party/minhook/LICENSE.txt) (BSD 2-Clause)
  - [Dobby](third_party/dobby/LICENSE) (Apache 2.0)
  - [Titanox](third_party/titanox/NOTICE.txt) (ARM64 HW-breakpoint & page-fault engine — see [CHANGES.md](third_party/titanox/CHANGES.md))
