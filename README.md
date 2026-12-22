# SxIL2CPP_v2 (vibecoded)

A modern, cross-platform **C++20 IL2CPP runtime toolkit** engineered for Unity IL2CPP games (Unity 2018 through Unity 6 / 6000+) — including heavily obfuscated (BeeByte / non-ASCII / stripped-export) builds.

`SxIL2CPP_v2` delivers a thin-header, zero-overhead IL2CPP resolver, declarative C++20 class mirrors, `<4 MiB` inverted metadata graph queries, C#-style GC-safe managed ergonomics, a zero-slot-first hooking stack, zero-HW-hook Unity frame lifecycle & wait-free render snapshots, standalone single-pass dumpers + zero-pip CLI, opt-in binary analysis / live debugging tooling, and a complete 100-note **Obsidian Knowledge Vault**.

---

## Key Highlights

- **Drop-In OR Modular Builds (Zero `-I` Required):** Include everything with `#include "./SxIL2CPP_v2/include.h"` or pick modular umbrellas (`core.h`, `api.h`, `system.h`, `unity.h`, `hooks.h`, `inspector.h`, `dumper.h`) and modular CMake targets (`SxIL2CPP::Core`, `SxIL2CPP::Hooks`, `SxIL2CPP::Inspector`, `SxIL2CPP::Dumper`, `SxIL2CPP::SxIL2CPP_v2`).
- **Strict Thin-Header Hygiene:** Public headers under `include/SxIL2CPP/` contain **zero** OS SDK headers (`<windows.h>`, `<winsock2.h>`, `<dlfcn.h>`, `<mach/mach.h>`), **zero** third-party hook headers, and **zero** heavy STL headers (`<iostream>`, `<fstream>`, `<sstream>`, `<regex>`, `<thread>`).
- **C#-Style Managed Ergonomics & GC Safety:** Natural literals (`Sx::String s = "Hello, World!";`, `Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> d = { {"key", u8"byte arr"} };`), `ManagedArg<T>` nested/boxed literals, `.Raw()`/`.Get()` pointer extraction, `List`/`HashSet`/`Queue`/`Stack`, modern .NET/Unity structs (`DateTime`, `TimeSpan`, `Guid`, `Decimal`, `ValueTuple`, `NativeArray`, `Task`, `AsyncOperation`), zero-JIT stateful `ManagedCallback` closures, `EventSubscription`, RAII `GcRoot`/`GcPinned`/`GcWeakRef`, and automatic `GcWriteField` write barriers.
- **Declarative `Sx::Mirror` & `Bindings` v2:** Zero-overhead pointer-sized C++20 class mirrors (`SX_MIRROR_CLASS` / `FIELD` / `METHOD` / `PROPERTY`), `<functional>`-free 3-state atomic `BoundClass` / `BoundField<T>` / `BoundMethod<Ret(Args...)>`, `BindingSet` + `BindingHealthReport` with bind-time ABI verification, `Sx::Result<T, Error>`, and zero-overhead Debug `SX_DEBUG_CHECKS`.
- **Obfuscation-First Resolver:** 3-tier structural `RuntimeLayout` (survives 100%-obfuscated corlib), single-pass `O(S)` obfuscated export affix recovery, zero-alloc `NameClassifier`, `<4 MiB` CSR `MetadataIndex`, relational + fuzzy `ClassQuery` / `FieldQuery` / `MethodQuery` v2, and byte-for-byte canonical pattern parity with `Sx::Dumper`.
- **Zero-Slot-First Hooking Stack:** `SmartRouter` automatically routes through `ICall` (0 slots) → `VTableHook` (0 slots, derived-class propagation, `arm64e` PAC) → Non-JB iOS `PageFault` (0 HW slots) → `Hardware` / `Inline` with `HookHub` RCU priority chains (zero-JIT 32-slot static stub pool, 0 extra slots for subscribers #2..#N) and lock-free 16-stripe `Quiescence` draining.
- **Zero-HW-Hook Unity Lifecycle & Render Snapshots:** `Unity::Lifecycle` (`ExecuteTasks` VTable → lazy `PlayerLoop` → `onBeforeRender`), wait-free SPSC `TripleSnapshot<T>` + mobile-accurate `Screen`/`CameraProjection` (0 locks, 0 allocs, 0 IL2CPP calls on DX11/DX12/Vulkan/GLES/Metal render threads), plus Unity 2018–6000+ facades (`Engine`, `Physics`, `Rendering`, `Services`, and opt-in C++20 `Coro<T>`).
- **Standalone Dumpers & Zero-Pip CLI:** Single-pass `Sx::Dumper::RunPipeline` feeding `Normal`, `Advanced` (with Pattern Collision Linter), streamed flat JSON v1 (iOS Jetsam-safe), HTTP stream callbacks, and zero-alloc `ClassSummary` callbacks — paired with `tools/sx_cli.py` (`diff`, `sdkgen --matrix`, `export` for IDA/Ghidra/Binja/x64dbg/CE/Frida, `connect`).
- **Opt-In Diagnostics, Live Explorer & Binary Analysis:** `DevBridge`, `Profile`, `CrashGuard`, `Binary` (`ImageView`, SIMD IDA/`Arm64Pattern`, `XRefEngine`, `GlobalMetadataView`, 4-stage `ExportRecovery`), `Coro<T>`, `Tracer` (Perfetto JSON), and `Watch` (field diff + 4-platform write traps) all default to `0` with zero-overhead inline stubs — plus always-on atomic RAII `Sx::Memory::Patch`.

---

## Supported Platforms & Static Vendored Hooking Backends

| Platform | Architectures | Default Hooking Backend | Beginner Setup Guide | Notes |
|---|---|---|---|---|
| **Windows** | `x64`, `x86` (`Win32`) | **MinHook** (`third_party/minhook/`) | [Windows](docs/setup/Windows.md) | Static C sources (`hde64.c` / `hde32.c`), 1-click `SxIL2CPP_v2.props`, Wine/Proton/Steam Deck detection. |
| **Linux** | `x64`, `arm64` | **Dobby** (`third_party/dobby/`) | [Linux](docs/setup/Linux.md) | Static `dobby_static` (or `SX_DOBBY_PREBUILT_DIR` fast-path), ELF `PT_DYNAMIC` & `DT_GNU_HASH` scanning. |
| **Android (Root & Non-Root)** | `arm64-v8a`, `armeabi-v7a`, `x86_64`, `x86` | **Dobby** (`third_party/dobby/`) | [Android](docs/setup/Android.md) | Real devices & emulators (**BlueStacks `x86_64`** / MuMu / AVD), `DiagnoseAbiMismatch()` native-bridge diagnostics, split-APK (`extractNativeLibs="false"`), zero-JNI `Paths`, non-root `mprotect` page traps. |
| **iOS (Non-Jailbroken)** | `arm64`, `arm64e` | **Titanox** (`third_party/titanox/`) | [iOS (Non-JB)](docs/setup/iOS.md#4-setup-track-a-non-jailbroken-ios-sx_ios_jailbroken0--titanox-engine) | `SX_IOS_JAILBROKEN 0`. **Strict 6-hook ARM64 HW breakpoint limit with safe single-step original-call execution** (`ScopedHook::Original` / `HookContext::Original` / `CallMethodOriginal`) + 0-HW-slot NX `EngineHint::Page`; `SmartRouter` / `VTableHook` / `ICallHook` / `Lifecycle` spend **0 HW slots**; full `arm64e` PAC & Mach-O `LC_DYLD_EXPORTS_TRIE` support. |
| **iOS (Jailbroken)** | `arm64`, `arm64e` | **Dobby** or **ElleKit / Cydia Substrate** | [iOS (JB)](docs/setup/iOS.md#5-setup-track-b-jailbroken-ios-sx_ios_jailbroken1--dobby-or-substrate--ellekit) | Set `SX_IOS_JAILBROKEN 1` for unlimited inline hooks; set `SX_IOS_USE_SUBSTRATE 1` to use `MSHookFunction` without building Dobby. |

> **New to `SxIL2CPP_v2`? Pick your OS step-by-step setup guide:** [Windows](docs/setup/Windows.md) · [Linux](docs/setup/Linux.md) · [Android](docs/setup/Android.md) · [iOS](docs/setup/iOS.md)
>
> All backends are cleanly vendored in `third_party/` with zero external runtime dependencies. Native-patch-free `VTableHook` and `ICallHook` work on every platform without touching `.text` pages or spending Titanox hardware slots.

---

## Quick Start

### 1. Drop-In or Modular Include

```cpp
// Option A: Single drop-in header (zero -I flags needed; exports Sx::* convenience aliases)
#include "./SxIL2CPP_v2/include.h"

// Option B: Modular umbrellas for faster incremental builds
// #include "./SxIL2CPP_v2/core.h"      // Platform, SafeMem, Paths, Env, Patch, Bindings, Result, DebugChecks
// #include "./SxIL2CPP_v2/api.h"       // core.h + Reflection handles, MetadataIndex, Query v2, NameClassifier, Mirror
// #include "./SxIL2CPP_v2/system.h"    // api.h + String, Array, List, Dictionary, HashSet/Queue/Stack, ModernTypes, Delegate
// #include "./SxIL2CPP_v2/unity.h"     // system.h + UnityObject, Lifecycle, TripleSnapshot, Screen, Engine, Physics, Rendering, Services, Coroutine
// #include "./SxIL2CPP_v2/hooks.h"     // core.h + Quiescence, Hook/ScopedHook, VTableHook, HookHub, SmartRouter
// #include "./SxIL2CPP_v2/inspector.h" // api.h + ObjectInspector, ObjectScanner
// #include "./SxIL2CPP_v2/dumper.h"    // 100% standalone (zero Core/API/Sx::Init dependency!)
```

### 2. C#-Style Managed Ergonomics & Pointer Extraction (`.Raw()`, `.Get()`, `ManagedArg`)

```cpp
// Natural C#-style managed literals (all GC-collectible; zero permanent handle leaks)
Sx::String greeting = "Hello, World!";
Sx::Array<int32_t> scores = { 10, 20, 30 };
Sx::List<Sx::String> tags = { "Player", "Boss" };
Sx::HashSet<int32_t> visited = { 1, 2, 3 };
Sx::Queue<Sx::String> work = { "Spawn", "Patrol" };
Sx::Stack<int32_t> undo = { 100, 200 };

// Nested ManagedArg<T> initializer lists + ValueProxy subscript writes
Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> payloads = {
    { "key", u8"byte arr" },
    { "sig", u8"SxIL2CPP" },
};
payloads["key"] = u8"updated bytes";

// Heterogeneous object arrays via ManagedArg<Sx::Object> auto-boxing
Sx::Array<Sx::Object> boxedArgs = { "Player1", 42, 3.14f, true };

// Extracting raw IL2CPP pointers cleanly for hooks, interop, or GC rooting:
Il2CppString* rawStr  = greeting.Raw();          // ManagedHandle -> .Raw()
Il2CppObject* rawDict = payloads.Raw();          // ManagedHandle -> .Raw()
Sx::GcRoot<Il2CppObject> rooted(rawDict);        // Persist safely across frames
Il2CppObject* livePtr = rooted.Get();            // GcRoot / GcPinned / GcWeakRef -> .Get()
```

### 3. Declarative `Sx::Mirror`, Zero-Slot Hooking & Wait-Free Render Snapshots

```cpp
#include "./SxIL2CPP_v2/include.h"

// 1. Declarative pointer-sized, trivially copyable C++20 mirror (survives BeeByte obfuscation)
struct Player : Sx::Mirror<Player, Sx::Unity::Component> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll",
        Sx::ClassQuery{}
            .Inherits("UnityEngine.MonoBehaviour")
            .HasFieldMultiset({ {"Single", 2}, {"Int32", 1} })
            .Unique())

    SX_MIRROR_FIELD(float, Health, Sx::FieldQuery{}.Type("Single").Nth(0))
    SX_MIRROR_FIELD(Sx::String, DisplayName, Sx::FieldQuery{}.Type("String").Unique())
    SX_MIRROR_METHOD(void, TakeDamage, (float amount),
        Sx::MethodQuery{}.Returns("Void").Params({"Single"}).Unique())
};

// 2. Wait-free main-thread -> render-thread snapshot (0 locks, 0 allocs, 0 IL2CPP calls on render thread)
struct FrameOverlay {
    Sx::Unity::CameraProjection camera{};
    Sx::Unity::Vector3          playerPos{};
    float                       health = 0.0f;
};
static Sx::Unity::TripleSnapshot<FrameOverlay> g_overlay;
static Sx::Hook::SmartHookHandle               g_dmgHook;
static Sx::Unity::Lifecycle::LifecycleToken    g_frameSub;

void OnTakeDamage(Sx::Hook::HookContext<void(Il2CppObject*, float, const MethodInfo*)>& ctx,
                  Il2CppObject* self, float amount, const MethodInfo* mi) {
    // Halve incoming damage safely on MinHook, Dobby, VTable, and iOS Titanox
    ctx.SkipOriginal();
    ctx.Original(self, amount * 0.5f, mi);
}

void EntryPoint() {
    if (Sx::Init() != Sx::InitResult::Ok) return;
    Sx::ThreadGuard threadGuard;

    // 3. Zero-slot-first hook routing (ICall -> VTable -> Page -> HW/Inline + HookHub sharing)
    if (Sx::Method m = Player::Method_TakeDamage().RawMethod(); m.Valid()) {
        g_dmgHook = Sx::Hook::SmartRouter::HookMethod<void(Il2CppObject*, float, const MethodInfo*)>(
            m, &OnTakeDamage);
    }

    // 4. Zero-HW-hook Unity frame lifecycle (ExecuteTasks VTable -> auto-drains Sx::Dispatcher)
    Sx::Unity::Lifecycle::Start();
    g_frameSub = Sx::Unity::Lifecycle::OnFrame([](float /*dt*/) {
        auto& slot = g_overlay.WriteSlot();
        if (auto cam = Sx::Unity::Camera::Main()) {
            slot.camera = cam.CaptureProjection(/*originTopLeft=*/true, Sx::Unity::Screen::ScaleFactor());
        }
        g_overlay.Publish();
    });
}

// Called on DX11/DX12/Vulkan/GLES/Metal ImGui thread (zero IL2CPP calls!)
void RenderOverlay() {
    const FrameOverlay& snap = g_overlay.Read();
    Sx::Unity::Vector3 screen{};
    if (snap.camera.WorldToScreen(snap.playerPos, screen)) {
        // Draw at (screen.x, screen.y)
    }
}
```

---

## Opt-In Tooling & Feature Toggles (`config.h`)

Core capabilities (`SX_ENABLE_LOGGING`, `SX_ENABLE_HOOKS`, `SX_ENABLE_DUMPER`) are enabled by default. All heavy development, diagnostic, and binary-analysis subsystems **default to `0`** — compiling out to zero-overhead inline no-op stubs unless explicitly enabled via `config.h` or `-D` / CMake flags:

| Toggle Macro | Default | Subsystem | Key Capabilities |
|---|---|---|---|
| `SX_ENABLE_DEVBRIDGE` | `0` | `Sx::DevBridge` | Localhost HTTP/1.1 + RFC 6455 WebSocket live explorer, 13 JSON-RPC methods, embedded SPA, streaming `/dump` (Dev only — emits `#pragma message` warning in Release). |
| `SX_ENABLE_PROFILES` | `0` | `Sx::Profile` | `buildId`-keyed fast cold-start `BindingSet` cache & metadata-validated JSON hotfix overrides. |
| `SX_ENABLE_CRASHGUARD` | `0` | `Sx::CrashGuard` | Last-chance VEH / async-signal-safe POSIX crash report (`sx_last_crash.txt`) with env, RVA, native/managed stacks, hooks & last 64 logs. |
| `SX_ENABLE_BINARY_ANALYSIS` | `0` | `Sx::Binary::*` | XOM-safe `ImageView` / `FunctionIndex`, SIMD IDA & masked `Arm64Pattern`, zero-Capstone `XRefEngine`, `GlobalMetadataView`, 4-stage stripped `ExportRecovery`. |
| `SX_ENABLE_COROUTINES` | `0` | `Sx::Unity::Coro<T>` | C++20 frame-paced coroutines (`NextFrame`, `WaitSeconds`, `WaitUntil`, `BoundTo`, `co_await Task`/`AsyncOperation`) with zero `<coroutine>` cost when `0`. |
| `SX_ENABLE_TRACER` | `0` | `Sx::Tracer` | Zero-ASM, 0-HW-slot `MethodInfo::invoker_method` call tracer & Chrome/Perfetto JSON exporter. |
| `SX_ENABLE_WATCH` | `0` | `Sx::Watch` | Tier 1 GC-safe `FieldWatcher` snapshot diffs + Tier 2 4-platform write-trap attribution (`DR0–DR3` / non-root `mprotect` / iOS `arm_debug_state64_t`). |
| `SX_DEBUG_CHECKS` | `1` Debug / `0` Release | `Sx::Debug` | One-shot thread-attachment, main-thread, null-handle checks & bind-time `VerifyDirectCallAbi<Ret(Args...)>`. |

> **Always available in `core.h` / `SxIL2CPP::Core`:** `Sx::Memory::Patch` (atomic RAII cross-arch memory/code patcher) and `tools/sx_cli.py` (zero-pip Python 3.10+ offline diff, SDK generator, RE script exporter, and DevBridge CLI).

---

## Documentation Map (`docs/`)

### Per-OS Beginner Setup Guides (`docs/setup/`)

| Target OS | Beginner Step-by-Step Guide | What You'll Build & Configure |
|---|---|---|
| **Windows** | **[Windows Setup Guide](docs/setup/Windows.md)** | `x64` & `Win32`/`x86`, Visual Studio 2022 (`SxIL2CPP_v2.props`) & CMake, static MinHook, Loader-Lock-safe `DllMain`, local mock tests, Wine/Proton & Steam Deck. |
| **Linux** | **[Linux Setup Guide](docs/setup/Linux.md)** | `x86_64` & `aarch64`, CMake + static Dobby (`prebuild_dobby.sh`), `GameAssembly.so` vs `libil2cpp.so`, `LD_PRELOAD` / Steam Runtime, local `DevBridge`. |
| **Android** | **[Android Setup Guide](docs/setup/Android.md)** | Root & Non-Root, `arm64-v8a` / `armeabi-v7a` / `x86_64`, APK ABI check, Gradle+CMake & `ndk-build`, BlueStacks/MuMu native bridge & Split-APK (`extractNativeLibs="false"`). |
| **iOS** | **[iOS Setup Guide](docs/setup/iOS.md)** | Non-Jailbroken (`SX_IOS_JAILBROKEN=0` Titanox 6-hook limit + `.ipa` sideloading) AND Jailbroken (`SX_IOS_JAILBROKEN=1` Rootless/Rootful Theos + Dobby/ElleKit/Substrate), `iproxy` + `DevBridge`. |

### Complete Reference & Deep-Dive Guides (`docs/`)

| Guide | Topics Covered |
|---|---|
| **[Complete API & Cross-Reference Directory](docs/APIReference.md)** | Master index of all **9 root umbrellas**, **77 public `.hpp` headers** across 12 subsystems, `tools/sx_cli.py`, exact macro/CMake matrix, 5 feature-to-feature XRef clusters, and "Which Tool / API Do I Use When...?" decision guide. |
| **[Getting Started](docs/GettingStarted.md)** | Drop-in `include.h` vs modular umbrellas, `config.h` toggles, `Sx::Init` / `InitAsync` / `Shutdown`, `Sx::Result<T, Error>`, `SX_DEBUG_CHECKS`, `ThreadGuard`, `Sx::Log`, `Platform::{SafeMem, Paths, Env, ModuleWatcher}`. |
| **[Platform Build Guides](docs/Platforms.md)** | Windows (VS 2022 `.sln`/`SxIL2CPP_v2.props` & CMake `x64`/`Win32`), Linux (CMake + `prebuild_dobby.sh`), Android Root & Non-Root (Gradle/CMake/`Android.mk`, BlueStacks `x86_64`, native-bridge), iOS JB & Non-JB (`SxIL2CPP_v2.theos.mk`, Titanox 6-hook rules), and 4-platform CI/CTest. |
| **[Resolver, Mirror & Patterns](docs/ResolverAndPatterns.md)** | Metadata handles, lock-free `FlatClassTable`, declarative `Sx::Mirror`, `Bindings` v2 + `BindingSet` + `BindingHealthReport`, canonical patterns, `NameClassifier`, `<4 MiB` `MetadataIndex`, and relational/fuzzy `Query` v2. |
| **[Managed Types & GC Safety](docs/ManagedTypesAndGC.md)** | `GcRoot`/`GcPinned`/`GcWeakRef`/`GcWriteField`, C#-style `ManagedArg` ergonomics, zero-alloc `String`, `Array`/`ByteArray`, `List::Pin()`, `Dictionary::operator[]`, `HashSet`/`Queue`/`Stack`, `ModernTypes`, zero-JIT stateful `ManagedCallback` & `EventSubscription`, 3-tier `RuntimeLayout`, `FastStackWalk`. |
| **[Hooking Guide](docs/Hooking.md)** | Zero-slot-first `SmartRouter`, `HookHub` RCU priority chains, 16-stripe `Quiescence`, `VTableHook` (subclass propagation & PAC), `ScopedHook`, `ICallHook`, ABI-aware `CallMethodOriginal`, and iOS Non-JB Titanox mechanics. |
| **[Unity Helpers & Inspector](docs/UnityHelpers.md)** | `UnityObjectPtr`/`UnityObjectCache`, zero-HW-hook `Unity::Lifecycle`, wait-free `TripleSnapshot<T>` & `Screen`/`CameraProjection`, Unity 2018–6000+ `Engine`/`Physics`/`Rendering`/`Services`, opt-in `Coro<T>`, `Dispatcher`, `ICall`, `Math`, `ObjectInspector` & `ObjectScanner`. |
| **[Standalone Dumpers & CLI](docs/Dumpers.md)** | `Sx::Dumper::{Normal, Advanced, Json, StreamJsonToCallback, RunPipeline}`, Pattern Collision Linter, streamed JSON Schema v1, canonical pattern parity, and `tools/sx_cli.py` (`diff`, `sdkgen --matrix`, `export`, `connect`). |
| **[DevBridge & Diagnostics Tooling](docs/DevBridgeAndTooling.md)** | Opt-in `Sx::DevBridge` HTTP/WebSocket live explorer & JSON-RPC reference, `Sx::Profile` caching & hotfix overrides, `tools/sx_cli.py connect`, `Sx::CrashGuard`, `Sx::Tracer` (Perfetto JSON), and `Sx::Watch` (field diffs & 4-platform traps). |
| **[Binary Analysis & Memory Patching](docs/BinaryAnalysis.md)** | Opt-in `Sx::Binary::{ImageView, FunctionIndex, Pattern/Arm64Pattern, XRefEngine, GlobalMetadataView, ExportRecovery}` and always-on atomic RAII `Sx::Memory::Patch`. |

---

## Obsidian Knowledge Vault (`obsidian_vault/`)

`SxIL2CPP_v2` ships with a full, locally browsable **Obsidian Knowledge Vault** inside `obsidian_vault/`:

- **100 cross-linked Markdown notes** covering every single public header, class, function, foundational concept, and end-to-end production recipe.
- **[Architecture Map.canvas](obsidian_vault/Architecture%20Map.canvas)** — interactive spatial canvas organizing all **100 notes** into **10 visual layer groups** linked by **22 architectural dependency edges**.
- **Pre-configured `.obsidian/` Graph View** — 9 color-coded layer groups (`00 - Home` + layers `01` through `08`) with directed dependency arrows ready out of the box.

### How to Open It

1. Launch **Obsidian** → click **Open folder as vault** → select `SxIL2CPP_v2/obsidian_vault/`.
2. Start at **`00 - Home.md`**, open **`Architecture Map.canvas`** for the visual subsystem map, or press `Ctrl+G` (`Cmd+G` on macOS) to explore the color-coded **Graph View**.

### Vault Entry Points (Browsable on GitHub or in Obsidian)

| Section | Entry Point | Scope |
|---|---|---|
| **Dashboard & Visual Map** | [00 - Home](obsidian_vault/00%20-%20Home.md) · [Architecture Map.canvas](obsidian_vault/Architecture%20Map.canvas) | Top-level Mermaid architecture map, subsystem index, concepts, and quick-start links. |
| **01 — Concepts (7 Notes)** | [ManagedHandle & GC Safety](obsidian_vault/01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [C#-Style Ergonomics](obsidian_vault/01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md) · [Obfuscation & Pattern Matching](obsidian_vault/01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Cross-Platform Architecture](obsidian_vault/01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Non-JB iOS 6-Hook Budget Strategy](obsidian_vault/01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Threading & Main-Thread Dispatch](obsidian_vault/01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [Compile-Time & Opt-In Policy](obsidian_vault/01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) | Core invariants governing handles, GC barriers, obfuscation resilience, threading, and opt-in build hygiene. |
| **02 — Platform & Core MOC** | [_Platform & Core MOC](obsidian_vault/02%20-%20Platform%20&%20Core/_Platform%20&%20Core%20MOC.md) | `config.h`, umbrellas, `Platform/*`, `Exports`, `Initializer`, `RuntimeLayout`, `GcHandle`, `Marshal`, `Bindings`, `ICall`, `Log`, `Result`, `DebugChecks`, `UnityDispatcher`, `Profile`. |
| **03 — API & Reflection MOC** | [_API & Reflection MOC](obsidian_vault/03%20-%20API%20&%20Reflection/_API%20&%20Reflection%20MOC.md) | `Domain`, `Assembly`, `Image`, `Class`, `Type`, `Field`, `Method`, `Property`, `Event`, `Object`, `Exception`, `Query v2`, `MetadataIndex`, `NameClassifier`, `Mirror`. |
| **04 — System Types MOC** | [_System Types MOC](obsidian_vault/04%20-%20System%20Types/_System%20Types%20MOC.md) | `TypeMap`, `ManagedArg`, `String`/`SmallCStr`, `Array`/`ByteArray`, `List`, `Dictionary`, `HashSet`/`Queue`/`Stack`, `Delegate`/`ManagedCallback`, `Enum`, `Nullable`/`Span`, `ModernTypes`, `Diagnostics`, `Math`. |
| **05 — Unity Engine MOC** | [_Unity Engine MOC](obsidian_vault/05%20-%20Unity%20Engine/_Unity%20Engine%20MOC.md) | `UnityObjectPtr`, `Engine` facades, zero-HW-hook `Lifecycle`, `TripleSnapshot`/`UnityObjectCache`, `Screen`/`CameraProjection`, `Coroutines`, `Physics`, `Rendering`, `Services`. |
| **06 — Hooking & Memory MOC** | [_Hooking & Memory MOC](obsidian_vault/06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md) | `Hook`/`ScopedHook`, `VTableHook`, `Quiescence`, `HookHub`, `SmartRouter`/`ICallHook`, `Memory::Patch`, Non-JB iOS `Titanox`. |
| **07 — Dumpers & Tooling MOC** | [_Dumpers & Tooling MOC](obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/_Dumpers%20&%20Tooling%20MOC.md) | Standalone `DumperPipeline`, `sx_cli.py`, `ObjectInspector`, `ObjectScanner`, `DevBridge`, `CrashGuard`, `Tracer`, `Watch`, `Binary::*`. |
| **08 — Real-World Recipes (5 Blueprints)** | [_Recipes MOC](obsidian_vault/08%20-%20Real-World%20Recipes/_Recipes%20MOC.md) · [ESP & Aimbot](obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md) · [BeeByte Survival](obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md) · [Non-JB iOS 6-Hook](obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md) · [Non-Root Android & BlueStacks](obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md) · [Mobile Live Debugging](obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md) | Production blueprints connecting every subsystem end-to-end across all 4 platforms. |

---

## Repository Layout

```text
SxIL2CPP_v2/
├── config.h                     # Platform/arch detection, iOS mode, and feature toggles
├── include.h                    # Single drop-in public header + namespace Sx aliases
├── core.h / api.h / system.h / unity.h / hooks.h / inspector.h / dumper.h
├── include/SxIL2CPP/            # 77 thin C++20 headers across 12 subsystems
├── src/                         # Library implementations
├── third_party/                 # Cleanly vendored static backends (minhook, dobby, titanox)
├── tools/sx_cli.py              # Zero-pip Python 3.10+ CLI (diff, sdkgen, export, connect)
├── scripts/                     # Dobby prebuild helpers (prebuild_dobby.sh / .ps1)
├── build/                       # Android.mk, Application.mk, SxIL2CPP_v2.theos.mk
├── tests/                       # Portable 4-profile MockGameAssembly & TestRunner
├── docs/                        # 10 reference guides + 4 per-OS beginner setup guides (docs/setup/)
├── obsidian_vault/              # 100 cross-linked Markdown notes, Architecture Map.canvas & .obsidian/
├── .ai/                         # Persistent AI architecture, conventions, gotchas & worklog
└── LICENSE                      # MIT License
```

---

## License & Credits

- **Author:** [Sxitxma](https://github.com/Sxitxma)
- **License:** [MIT License](LICENSE)
- **Vendored Third-Party Libraries:**
  - [MinHook](third_party/minhook/LICENSE.txt) (BSD 2-Clause)
  - [Dobby](third_party/dobby/LICENSE) (Apache 2.0)
  - [Titanox](third_party/titanox/NOTICE.txt) (ARM64 Hardware-Breakpoint & Page-Fault Engine, audited & extended for SxIL2CPP_v2 — see [CHANGES.md](third_party/titanox/CHANGES.md))
