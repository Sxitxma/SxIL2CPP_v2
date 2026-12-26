# Getting Started & Core Reference

`SxIL2CPP_v2` is a cross-platform **C++20** toolkit for reading, calling, and hooking Unity IL2CPP games on **Windows**, **Linux**, **Android** (Root and Non-Root), and **iOS** (Jailbroken and Non-Jailbroken) across **Unity 2018–Unity 6+**.

This guide covers how to include the library, configure [`config.h`](../config.h), and use all **15 `Core/*.hpp` headers**.

> [!TIP]
> **First-time build setup?** Start with your OS guide: [Windows](setup/Windows.md) · [Linux](setup/Linux.md) · [Android](setup/Android.md) · [iOS](setup/iOS.md).
> For full platform helpers, see [Platforms.md](Platforms.md). For a map of every feature and header, see the [All 80 Features Index](APIReference.md).

## Feature Guides

Each feature in this guide has its own short page with quick examples. For the full catalog, see the [All 80 Features Index](APIReference.md).

| Feature Guide | Header | What it covers |
| --- | --- | --- |
| [Config and Umbrella Headers](features/platform/ConfigAndUmbrellas.md) | `config.h`, `include.h`, `core.h`..`devbridge.h` | Root headers, compile switches, OS/CPU macros |
| [Initializer](features/core/Initializer.md) | `Core/Initializer.hpp` | `Sx::Init`, `Sx::InitAsync`, `Sx::Shutdown` |
| [ThreadGuard](features/core/ThreadGuard.md) | `Core/ThreadGuard.hpp` | Safely attach/detach native threads to IL2CPP |
| [UnityDispatcher](features/core/UnityDispatcher.md) | `Core/UnityDispatcher.hpp` | Queue or run calls on Unity's main thread |
| [CacheRegistry](features/core/CacheRegistry.md) | `Core/CacheRegistry.hpp` | LIFO cleanup hooks called on `Sx::Shutdown()` |
| [Types](features/core/Types.md) | `Core/Types.hpp` | Opaque IL2CPP structs, `TypeEnum`, ECMA-335 flags |
| [Exports](features/core/Exports.md) | `Core/Exports.hpp` | Resolved IL2CPP C-API export table (`GetExports`) |
| [RuntimeLayout](features/core/RuntimeLayout.md) | `Core/RuntimeLayout.hpp` | Runtime struct offset and ABI probing |
| [Marshal](features/core/Marshal.md) | `Core/Marshal.hpp` | Automatic C++ ↔ IL2CPP argument and return conversion |
| [ICall](features/core/ICall.md) | `Core/ICall.hpp` | `CachedICall` and `ResolveICall` for Unity native calls |
| [Log](features/core/Log.md) | `Core/Log.hpp` | Thread-safe logging, custom sinks, 64-line history |
| [`Result<T, E>`](features/core/Result.md) | `Core/Result.hpp` | No-exception error handling with `ErrorCode` |
| [DebugChecks](features/core/DebugChecks.md) | `Core/DebugChecks.hpp` | Thread/null checks and direct-call ABI checks |
| [Profile](features/core/Profile.md) | `Core/Profile.hpp` | Opt-in binding cache and JSON hotfix overrides |
| [GcHandle](features/core/GcHandle.md) | `Core/GcHandle.hpp` | `GcRoot`, `GcPinned`, `GcWeakRef`, `GcWriteField` |
| [Bindings](features/core/Bindings.md) | `Core/Bindings.hpp` | Atomic cached bindings, fallback chains, health reports |

---

## 1. Including the Library

Drop the `SxIL2CPP_v2/` folder into your project and compile with **C++20** (`/std:c++20` on MSVC, `-std=c++20` on Clang/GCC). Every public header uses relative paths, so you do not need extra `-I` include flags. → Full guide: [Config and Umbrella Headers](features/platform/ConfigAndUmbrellas.md)

```cpp
// Option 1: Include everything (also adds short Sx::String, Sx::List, ... aliases)
#include "./SxIL2CPP_v2/include.h"

// Option 2: Include only the parts you use for faster builds
#include "./SxIL2CPP_v2/core.h"      // Platform + Core + Memory/Patch
#include "./SxIL2CPP_v2/api.h"       // core.h + Reflection, Query, Mirror
#include "./SxIL2CPP_v2/system.h"    // api.h + C# Strings, Collections, Math, Delegates
```

| Root Header | What it includes | Main use |
|---|---|---|
| [`include.h`](../include.h) | All headers below + `Binary`, `Diagnostics`, `DevBridge`, and 22 `Sx::*` aliases | Easiest single-line setup |
| [`core.h`](../core.h) | [`config.h`](../config.h), `Platform/*.hpp`, `Core/*.hpp` (15), `Memory/Patch.hpp` | Runtime init, threads, logging, GC, ICalls, patching |
| [`api.h`](../api.h) | `core.h` + `API/*.hpp` (15) | Reflection, `Query`, `Mirror` ([ResolverAndPatterns.md](ResolverAndPatterns.md)) |
| [`system.h`](../system.h) | `api.h` + `System/*.hpp` (13) | C# strings, collections, delegates, math ([ManagedTypesAndGC.md](ManagedTypesAndGC.md)) |
| [`unity.h`](../unity.h) | `system.h` + `Unity/*.hpp` (9) | `GameObject`, `Transform`, `Camera`, `Lifecycle` ([UnityHelpers.md](UnityHelpers.md)) |
| [`hooks.h`](../hooks.h) | `core.h` + `Hooking/*.hpp` (5) | Native and managed hooks ([Hooking.md](Hooking.md)) |
| [`inspector.h`](../inspector.h) | `api.h` + `Inspector/*.hpp` (2) | Live object inspection & heap scanning ([DevBridgeAndTooling.md](DevBridgeAndTooling.md)) |
| [`dumper.h`](../dumper.h) | `config.h` + `Dumper/*.hpp` (2) | Standalone runtime dumper — no `Sx::Init()` needed ([Dumpers.md](Dumpers.md)) |
| [`binary.h`](../binary.h) | `core.h` + opt-in `Binary/*.hpp` (5) | In-process binary analysis, pattern scans, XRefs, export recovery ([BinaryAnalysis.md](BinaryAnalysis.md)) |
| [`diagnostics.h`](../diagnostics.h) | `core.h` + opt-in `Diagnostics/*.hpp` (3) | `CrashGuard`, `Tracer`, and `Watch` ([DevBridgeAndTooling.md](DevBridgeAndTooling.md)) |
| [`devbridge.h`](../devbridge.h) | `core.h` + opt-in `DevBridge/DevBridge.hpp` (1) | Localhost HTTP/WebSocket live explorer ([DevBridgeAndTooling.md](DevBridgeAndTooling.md)) |

- **Must know:** If you include `system.h` instead of `include.h`, use `Sx::System::String`, `Sx::System::List`, etc.

---

## 2. Configuring `config.h`

[`config.h`](../config.h) holds compile-time switches for target OS, CPU, hooking mode, and optional features. By default (`SX_AUTO_DETECT_PLATFORM 1`), it detects your OS and CPU automatically from compiler macros; you can override any switch in `config.h` or via `-D` flags. → Full guide: [Config and Umbrella Headers](features/platform/ConfigAndUmbrellas.md)

```cpp
// Example: manual cross-compile override (before including headers or via -D)
#define SX_AUTO_DETECT_PLATFORM 0
#define SX_PLATFORM_ANDROID     1
#define SX_ARCH_ARM64           1
#define SX_ENABLE_PROFILES      1
```

> [!WARNING]
> Always check macros with `#if SX_PLATFORM_WINDOWS`, **never** `#ifdef SX_PLATFORM_WINDOWS`. `config.h` sets every unused flag to `0`.

| Macro | Default | What it controls |
|---|---|---|
| `SX_AUTO_DETECT_PLATFORM` | `1` | Auto-detects `SX_PLATFORM_{WINDOWS,ANDROID,IOS,LINUX}` and `SX_ARCH_{X64,ARM64,ARM32,X86}` |
| `SX_IOS_JAILBROKEN` / `SX_IOS_USE_SUBSTRATE` | `0` / `0` | iOS mode: `0` = Non-JB Titanox (**max 6 HW hooks**), `1` = JB Dobby (or ElleKit/Substrate if `1`) |
| `SX_ENABLE_LOGGING` / `HOOKS` / `DUMPER` | `1` | Set to `0` to strip logging, native hooks, or the dumper from your build |
| `SX_DEBUG_CHECKS` | `1` Debug / `0` Rel | Enables `SX_CHECK_*` assertions and `Mirror` ABI checks; compiles out when `0` |
| `SX_ENABLE_PROFILES` | `0` | Opt-in binding cache & JSON hotfixes (`Core/Profile.hpp`) |
| `SX_ENABLE_DEVBRIDGE` / `CRASHGUARD` / `TRACER` / `WATCH` | `0` | Opt-in debug tools; zero cost when `0` ([DevBridgeAndTooling.md](DevBridgeAndTooling.md)) |
| `SX_ENABLE_BINARY_ANALYSIS` / `SX_ENABLE_COROUTINES` | `0` | Opt-in binary scanner ([BinaryAnalysis.md](BinaryAnalysis.md)) and `Coro<T>` ([UnityHelpers.md](UnityHelpers.md)) |
| `SX_INIT_TIMEOUT_MS` / `SX_GAME_ASSEMBLY_NAME` | `15000` / per-OS | Default `Sx::Init()` timeout and binary name (`GameAssembly.dll`, `libil2cpp.so`, `UnityFramework`) |

---

## 3. Core Subsystem Reference (`Core/*.hpp`)

### 3.1 Startup & Shutdown (`Core/Initializer.hpp`)

`Initializer.hpp` starts up and tears down the IL2CPP bridge. It is mainly used to wait for the game library to load, resolve IL2CPP exports, and clean everything up on unload. → Full guide: [Initializer](features/core/Initializer.md)

```cpp
// Safe to call from DllMain, JNI_OnLoad, or __attribute__((constructor))
void StartMod() {
    Sx::InitOptions opts{};
    opts.timeoutMs = 30000;
    Sx::InitAsync(opts, [](Sx::InitResult res, void*) {
        if (res != Sx::InitResult::Ok) return;
        Sx::ThreadGuard guard;
        SX_LOG_INFO("Mod", "IL2CPP ready at 0x%llx", (unsigned long long)Sx::ModuleBase());
    });
}

void StopMod() {
    Sx::Shutdown(); // Cancels async init, runs shutdown hooks, and clears caches
}
```

| API | What it does |
|---|---|
| `Sx::Init(options)` | Blocking startup; returns `InitResult` (`Ok`, `AlreadyInitialized`, `ModuleNotFound`, `MissingRequiredExports`, `DomainUnavailable`) |
| `Sx::InitAsync(options, cb, ud)` | Non-blocking startup on a worker thread; safe inside OS loader locks |
| `Sx::CancelInitAsync()` / `Sx::Shutdown()` | Cancels pending async init / cleanly tears down all hooks, caches, and dispatcher |
| `Sx::IsInitialized()` / `ModuleBase()` / `Module()` / `RawDomain()` | Checks ready state and gets runtime base address, module handle, or `Il2CppDomain*` |

- **Must know:** Never call blocking `Sx::Init()` inside `DllMain` or `JNI_OnLoad` — use `Sx::InitAsync()`.

### 3.2 Thread Attachment (`Core/ThreadGuard.hpp`)

`ThreadGuard.hpp` safely attaches a native C++ thread to the IL2CPP VM and detaches it on scope exit. It is mainly used in background threads, render hooks, and `InitAsync` callbacks before touching any IL2CPP API. → Full guide: [ThreadGuard](features/core/ThreadGuard.md)

```cpp
void WorkerThreadFunc() {
    Sx::ThreadGuard guard; // Attaches if needed; detaches on exit only if it attached
    if (!guard) return;
    SX_LOG_INFO("Worker", "Attached=%d", Sx::IsThreadAttached());
}
```

- **Must know:** Attaching a thread makes IL2CPP metadata and GC safe, **not** UnityEngine main-thread calls like `Transform` or `GameObject::Find` — use `Sx::Dispatcher` for those.

### 3.3 Main-Thread Dispatcher (`Core/UnityDispatcher.hpp`)

`UnityDispatcher.hpp` queues work from background or render threads to run safely on Unity's main thread. It is mainly used whenever a UI button or worker thread needs to call `UnityEngine` APIs. → Full guide: [UnityDispatcher](features/core/UnityDispatcher.md)

```cpp
// Fire-and-forget from an ImGui or worker thread
Sx::Dispatcher::Post([] { /* runs on Unity main thread */ });

// Synchronous call with return value (safe even if it times out)
auto count = Sx::Dispatcher::RunSyncResult([]() -> int {
    return 42;
}, /*timeoutMs=*/3000);
```

| API (`Sx::Dispatcher`) | What it does |
|---|---|
| `Post(task)` | Queues a fire-and-forget callback for the next `Tick()` |
| `RunSync(task, timeoutMs)` / `RunSyncResult(fn, timeoutMs)` | Runs synchronously on main thread (inline if already on main thread); returns `bool` or `std::optional<Ret>` |
| `Tick(maxTasks)` / `AttachMainThread()` / `IsMainThread()` | Drains queued tasks on the main thread (pumped automatically by `Unity::Lifecycle`, [UnityHelpers.md](UnityHelpers.md)) |

### 3.4 Shutdown Hooks (`Core/CacheRegistry.hpp`)

`CacheRegistry.hpp` tracks cleanup callbacks that run in reverse (LIFO) order during `Sx::Shutdown()`. It is mainly used to release global `GcRoot`s and custom caches while `Sx::IsInitialized()` is still `true`. → Full guide: [CacheRegistry](features/core/CacheRegistry.md)

```cpp
static Sx::GcRoot<Il2CppObject> g_localPlayer;
Sx::RegisterShutdownHook([] { g_localPlayer.Reset(); }); // Fast function-pointer hook

// Stateful lambda returns a token you can unregister early
uint64_t tok = Sx::RegisterShutdownHook([&myCache] { myCache.clear(); });
Sx::UnregisterShutdownHook(tok);
```

### 3.5 Core VM Types & Attributes (`Core/Types.hpp`)

`Types.hpp` forward-declares all 21 opaque IL2CPP structs (`Il2CppClass`, `Il2CppObject`, `MethodInfo`, `FieldInfo`, etc.) without needing Unity's SDK headers. It also defines the `Sx::ManagedHandle` concept, `Sx::TypeEnum`, and ECMA-335 attribute flags (`FieldAttr`, `MethodAttr`, `TypeAttr`, `ParamAttr`). → Full guide: [Types](features/core/Types.md)

```cpp
Sx::Field f = playerClass.Field("health");
bool isPubStatic = ((f.Flags() & Sx::FieldAttr::AccessMask) == Sx::FieldAttr::Public)
                && ((f.Flags() & Sx::FieldAttr::Static) != 0);
bool isFloat = (f.GetType().Kind() == Sx::TypeEnum::R4);
```

- **Must know:** Every managed wrapper (`Sx::Object`, `Sx::String`, `Sx::List<T>`, `Sx::Mirror`, etc.) inherits `Sx::ManagedHandleTag`, is `sizeof(void*)`, and is trivially copyable.

### 3.6 Runtime Exports (`Core/Exports.hpp`)

`Exports.hpp` resolves and stores all 165 IL2CPP C-API exports (76 required, 89 optional) in `Sx::GetExports()`. It is mainly used automatically by `Sx::Init()`, and can also accept a custom resolver or auto-recover obfuscated prefixed/suffixed `il2cpp_*` names. → Full guide: [Exports](features/core/Exports.md)

```cpp
const auto& ex = Sx::GetExports();
if (ex.il2cpp_gc_get_used_size) { // Always null-check optional exports!
    SX_LOG_INFO("GC", "Used heap: %lld bytes", (long long)ex.il2cpp_gc_get_used_size());
}
```

- **Must know:** If a game strips its export table completely, set `InitOptions::customExportResolver` using `Sx::Binary::ExportRecovery` ([BinaryAnalysis.md](BinaryAnalysis.md)).

### 3.7 Automatic Layout Probing (`Core/RuntimeLayout.hpp`)

`RuntimeLayout.hpp` probes internal struct offsets and ABI flags at startup instead of hardcoding Unity versions. It is mainly used under the hood by `Array`, `List`, `Dictionary`, `Delegate`, `Nullable`, and `UnityObject` so your code works from Unity 2018 through Unity 6+. → Full guide: [RuntimeLayout](features/core/RuntimeLayout.md)

```cpp
const Sx::RuntimeLayout& lay = Sx::Layout();
SX_LOG_INFO("Layout", "%s (list=%s, dummyThis=%d)",
            lay.Summary().c_str(), Sx::LayoutSourceName(lay.list.source),
            lay.staticMethodHasDummyThis ? 1 : 0);
```

- **Must know:** Probing tries known field names (`LayoutSource::Name`), falls back to field type shapes (`Structural`) if obfuscated, and finally safe defaults (`Fallback`).

### 3.8 Call Marshaling (`Core/Marshal.hpp`)

`Marshal.hpp` (`Sx::Detail`) converts C++ values to IL2CPP arguments and unwraps return values automatically. It is mainly used behind the scenes by `Method::Invoke`, `Field::Set`, `BoundMethod`, and `MirrorMethod` so you can pass `ManagedHandle`s, `GcRoot`s, and C++ strings directly. → Full guide: [Marshal](features/core/Marshal.md)

```cpp
// MarshalScope automatically converts "Hero" to a GC-rooted Il2CppString* for the call
setNameMethod.Invoke<void>(playerObj, "Hero");
std::string currentName = getNameMethod.Invoke<std::string>(playerObj);
```

- **Must know:** Temporary C++ string arguments are kept alive in a stack `MarshalScope` only until the managed call returns — zero overhead when no string arguments are passed.

### 3.9 Internal Calls (`Core/ICall.hpp`)

`ICall.hpp` resolves Unity C++ engine functions registered via `il2cpp_resolve_icall`. It is mainly used to call fast native engine functions like `UnityEngine.Time::get_deltaTime` directly without reflection overhead. → Full guide: [ICall](features/core/ICall.md)

```cpp
static Sx::CachedICall<float()> g_getDeltaTime{"UnityEngine.Time::get_deltaTime"};
if (g_getDeltaTime) {
    float dt = g_getDeltaTime();
}
// One-off lookup: auto fn = Sx::ResolveICall<void(*)(float)>("UnityEngine.Time::set_timeScale");
```

- **Must know:** `CachedICall` resolves once lazily on first use; call `.Reset()` in a shutdown hook if you reload the runtime.

### 3.10 Logging (`Core/Log.hpp`)

`Log.hpp` provides thread-safe, `printf`-style logging routed to the native platform log (`OutputDebugStringA`/stderr, `logcat`, `os_log`) plus up to 8 custom sinks and a 64-entry history ring buffer. It is mainly used for debugging mods and feeding in-game consoles or crash reports. → Full guide: [Log](features/core/Log.md)

```cpp
Sx::Log::SetLevel(Sx::Log::Level::Debug);
uint32_t sink = Sx::Log::AddSink([](Sx::Log::Level, std::string_view tag, std::string_view msg, void*) {
    // Forward to ImGui log window or file
});
SX_LOG_INFO("Init", "Loaded module base 0x%llx", (unsigned long long)Sx::ModuleBase());
Sx::Log::RemoveSink(sink);
```

- **Must know:** Macros `SX_LOG_TRACE`, `SX_LOG_DEBUG`, `SX_LOG_INFO`, `SX_LOG_WARN`, and `SX_LOG_ERROR` compile out completely when `SX_ENABLE_LOGGING` is `0`. `Sx::Log::GetRecentLogs()` returns the last 64 entries.

### 3.11 No-Exception Error Handling (`Core/Result.hpp`)

`Result.hpp` provides `Sx::Result<T, E = Sx::Error>` and `Sx::ErrorCode` for error handling without C++ exceptions (`-fno-exceptions`). It is mainly used by `VerifyDirectCallAbi`, hooks, and user code that wants clear failure details with zero heap allocations. → Full guide: [`Result<T, E>`](features/core/Result.md)

```cpp
Sx::Result<float> ReadSpeed(Sx::Object player) {
    if (!player) return Sx::Result<float>::Failure(Sx::ErrorCode::NullHandle, "player is null");
    return Sx::Result<float>::Success(player.GetField<float>("speed"));
}
float speed = ReadSpeed(player).ValueOr(1.0f); // Or check res.Ok() / res.Err().What()
```

- **Must know:** `Result::operator bool()` is `true` on **success**, while `Error::operator bool()` is `true` when an **error is present** (use `.Ok()` on `Error` to check for `ErrorCode::Ok`). Supports `.Map()` and `.AndThen()`.

### 3.12 Debug Checks & ABI Verification (`Core/DebugChecks.hpp`)

`DebugChecks.hpp` catches common crash bugs early — unattached threads, wrong-thread Unity calls, null handles, and mismatched direct-call signatures. It is mainly used in Debug builds and when binding methods to make sure your C++ signature matches IL2CPP. → Full guide: [DebugChecks](features/core/DebugChecks.md)

```cpp
SX_CHECK_THREAD_ATTACHED();          // Logs once if thread is not attached
SX_CHECK_MAIN_THREAD();              // Logs once if called off Unity's main thread
SX_CHECK_NON_NULL(player, "player"); // Logs once if handle/pointer is null

auto abi = Sx::Debug::VerifyDirectCallAbi<void(float)>(healMethod, Sx::Debug::CallMode::Instance);
if (!abi.Ok()) SX_LOG_ERROR("ABI", "%s", abi.Err().What());
```

- **Must know:** `SX_CHECK_*` macros compile out when `SX_DEBUG_CHECKS == 0`. `VerifyDirectCallAbi` (`CallMode::Direct`, `Instance`, `Static`) works in both Debug and Release builds.

### 3.13 Binding Cache & Hotfix Profiles (`Core/Profile.hpp`)

`Profile.hpp` is an opt-in module (`SX_ENABLE_PROFILES 1`) that saves resolved `Sx::BindingSet` lookups to JSON for fast startups and loads metadata-checked JSON hotfixes after a game update. When disabled (`0`), all functions compile to safe no-op stubs. → Full guide: [Profile](features/core/Profile.md)

```cpp
#if SX_ENABLE_PROFILES
auto key = Sx::Profile::MakeKey(Sx::Platform::Env::ModuleBuildId(Sx::Module()));
auto res = Sx::Profile::LoadCache(bindings, cachePath, key); // Stale if game updated
if (!res) {
    if (bindings.ResolveAll().AllOk()) (void)Sx::Profile::SaveCache(bindings, cachePath, key);
}
(void)Sx::Profile::LoadOverrides(bindings, hotfixJsonPath); // Rejects mismatched ABI entries
#endif
```

### 3.14 GC Handles & Bindings (Brief Overview)

- **`Core/GcHandle.hpp`** — `Sx::GcRoot<T>`, `Sx::GcPinned<T>`, `Sx::GcWeakRef<T>`, and `Sx::GcWriteField` keep managed objects alive across frames and satisfy IL2CPP's incremental GC write barrier. → Full guide: [GcHandle](features/core/GcHandle.md) · Overview: [ManagedTypesAndGC.md](ManagedTypesAndGC.md).
- **`Core/Bindings.hpp`** — `Sx::BoundClass`, `Sx::BoundField<T>`, `Sx::BoundMethod<Sig>`, `Sx::ResolveChain`, and `Sx::BindingSet` cache class/field/method lookups atomically with fallback chains and patch-day reports. → Full guide: [Bindings](features/core/Bindings.md) · Overview: [ResolverAndPatterns.md](ResolverAndPatterns.md).

---

## 4. Next Steps

| Goal | Guide |
|---|---|
| Build & inject on Windows, Linux, Android, or iOS | [Platforms.md](Platforms.md) · [Windows](setup/Windows.md) · [Linux](setup/Linux.md) · [Android](setup/Android.md) · [iOS](setup/iOS.md) |
| Find classes, read fields, call methods, survive obfuscation | [ResolverAndPatterns.md](ResolverAndPatterns.md) |
| Use C# strings, lists, dicts, delegates, math & GC roots | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| Work with Unity `GameObject`, `Transform`, `Camera`, `Lifecycle` | [UnityHelpers.md](UnityHelpers.md) |
| Hook IL2CPP methods, ICalls, VTables, or patch bytes | [Hooking.md](Hooking.md) |
| Dump metadata, scan binaries, or inspect live objects | [Dumpers.md](Dumpers.md) · [BinaryAnalysis.md](BinaryAnalysis.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) |
