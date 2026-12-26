# `SxIL2CPP_v2` Architecture & Module Map

> Persistent AI handoff document covering Phases 0–5 + Full 85-Item Hardening Audit (77 public `.hpp` headers, 11 root umbrella headers + `config.h`, 64 `.cpp` sources, 80 per-feature docs + 9 overview guides + 4 OS setup guides, zero-pip `tools/sx_cli.py`). Keep synchronized with code changes per [`AI_GUIDELINES.md`](../AI_GUIDELINES.md).

---

## 1. Design Philosophy

`SxIL2CPP_v2` is a cross-platform C++20 IL2CPP runtime toolkit targeting Unity 2018 through Unity 6 (6000+) across Windows (`x64`/`x86`), Linux (`x64`/`arm64`), Android (Root & Non-Root: `arm64-v8a`/`armeabi-v7a`/`x86_64`/`x86`), and iOS (Jailbroken & Non-Jailbroken: `arm64`/`arm64e`):

1. **Thin-Header & Zero-`-I` Discipline:** Every public header under `include/SxIL2CPP/` uses forward declarations and relative includes (`#include "../Core/Types.hpp"`), allowing `#include "./SxIL2CPP_v2/include.h"` (or any modular umbrella) with **zero `-I` flags**, zero OS SDK headers (`<windows.h>`, `<winsock2.h>`, `<dlfcn.h>`, `<mach/mach.h>`, `<elf.h>`, `<mach-o/loader.h>`), zero third-party hook headers, zero heavy STL headers (`<iostream>`, `<fstream>`, `<sstream>`, `<regex>`, `<thread>`, `<mutex>`), zero `<functional>` across core/hot headers, and zero `<coroutine>` when `SX_ENABLE_COROUTINES == 0`.
2. **Zero-Overhead Hot Paths:** `FlatClassTable` (lock-free immutable metadata slabs), `<functional>`-free `TinyResolver` + 3-state atomic `BoundClass`/`BoundField<T>`/`BoundMethod<Ret(Args...)>`, lock-free atomic `Sx::Mirror<Derived, Base>`, lock-free per-class BCL method caches (`List`/`Dictionary`/`HashSet`/`Queue`/`Stack`/`Task`/`AsyncOperation`), wait-free SPSC `TripleSnapshot<T>`, and lock-free RCU `HookHub` + 16-stripe `QuiescenceSlot`.
3. **Zero Hardcoded Offsets:** 3-tier structural `RuntimeLayout` (Tier 1 Name → Tier 2 Structural for 100%-obfuscated corlib → Tier 3 arch-safe Fallback) plus runtime field probing for `RaycastHit`/`RaycastHit2D`/`PlayerLoop`/`VTableHook`.
4. **GC & Thread Safety by Construction:** `ManagedHandleTag` / `ManagedHandle` concept (`sizeof == sizeof(void*)`, trivially copyable), automatic `GcWriteField` barriers, call-scoped `Core/Marshal.hpp` `MarshalScope<N>`, move-only RAII `GcRoot`/`GcPinned`/`GcWeakRef`/`UnityObjectPtr`/`UnityObjectCache`, RAII `ThreadGuard`, timeout-UAF-safe `UnityDispatcher`, and zero-HW-hook `Unity::Lifecycle`.
5. **Opt-In Bloat Control (`SX_ENABLE_* = 0` Default Policy):** Heavy dev, diagnostic, coroutine, and binary-analysis subsystems default to `0` in `config.h`, compiling to inline no-op stubs in headers (and tiny disabled-anchor symbols in `.cpp` for static archive cleanliness).
6. **Strict Layering & Standalone Dumpers:** `Dumper/` (`dumper.h` / `SxIL2CPP::Dumper`) is 100% independent of `Core/`, `API/`, `System/`, and `Sx::Init()`.

---

## 2. Module Dependency Map

```text
  config.h  (auto-detect / manual platform & arch, iOS mode, all feature toggles)
     │
     ▼
  Platform/   (Platform, DynLib [PE/ELF/Mach-O + O(S) EnumerateExports],
     │         SafeMem [ReadNoFault/TryRead/SafeCall], Paths [zero-JNI/ObjC],
     │         Env [Wine/Proton/SteamDeck/BlueStacks/ModuleBuildId], ModuleWatcher)
     ▼
  Core/       (Types [ManagedHandleTag], Result [ErrorCode/Result<T,E>], Log [multi-sink + 64-ring],
     │         Exports [O(S) affix recovery], RuntimeLayout [3-tier structural + Unity 6 probes],
     │         CacheRegistry [LIFO shutdown], ThreadGuard, GcHandle, Marshal, ICall,
     │         Bindings [v2 + ResolveChain + BindingSet], Profile [opt-in],
     │         UnityDispatcher [TaskState + ResultBox], DebugChecks [SX_CHECK_* + VerifyDirectCallAbi],
     │         Initializer [Init + InitAsync + Shutdown])
     ├── Memory/ (Patch — always-on atomic RAII cross-arch code/data patcher)
     ▼
  API/        (Domain, Assembly, Image, Type, Class [FlatClassTable], Field, Method, Property,
     │         Event, Object, Exception, NameClassifier, MetadataIndex [<4 MiB CSR],
     │         Query [v2 relational/fuzzy], Mirror [declarative C++20 class mirrors])
     ▼
  System/     (Math, Nullable [Mono/CoreFX], String [zero-alloc SmallCStr/Equals/Intern],
     │         TypeMap, Array/ByteArray, List [Pin/AsSpan], Dictionary [ValueProxy],
     │         ManagedArg, Collections [HashSet/Queue/Stack], ModernTypes [DateTime/TimeSpan/
     │         Guid/Decimal/ValueTuple/NativeArray/AsyncOperation/Task],
     │         Delegate [zero-JIT stateful ManagedCallback + EventSubscription], Enum, Diagnostics)
     ▼
  Unity/      (UnityObject/UnityObjectPtr, Snapshot [TripleSnapshot/UnityObjectCache],
               Screen [CameraProjection], Engine [Unity 2018-6000+], Lifecycle [zero-HW-hook],
               Physics, Rendering, Services, Coroutine [opt-in Coro<T>])

  ── Orthogonal & Opt-In Modules ──
  Hooking/     (Quiescence, Hook/ScopedHook, VTableHook [in Core], HookHub [zero-JIT RCU],
                SmartRouter [ICall->VTable->Page->HW/Inline]) -> Platform + Core + third_party/* (in .cpp)
  Inspector/   (ObjectInspector [DAG/surrogates], ObjectScanner [ScopedGcDisable/FlatPtrSet]) -> Core + API
  Dumper/      (Normal, Advanced [Collision Linter], Json [v1 streamed], DumperPipeline) -> STANDALONE
  Diagnostics/ (CrashGuard [opt-in], Tracer [opt-in Perfetto], Watch [opt-in diff + 4-platform traps])
  DevBridge/   (DevBridge [opt-in HTTP/1.1 + WS + 13 JSON-RPC + embedded SPA])
  Binary/      (ImageView/FunctionIndex, Pattern/Arm64Pattern, XRefEngine, GlobalMetadata, ExportRecovery [opt-in])
  tools/       (sx_cli.py — zero-pip Python 3.10+ diff, sdkgen --matrix, export [6 RE tools], connect)
```

---

## 3. Modular Umbrellas & CMake Targets

| Umbrella Header | Pulls In | Primary CMake Target |
|---|---|---|
| `core.h` | `config.h`, `Platform/*`, `Core/*`, `Memory/Patch.hpp` | `SxIL2CPP::Core` |
| `api.h` | `core.h`, `API/*` | `SxIL2CPP::Core` |
| `system.h` | `api.h`, `System/*` | `SxIL2CPP::Core` |
| `unity.h` | `system.h`, `Unity/*` | `SxIL2CPP::Core` (`VTableHook.cpp` lives in `Core` so `Lifecycle.cpp` links without `SX_ENABLE_HOOKS`) |
| `hooks.h` | `core.h`, `Hooking/*` | `SxIL2CPP::Hooks` |
| `inspector.h` | `api.h`, `Inspector/*` | `SxIL2CPP::Inspector` |
| `dumper.h` | `config.h`, `Dumper/*` | `SxIL2CPP::Dumper` (**zero `Core` dependency**) |
| `binary.h` | `core.h`, `Binary/*` (opt-in `SX_ENABLE_BINARY_ANALYSIS`) | `SxIL2CPP::Binary` |
| `diagnostics.h` | `core.h`, `Diagnostics/*` (opt-in `CrashGuard`, `Tracer`, `Watch`) | `SxIL2CPP::CrashGuard` / `Tracer` / `Watch` |
| `devbridge.h` | `core.h`, `DevBridge/*` (opt-in `SX_ENABLE_DEVBRIDGE`) | `SxIL2CPP::DevBridge` |
| `include.h` | All above (`core.h`..`devbridge.h`) + `namespace Sx` aliases | `SxIL2CPP::SxIL2CPP_v2` |

---

## 4. Feature Toggle Policy (`config.h`)

| Toggle Macro | Default | When `0` | Notes |
|---|---|---|---|
| `SX_ENABLE_LOGGING` | `1` | `SX_LOG_*` → `((void)0)` | Standard C++20 `__VA_OPT__` with MSVC traditional fallback |
| `SX_ENABLE_HOOKS` | `1` | Native hooks return `Unsupported` | `VTableHook` remains compiled in `Core` |
| `SX_ENABLE_DUMPER` | `1` | Dumper omitted from build | Standalone `SxIL2CPP::Dumper` target |
| `SX_DEBUG_CHECKS` | `1` Debug / `0` Release | `SX_CHECK_*` → `((void)0)` | One-shot thread/null checks + `MirrorMethod` ABI diagnostics |
| `SX_ENABLE_DEVBRIDGE` | `0` | Inline no-op stubs | Emits `#pragma message` warning if enabled with `NDEBUG` |
| `SX_ENABLE_PROFILES` | `0` | Inline no-op stubs | `Profile.cpp` gated across CMake/`Android.mk`/Theos |
| `SX_ENABLE_CRASHGUARD` | `0` | Inline no-op stubs | `CrashGuard.cpp` gated; pre-allocates scratch at `Install()` |
| `SX_ENABLE_BINARY_ANALYSIS` | `0` | Inline no-op stubs | Gates all 5 `Binary/*.cpp` files |
| `SX_ENABLE_COROUTINES` | `0` | Minimal stubs, **zero `<coroutine>`** | Gates `Coroutine.cpp` and `Task`/`AsyncOperation` `co_await` |
| `SX_ENABLE_TRACER` | `0` | Inline no-op stubs | Gates `Tracer.cpp` (`invoker_method` static dispatcher) |
| `SX_ENABLE_WATCH` | `0` | Inline no-op stubs | Gates `Watch.cpp` (Tier 1 diff + Tier 2 4-platform traps) |

---

## 5. Lifecycle & LIFO `CacheRegistry` Shutdown Order

1. **`Sx::Init(InitOptions)` / `Sx::InitAsync(InitOptions, cb, ud)`:**
   - Waits for `moduleName` (sync poll or event-driven `ModuleWatcher` off OS loader locks).
   - Resolves required + optional `il2cpp_*` exports (`customExportResolver` → `GetSymbol` → single-pass `O(S)` `EnumerateExports` affix learner).
   - Verifies `il2cpp_domain_get() != nullptr`, attaches calling thread, calls `UnityDispatcher::Reset()`, and runs 3-tier `ProbeRuntimeLayout()` **before** publishing `g_initialized.store(true, release)`.
2. **`Sx::Shutdown()`:**
   - Calls `CancelInitAsync()` first.
   - Executes all `CacheRegistry` shutdown hooks in **LIFO order** while `IsInitialized()` is still `true` (stopping `DevBridge`, `Watch`, `Tracer`, `CrashGuard`, `Coroutine`, `Lifecycle`, `HookHub`, `Hook` with quiescence drain; resetting `BindingNode` and `MirrorCacheRegistry`; clearing `MetadataIndex`, `NameClassifier`, `Image`, `FlatClassTable`, `Method`, `String::Intern`, and per-class BCL method caches; waking `UnityDispatcher` waiters).
   - Resets `RuntimeLayout` and `Exports`, then sets `IsInitialized() = false`.

---

## 6. Vendored Backends & Standalone Dumpers

- **`third_party/minhook/`** (Windows `x64`/`x86` — conditional `hde64.c`/`hde32.c`).
- **`third_party/dobby/`** (Linux/Android/JB iOS — `dobby_static` or `SX_DOBBY_PREBUILT_DIR` fast-path via `scripts/prebuild_dobby.{sh,ps1}`).
- **`third_party/titanox/`** (Non-JB iOS `arm64`/`arm64e` — 12 bugs fixed + 5 optimizations; see [`third_party/titanox/CHANGES.md`](../third_party/titanox/CHANGES.md)).
- **`src/Dumper/`** (`DumperEngine`, `NormalDumper`, `AdvancedDumper`, `JsonDumper`, `DumperPipeline`): zero mutable globals, fixed flat buffers (iOS Jetsam-safe), O(1)-clear `PatternCollisionTable`, single-pass 5-sink pipeline, and byte-for-byte canonical pattern parity with `API/`.
