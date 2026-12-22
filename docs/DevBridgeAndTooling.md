# Inspector, DevBridge, Profiles, CrashGuard, Tracer & Watch Reference

Complete reference for live heap inspection (`Inspector/ObjectInspector.hpp`, `Inspector/ObjectScanner.hpp`, umbrella `./SxIL2CPP_v2/inspector.h`) and all **opt-in development, remote-debugging, caching, and diagnostics subsystems** (`DevBridge/DevBridge.hpp`, `Core/Profile.hpp`, `Diagnostics/CrashGuard.hpp`, `Diagnostics/Tracer.hpp`, `Diagnostics/Watch.hpp`, included via `./SxIL2CPP_v2/include.h`).

> **See also:** [APIReference.md](APIReference.md) · [GettingStarted.md](GettingStarted.md) · [Dumpers.md](Dumpers.md) · [BinaryAnalysis.md](BinaryAnalysis.md) · [UnityHelpers.md](UnityHelpers.md) · [Hooking.md](Hooking.md) · [Platforms.md](Platforms.md) · [Obsidian Vault — Dumpers & Tooling MOC](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/_Dumpers%20&%20Tooling%20MOC.md)

---

## Table of Contents

1. [Umbrellas, Opt-In Toggles & Shutdown Integration](#1-umbrellas-opt-in-toggles--shutdown-integration)
2. [Live Tooling Cross-Reference Matrix](#2-live-tooling-cross-reference-matrix)
3. [Live Object Inspector (`Inspector/ObjectInspector.hpp`)](#3-live-object-inspector-inspectorobjectinspectorhpp)
4. [GC Heap Object Scanner (`Inspector/ObjectScanner.hpp`)](#4-gc-heap-object-scanner-inspectorobjectscannerhpp)
5. [Remote HTTP/WebSocket Explorer (`DevBridge/DevBridge.hpp`)](#5-remote-httpwebsocket-explorer-devbridgedevbridgehpp)
6. [Binding Cache & Hotfix Overrides (`Core/Profile.hpp`)](#6-binding-cache--hotfix-overrides-coreprofilehpp)
7. [Last-Chance Crash Forensics (`Diagnostics/CrashGuard.hpp`)](#7-last-chance-crash-forensics-diagnosticscrashguardhpp)
8. [Zero-HW-Slot Call Tracer & Perfetto Profiler (`Diagnostics/Tracer.hpp`)](#8-zero-hw-slot-call-tracer--perfetto-profiler-diagnosticstracerhpp)
9. [Field Diff Watcher & 4-Platform Write Traps (`Diagnostics/Watch.hpp`)](#9-field-diff-watcher--4-platform-write-traps-diagnosticswatchhpp)
10. [Real-World Mobile Live Debugging Workflows](#10-real-world-mobile-live-debugging-workflows)

---

## 1. Umbrellas, Opt-In Toggles & Shutdown Integration

`Sx::Inspector` (`inspector.h` / `SxIL2CPP::Inspector`) is always enabled. All heavy remote-inspection, caching, and diagnostic subsystems default to **`0` (`OFF`)** in `config.h` — when disabled, every header compiles to zero-overhead inline no-op stubs with zero extra dependencies or socket/OS header leakage.

| Subsystem | Toggle (`config.h` / CMake) | Header & Umbrella | `CacheRegistry` Cleanup on `Sx::Shutdown()` | Vault Deep-Dive |
| --- | --- | --- | --- | --- |
| `Sx::Inspector` | Always On (`SxIL2CPP::Inspector`) | `Inspector/ObjectInspector.hpp`, `Inspector/ObjectScanner.hpp` (`inspector.h` / `include.h`) | Stateless | [ObjectInspector](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md) · [ObjectScanner](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectScanner.md) |
| `Sx::DevBridge` | `SX_ENABLE_DEVBRIDGE` (`0`) | `DevBridge/DevBridge.hpp` (`include.h`) | Yes (`DevBridge::Stop()`) | [DevBridge](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) |
| `Sx::Profile` | `SX_ENABLE_PROFILES` (`0`) | `Core/Profile.hpp` (`core.h` / `include.h`) | Stateless (populates `BindingSet`) | [Profile](../obsidian_vault/02%20-%20Platform%20&%20Core/Profile.md) |
| `Sx::CrashGuard` | `SX_ENABLE_CRASHGUARD` (`0`) | `Diagnostics/CrashGuard.hpp` (`include.h`) | Yes (`CrashGuard::Uninstall()`) | [CrashGuard](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) |
| `Sx::Tracer` | `SX_ENABLE_TRACER` (`0`) | `Diagnostics/Tracer.hpp` (`include.h`) | Yes (`Tracer::StopAll()`) | [Tracer & Perfetto](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) |
| `Sx::Watch` | `SX_ENABLE_WATCH` (`0`) | `Diagnostics/Watch.hpp` (`include.h`) | Yes (`WatchManager::ClearAll()`) | [Watch & FieldWatcher](../obsidian_vault/07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) |

---

## 2. Live Tooling Cross-Reference Matrix

| Subsystem | Primary Collaborators | How They Work Together | Related Guides & Recipes |
| --- | --- | --- | --- |
| `ObjectInspector` (`DumpObject`, `DumpStaticFields`) | `DevBridge` (`object.inspect`), `RuntimeLayout`, `Sx::Exports` | Zero-alloc, cycle/DAG-safe object & zero-`.cctor` static field rendering powering both logs and `DevBridge` | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `ObjectScanner` (`FindHeapObjects`) | `Sx::GcRoot<Il2CppObject>`, `DevBridge::RegisterObject`, `FieldWatcher` | Locates pure non-`UnityEngine.Object` C# singletons & interface implementations on BoehmGC's heap | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) · [UnityHelpers.md](UnityHelpers.md) |
| `DevBridge` (HTTP/WS + 13 JSON-RPC + SPA) | `tools/sx_cli.py connect`, `Sx::Dumper::StreamJsonToCallback`, `Unity::Lifecycle`, `Sx::Dispatcher`, `Sx::ClassQuery`, `Sx::Mirror`, `Sx::Hook::GetTelemetry` | Remote browser/CLI live explorer over `adb forward` / `iproxy` with opaque GC-safe handles and streaming dumps | [Dumpers.md](Dumpers.md) · [Mobile Debugging Recipe](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md) |
| `Sx::Profile` (`SaveCache`, `LoadCache`, `LoadOverrides`, `ApplyOverridesJson`) | `Sx::BindingSet`, `Platform::Env::ModuleBuildId`, `Unity::Application::Version`, `Platform::Paths::CacheDir` | Skips cold-start query scans on unchanged builds and applies ABI-validated JSON hotfix overrides | [ResolverAndPatterns.md](ResolverAndPatterns.md) · [Bindings & BindingSet](../obsidian_vault/02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) |
| `Sx::CrashGuard` | `Platform::Env`, `Platform::Paths`, `Sx::Log`, `Sx::Hook::ListHooks` & `GetTelemetry`, `Binary::FunctionIndex` | Writes async-safe `sx_last_crash.txt` with faulting module + RVA, native backtrace, hooks & recent logs | [BinaryAnalysis.md](BinaryAnalysis.md) · [Hooking.md](Hooking.md) |
| `Sx::Tracer` | `MethodInfo::invoker_method`, `SafeMem`, `Platform::Paths`, Perfetto UI | Traces hundreds of managed methods with **0 Titanox HW slots** and exports Chrome/Perfetto JSON timelines | [Hooking.md](Hooking.md) · [Non-JB iOS Recipe](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md) |
| `Sx::Watch` (`FieldWatcher` + `WatchManager`) | `GcWeakRef`, `SafeMem`, `Unity::Lifecycle::OnFrame`, `Sx::FieldQuery`, `Binary::FunctionIndex::FindMethodContaining` | Tier 1 diffs obfuscated fields with ready-to-copy `FieldQuery`; Tier 2 pinpoints exact writer `faultingPc` → `Sx::Method` | [BinaryAnalysis.md](BinaryAnalysis.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) |

---

## 3. Live Object Inspector (`Inspector/ObjectInspector.hpp`)

Cycle-safe, zero-allocation live object and static-field formatter. Uses IL2CPP exports directly with **zero managed allocations**, **zero `.cctor` side effects**, full **4-byte UTF-8 surrogate pair decoding** of UTF-16 `System.String`, and distinguishes true circular back-edges (`<cycle>`) from shared DAG references (`<ref 0x...>`).

### `struct Sx::Inspector::InspectOptions`

| Field | Type | Default | Description |
| --- | --- | --- | --- |
| `maxDepth` | `int` | `3` | Maximum recursion depth into nested objects, inline structs, and arrays before truncating with `{ ... }`. |
| `maxArrayElements` | `size_t` | `16` | Maximum elements printed per array (`... (N more elements)` for remainder). |
| `maxStringLength` | `size_t` | `256` | Maximum UTF-16 code units decoded per `System.String` before appending `...`. |
| `includeInherited` | `bool` | `true` | Walks derived → base inheritance chain (`il2cpp_class_get_parent`). |
| `includeStatic` | `bool` | `false` | When `true`, `DumpObject` also emits static fields on each walked class. |
| `includeAddresses` | `bool` | `true` | Prints `@ 0x...` addresses next to objects, arrays, and classes. |
| `includeFieldOffsets` | `bool` | `true` | Prints `(+0x...)` hexadecimal field offsets. |

### Functions (`namespace Sx::Inspector`)

| Function | Signature | Behavior |
| --- | --- | --- |
| `DumpObject` | `[[nodiscard]] std::string DumpObject(Il2CppObject* obj, const InspectOptions& options = {});` | Formats `obj` (handling top-level `System.String`, `SzArray`/`Array`, inline value types adjusted by `Layout().objectHeaderSize`, enums as `EnumName(val)`, skipping `[ThreadStatic]` and `const` slots safely). Returns `"null"` if `obj == nullptr`. |
| `DumpStaticFields` | `[[nodiscard]] std::string DumpStaticFields(Il2CppClass* klass, const InspectOptions& options = {});` | Reads static storage directly via `il2cpp_class_get_static_field_data(klass)` without invoking `il2cpp_runtime_class_init` (`.cctor`), printing `<uninitialized>`, `<const>`, or `<thread-static>` safely. |

---

## 4. GC Heap Object Scanner (`Inspector/ObjectScanner.hpp`)

Scans IL2CPP's live BoehmGC heap for **all live instances of a class or interface** — including pure C# classes (e.g., `Inventory`, `NetworkClient`, `MatchState`) that do not inherit `UnityEngine.Object` and cannot be located via `GameObject::FindObjectsByType`.

```cpp
namespace Sx::Inspector {
    [[nodiscard]] std::vector<GcRoot<Il2CppObject>> FindHeapObjects(
        Il2CppClass* klass,
        bool         includeSubclasses = true,
        size_t       maxResults        = 4096);
}
```

### GC-Heap Safety Guarantees

1. Pre-collects target + all matching subclasses / interface implementers (`il2cpp_class_is_subclass_of` / `il2cpp_class_is_assignable_from`) into an open-addressed `FlatPtrSet`.
2. Brackets `[il2cpp_gc_foreach_heap .. GcRoot creation]` with an RAII `ScopedGcDisable` guard (`il2cpp_gc_disable` / `il2cpp_gc_enable`) so matched objects cannot be swept before rooting.
3. Reads word-0 (`Il2CppObject::klass`) via `std::memcpy` and performs a **pointer-value hash lookup only — never dereferencing word-0** (100% safe on raw pointer-free `GC_malloc_atomic` byte buffers) with **zero managed or GCHandle allocations** inside the heap callback.
4. Returns strongly rooted RAII `std::vector<Sx::GcRoot<Il2CppObject>>` (release promptly after use so scene objects aren't pinned indefinitely; degrades cleanly to an empty vector if `il2cpp_gc_foreach_heap` is absent).

---

## 5. Remote HTTP/WebSocket Explorer (`DevBridge/DevBridge.hpp`)

> **WARNING — Development Only:** Enabling `SX_ENABLE_DEVBRIDGE=1` in a Release (`NDEBUG`) build emits a compile-time `#pragma message` warning (`SxIL2CPP WARNING: SX_ENABLE_DEVBRIDGE is enabled in a Release (NDEBUG) build! Do NOT ship DevBridge in production.`). Never ship `DevBridge` enabled in production builds.

`Sx::DevBridge` embeds a zero-dependency, single-thread non-blocking HTTP/1.1 (`WSAPoll` / POSIX `poll`) + RFC 6455 WebSocket server with a built-in ~14 KB **SxExplorer** single-page web UI (auto-linking `ws2_32.lib` on MSVC):

- **Loopback by default (`"127.0.0.1:9229"`):** Works cleanly over USB via `adb forward tcp:9229 tcp:9229` (Android) and `iproxy 9229 9229` (iOS).
- **Mandatory non-loopback authentication:** Binding to `"0.0.0.0"` or any non-loopback IP enforces constant-time `Authorization: Bearer <token>` / `?token=` authentication (auto-generating a 32-char CSPRNG hex token and logging it if `authToken` is empty).
- **Zero raw pointer exposure:** Remote clients **never** transmit raw addresses. Managed objects are tracked server-side in a bounded GC-safe weak `HandleTable` (`GcWeakRef<Il2CppObject>`, FIFO eviction up to `maxHandles <= 2048`) exposed solely as opaque IDs (`"h_1"`, `"h_2"`, ...).
- **Main-thread marshaling:** Scene & object RPCs automatically execute on Unity's main thread via `Sx::Dispatcher::RunSync` (pair with `Unity::Lifecycle::Start()`) up to `dispatchTimeoutMs`.

### C++ API (`namespace Sx::DevBridge`)

| Type / Function | Fields / Signature | Description |
| --- | --- | --- |
| `struct Options` | `bindAddress = "127.0.0.1"`, `port = 9229` (`0` = OS ephemeral), `authToken = {}`, `maxClients = 16` (clamped `[1, 128]`), `maxHandles = 2048` (clamped `[16, 2048]`), `dispatchTimeoutMs = 3000`, `allowWrites = true` | Server bind, auth, concurrency, handle-table, and write-protection settings. |
| `struct Status` | `running`, `bindAddress`, `boundPort`, `authRequired`, `activeClients`, `wsClients`, `activeHandles`, `requestsServed` | Thread-safe runtime metrics snapshot. |
| `Start` | `[[nodiscard]] bool Start(const Options& options = {});` | Starts background server thread, subscribes to `Sx::Log`, registers `Stop()` in `CacheRegistry`. |
| `Stop` | `void Stop() noexcept;` | Unregisters log sink, joins server thread, closes sockets, releases all weak handles. |
| `IsRunning` / `BoundPort` / `AuthToken` / `EndpointUrl` / `GetStatus` | Query active state, bound port, active/generated token, `"http://<host>:<port>"` URL, and `Status`. | Safe from any thread. |
| `RegisterObject` | `[[nodiscard]] std::string RegisterObject(Il2CppObject* obj);` | Registers `obj` in `HandleTable` (deduplicating live entries) and returns opaque ID (`"h_1"`, ...). |
| `BroadcastEvent` | `void BroadcastEvent(std::string_view eventName, std::string_view jsonPayload);` | Pushes JSON-RPC 2.0 WebSocket notification `{"jsonrpc":"2.0","method":"event.<eventName>","params":<jsonPayload>}` to all connected WS clients (bounded 256-event queue). |

### HTTP & WebSocket Routes

| Route | Method | Behavior |
| --- | --- | --- |
| `/` or `/index.html` | `GET` | Serves the embedded **SxExplorer** SPA (Overview & Hooks, Class & Query Explorer with live `Sx::Mirror` codegen, Live Logs, Dump Download). |
| `/rpc` | `POST` | JSON-RPC 2.0 endpoint supporting single requests, batch arrays, and notifications (`application/json`, up to 2 MiB body). |
| `/dump` | `GET` | Streams a live runtime dump (`?mode=json\|advanced\|normal`, default `advanced`, optional `&image=<substr>&module=<name>`) in 64 KiB chunks with zero lingering device files. |
| `/ws` | `GET` | RFC 6455 WebSocket upgrade accepting JSON-RPC 2.0 text frames and streaming `event.log` + custom `BroadcastEvent` notifications. |
| `*` | `OPTIONS` | CORS preflight (`204 No Content`). |

### Complete JSON-RPC 2.0 Method Reference (All 13 Methods)

| Method | Request `params` Schema | Response `result` Schema | Execution Thread |
| --- | --- | --- | --- |
| `ping` | `{}` | `{ "pong": true, "uptimeMs": <u64>, "timestampMs": <u64> }` | Server thread |
| `info` | `{}` | `{ "platform", "arch", "pointerSize", "initialized", "moduleBase", "layoutSummary", "mainThreadAttached", "features": {...}, "devBridge": {...} }` | Server thread |
| `logs.recent` | `{ "limit"?: <u32>, "minLevel"?: "trace"\|"debug"\|"info"\|"warn"\|"error" }` | `{ "entries": [{ "timestampMs", "level", "tag", "message" }] }` | Server thread |
| `hooks.list` | `{}` | `{ "backend", "hooks": [{ "name", "target", "detour", "original", "enabled" }] }` | Server thread |
| `hooks.telemetry` | `{}` | `{ "backend", "maxHooks", "activeHooks", "activeHwHooks", "maxHwHooks", "exceptionsHandled", "strayBreakpoints", "foreignBreakpoints", "handlerBusyMs" }` | Server thread |
| `images.list` | `{}` | `{ "images": [{ "name", "fileName", "classCount" }] }` | `ThreadGuard` |
| `classes.search` | `{ "query"\|"q"?, "image"?, "namespace"?, "pattern"?, "limit"?: 100 (max 500), "offset"?: 0 }` | `{ "total", "returned", "classes": [{ "image", "namespace", "name", "fullName", ... }] }` | `ThreadGuard` |
| `class.inspect` | `{ "fullName"\|"name", "image"?, "namespace"? }` | Full metadata (`interfaces`, `fields` w/ offsets & patterns, `methods` w/ RVAs/VAs/params/patterns, `properties`, `events`) + generated `mirrorCode` | `ThreadGuard` |
| `query.run` | `{ "image"?, "namespace"?, "name"?, "inherits"?, "implements"?, "fieldPattern"?, "fieldTypes"?, "fieldCount"?, "fieldCountMin"?, "fieldCountMax"?, "methodName"?, "methodPattern"?, "methodReturn"?, "isEnum"?, "isValueType"?, "isInterface"?, "isAbstract"?, "limit"?: 50 (max 200) }` | `{ "count", "matches": [...], "mirrorCode" }` | `ThreadGuard` |
| `scenes.list` | `{}` | Loaded Unity scenes (up to 64) + root `GameObject`s (up to 256/scene), each assigned an opaque `"h_*"` handle | Unity Main Thread (`RunSync`) |
| `handles.list` | `{}` | `{ "handles": [{ "handle", "class", "alive": true }] }` | Unity Main Thread (`RunSync`) |
| `object.inspect` | `{ "handle": "h_1", "maxDepth"?: 2 (1..6), "includeStatic"?: false, "includeInherited"?: true }` | `{ "handle", "class", "dumpText", "fields": [{ ..., "editable", "childHandle"? }] }` | Unity Main Thread (`RunSync`) |
| `object.setField` | `{ "handle": "h_1", "field": "<name>", "value": <primitive\|string\|"h_*">, "static"?: false }` | Type-checked mutation (with `GcWriteField` write barrier for references); fails with `-32003` if `allowWrites == false` | Unity Main Thread (`RunSync`) |

### JSON-RPC 2.0 Error Codes

| Code | Meaning |
| --- | --- |
| `-32700` | Parse error (invalid JSON) |
| `-32600` | Invalid Request (missing `method` or empty batch) |
| `-32601` | Method not found |
| `-32602` | Invalid params / type mismatch / missing class or field / read-only field |
| `-32603` | Internal unhandled exception |
| `-32001` | SxIL2CPP runtime not initialized (`!Sx::IsInitialized()`) |
| `-32002` | Invalid or expired opaque handle ID |
| `-32003` | Writes disabled (`Options::allowWrites == false`) |
| `-32004` | Unity main-thread dispatch timed out (`dispatchTimeoutMs`) |

---

## 6. Binding Cache & Hotfix Overrides (`Core/Profile.hpp`)

Controlled by `SX_ENABLE_PROFILES` (`0` by default). Eliminates cold-start structural query scans on unchanged builds and supports ABI-validated runtime hotfix overrides for a `Sx::BindingSet`.

| Symbol | Signature / Fields | Description |
| --- | --- | --- |
| `struct ProfileKey` | `std::string buildId`, `appVersion`, `platform`, `arch` | Build identity keying a cached profile. |
| `MakeKey` | `ProfileKey MakeKey(std::string_view buildId, std::string_view appVersion = {});` | Populates `platform` (`"Windows"`/`"Android"`/`"iOS"`/`"Linux"`) and `arch` (`"x64"`/`"arm64"`/`"arm32"`/`"x86"`) from compile-time macros. |
| `struct ProfileLoadIssue` | `std::string label`, `std::string reason` | Per-entry diagnostic for rejected/mismatched bindings. |
| `struct ProfileLoadResult` | `bool ok`, `bool stale`, `size_t totalEntries`, `applied`, `rejected`, `skipped`, `std::string error`, `std::vector<ProfileLoadIssue> issues`, `explicit operator bool()` (`ok && !stale`), `std::string Format() const` | Complete load/validation report. |
| `SaveCache` | `bool SaveCache(const BindingSet& set, std::string_view filePath, const ProfileKey& key);` | Serializes resolved `BindingSet` metadata into a compact JSON cache keyed by `key`. |
| `LoadCache` | `ProfileLoadResult LoadCache(BindingSet& set, std::string_view filePath, const ProfileKey& expectedKey);` | Verifies `buildId`, `platform`, `arch` (and `appVersion` when both non-empty). On mismatch, returns `stale = true, ok = false` without mutating `set`. |
| `LoadOverrides` / `ApplyOverridesJson` | `ProfileLoadResult LoadOverrides(BindingSet& set, std::string_view jsonPath);`<br>`ProfileLoadResult ApplyOverridesJson(BindingSet& set, std::string_view jsonText);` | Validates **every** overridden class/field/method against live IL2CPP metadata (`TypeEnum`, `sizeof`, static flag, param count, return/param ABI) before applying — malformed or ABI-mismatched JSON is rejected cleanly without crashing. |

---

## 7. Last-Chance Crash Forensics (`Diagnostics/CrashGuard.hpp`)

Controlled by `SX_ENABLE_CRASHGUARD` (`0` by default). Installs non-intrusive crash handlers that pre-allocate their output path, a **64 KiB** zero-`malloc` `ScratchWriter` buffer, cached `Platform::Env::Summary()` / `ModuleBase()` / `ModuleBuildId`, and a lock-free **64-entry seqlock `Sx::Log` ring mirror** at `Install()` time:

- **Windows:** Last-chance `AddVectoredExceptionHandler(0, ...)` (always returns `EXCEPTION_CONTINUE_SEARCH`, never disrupting `SafeMem` SEH blocks or IL2CPP `NullReferenceException`) + `SetUnhandledExceptionFilter` (chains previous UEF when `chainPreviousHandler == true`), writing via raw Win32 `CreateFileW`/`WriteFile`/`CloseHandle`.
- **Linux / Android / iOS:** Async-signal-safe `sigaction` (`SA_SIGINFO | SA_ONSTACK`) on `SIGSEGV`, `SIGBUS`, `SIGABRT`, `SIGILL`, `SIGFPE` using raw `open(O_CLOEXEC)`/`write`/`close`, clearing its re-entrancy latch *before* chaining so `SafeMem` `siglongjmp` or IL2CPP NRE handlers never leave it latched.
- **Report Contents (`sx_last_crash.txt`):** Environment summary + `ModuleBuildId`, exception/signal code, faulting VA + owning module + **RVA**, up to 32 native backtrace frames, optional managed stack, active `Sx::Hook::ListHooks()` & `GetTelemetry()`, and last 64 `Sx::Log` entries.

| Symbol | Signature / Fields | Description |
| --- | --- | --- |
| `struct CrashGuardOptions` | `std::string_view outputDir = {}` (defaults to `Paths::WritableDir()`), `bool captureManagedStack = false`, `bool chainPreviousHandler = true` | Configuration passed to `Install()`. |
| `Install` | `[[nodiscard]] bool Install(const CrashGuardOptions& opts = {});` | Pre-allocates buffers, installs OS handlers, registers `Uninstall()` in `CacheRegistry`. Re-calling after `Sx::Init()` refreshes cached `ModuleBase` / `ModuleBuildId`. |
| `Uninstall` | `void Uninstall();` | Removes handlers and log sink cleanly. |
| `IsInstalled` / `LastCrashPath` | `bool IsInstalled() noexcept;` / `std::string LastCrashPath();` | Status and resolved `.../sx_last_crash.txt` path. |
| `FormatDiagnosticsSnapshot` | `[[nodiscard]] std::string FormatDiagnosticsSnapshot(uintptr_t faultAddr = 0, uint32_t code = 0);` | On-demand full diagnostics bundle for non-fatal bug reports or `DevBridge`. |

---

## 8. Zero-HW-Slot Call Tracer & Perfetto Profiler (`Diagnostics/Tracer.hpp`)

Controlled by `SX_ENABLE_TRACER` (`0` by default). Traces managed invocations with **0 Titanox HW breakpoint slots, 0 `.text` patches, and 0 runtime JIT stubs** by atomically swapping `MethodInfo::invoker_method` with a single compile-time 5-parameter universal dispatcher compatible with Unity `<2021.2` (4-arg `void*` return), Unity `2021.2+`, and Unity `2022.2+/6` (5-arg `retBuf`).

> **Scope Note:** `MethodInfo::invoker_method` intercepts all invoker-dispatched calls (`il2cpp_runtime_invoke`, Unity `MonoBehaviour` messages like `Awake`/`Start`/`Update`/`FixedUpdate`/`LateUpdate`, delegates, reflection, and `Sx::Method::Invoke`). Direct AOT C#-to-C# calls go directly to `methodPointer`; use `Sx::Hook::SmartRouter` to intercept direct AOT call sites.

### Structs (`namespace Sx::Tracer`)

| Struct | Fields |
| --- | --- |
| `TraceFilter` | `std::string_view namePrefix = {}`, `std::string_view nameContains = {}`, `bool includeStatic = true`, `size_t maxEvents = 65536u` (`0` disables event ring while keeping stats). |
| `TraceEvent` | `const MethodInfo* method`, `uint64_t timestampNs`, `uint64_t durationNs`, `uint32_t threadId`, `uintptr_t callerVa` (via `_ReturnAddress()` / `__builtin_return_address(0)`). |
| `MethodProfileStat` | `const MethodInfo* method`, `uint64_t callCount`, `uint64_t totalNs`, `uint64_t maxNs` (lock-free atomic updates). |

### Functions (`namespace Sx::Tracer`)

| Function | Signature | Description |
| --- | --- | --- |
| `TraceMethod` | `bool TraceMethod(const Sx::Method&)` / `bool TraceMethod(const MethodInfo*)` | Atomically hooks `MethodInfo::invoker_method`. |
| `UntraceMethod` | `bool UntraceMethod(const Sx::Method&) noexcept` / `bool UntraceMethod(const MethodInfo*) noexcept` | Restores original invoker while keeping retired slot safe for in-flight calls and preserving recorded data. |
| `TraceClass` | `size_t TraceClass(const Sx::Class&, const TraceFilter& = {})`<br>`size_t TraceClass(Il2CppClass*, const TraceFilter& = {})` | Traces all matching non-abstract, non-generic-definition methods on a class; returns hooked count. |
| `StopAll` / `Clear` / `SetMaxEvents` | `void StopAll() noexcept;` / `void Clear() noexcept;` / `void SetMaxEvents(size_t) noexcept;` | `StopAll()` restores all invokers while preserving events/stats (auto-registered in `CacheRegistry`); `Clear()` wipes buffers. |
| `IsTracing` / `TracedMethodCount` | `bool IsTracing(const Sx::Method&\|const MethodInfo*) noexcept;` / `size_t TracedMethodCount() noexcept;` | Live tracing state queries. |
| `GetEvents` / `GetStats` / `GetTopMethods` | `std::vector<TraceEvent> GetEvents();`<br>`std::vector<MethodProfileStat> GetStats();`<br>`std::vector<MethodProfileStat> GetTopMethods(size_t limit = 32u);` | Snapshots recorded ring-buffer events or aggregated stats (top methods sorted by descending `totalNs`). |
| `FormatPerfettoJson` / `ExportPerfettoJson` | `std::string FormatPerfettoJson();`<br>`bool ExportPerfettoJson(std::string_view outputPath);` | Formats or writes Chrome Tracing / Perfetto JSON (`traceEvents` with `ph: "X"`, microsecond `ts`/`dur`, `pid`, `tid`, `name`, `args`) ready to load at `https://ui.perfetto.dev`. |

---

## 9. Field Diff Watcher & 4-Platform Write Traps (`Diagnostics/Watch.hpp`)

Controlled by `SX_ENABLE_WATCH` (`0` by default). Combines universal GC-safe field diffing (Tier 1) with 4-platform exact-writer attribution traps (Tier 2).

### Supporting Types (`namespace Sx::Watch`)

| Type | Members / Signature | Description |
| --- | --- | --- |
| `class FieldRef` | `FieldRef()`, `explicit FieldRef(FieldInfo*)`, implicit conversion from/to `Sx::Field`, `Raw()`, `Valid()`, `operator bool()`, `operator==`, `Name()`, `Offset()`, `Flags()`, `IsStatic()` | Zero-`<functional>` thin `FieldInfo*` handle. |
| `struct FieldDiff` | `FieldRef field`, `size_t offset`, `std::string before`, `std::string after`, `std::string suggestedQuery` | Tier 1 delta including a ready-to-copy `Sx::FieldQuery` snippet (e.g., `Sx::FieldQuery{}.Type("Single").Offset(0x28)`). |
| `struct WriteHit` | `uintptr_t watchAddr`, `uintptr_t faultingPc`, `uintptr_t framePointer`, `uint32_t threadId`, `uint64_t timestampNs` | Tier 2 exact-writer record; pass `faultingPc` to `Sx::Binary::FunctionIndex::FindMethodContaining()` to identify the writing C# method. |
| Callbacks | `using FieldChangeCallback = void (*)(const FieldDiff& diff, void* userData);`<br>`using WriteHitCallback = void (*)(const WriteHit& hit, void* userData);` | Non-capturing C function pointers with `void* userData`. |

### Tier 1 — `class FieldWatcher` (Move-Only) & Polling (`WatchManager`)

Holds `Sx::GcWeakRef<Il2CppObject>` (destroyed/collected objects never dangle) and reads all fields strictly via `SafeMem::ReadNoFault` with zero managed allocations and zero `.cctor` side effects.

| Method | Signature | Description |
| --- | --- | --- |
| `FieldWatcher` ctors & `Reset` | `FieldWatcher(const Sx::Object&\|Il2CppObject*, bool includeInherited = true)`<br>`void Reset(const Sx::Object&\|Il2CppObject*, bool includeInherited = true) noexcept` | Weakly binds watcher to target object (move-only; `Reset` clears saved tags). |
| `Capture` / `Diff` | `bool Capture(std::string_view tag = "default");`<br>`std::vector<FieldDiff> Diff(std::string_view tag = "default") const;` | Snapshots all readable instance fields under `tag`, then diffs live state against `tag`. |
| `IsAlive` / `HasTag` / `ClearSnapshots` / `TargetRaw` | Liveness, tag query, snapshot cleanup, and raw pointer lookup (`nullptr` if collected). | Safe even after GC collection. |
| `WatchManager::WatchField` / `UnwatchField` / `PollAll` | `uint64_t WatchField(obj, field, FieldChangeCallback cb, void* userData = nullptr);`<br>`bool UnwatchField(uint64_t watchId) noexcept;`<br>`size_t PollAll() noexcept;` | Registers continuous Tier 1 single-field polling watches; call `PollAll()` inside `Unity::Lifecycle::OnFrame`. |

### Tier 2 — Exact-Writer Attribution (`WatchManager::InstallDataWatch`)

```cpp
uint64_t id = Sx::Watch::WatchManager::InstallDataWatch(void* addr, size_t size, WriteHitCallback cb, void* userData = nullptr);
bool     ok = Sx::Watch::WatchManager::RemoveDataWatch(uint64_t watchId) noexcept;
void          Sx::Watch::WatchManager::ClearAll() noexcept; // auto-called on Sx::Shutdown()
size_t        Sx::Watch::WatchManager::ActiveFieldWatchCount() noexcept;
size_t        Sx::Watch::WatchManager::ActiveDataWatchCount() noexcept;
```

| Platform | Tier 2 Mechanism | Platform-Specific Safety Rule |
| --- | --- | --- |
| **Windows** (`x64`/`x86`) | CPU `DR0–DR3` hardware watchpoints + first-chance VEH (`STATUS_SINGLE_STEP`) | Up to 4 simultaneous watches; safe in-callback removal; preserves foreign debug registers. |
| **Linux / Android** (Non-Root) | One-shot `mprotect(PROT_READ)` page trap | Immediately restores `PROT_READ\|PROT_WRITE` on fault with a 1 ms hot-page rate throttle (never attempts privileged ARM64 user-mode `PSTATE.SS` or `ptrace`). |
| **iOS** (`arm64`/`arm64e`) | Mach `arm_debug_state64_t` (`__wvr`/`__wcr`) hardware watchpoints | Attributes strictly via `faultingPc` + `x29` (`framePointer`) — never invokes `FastStackWalk` or touches IL2CPP TLS from a foreign Mach thread. |

---

## 10. Real-World Mobile Live Debugging Workflows

### Complete Android / iOS USB Debugging Stack (`DevBridge` + `CrashGuard` + `FieldWatcher` + `Tracer`)

```cpp
#include "./SxIL2CPP_v2/include.h"

static Sx::Unity::Lifecycle::LifecycleToken g_watchPollTok;
static Sx::Watch::FieldWatcher              g_playerDiff;

void BootMobileLiveDebugStack() {
    const std::string outDir = Sx::Platform::Paths::WritableDir();

    // 1. Zero-HW-slot Unity lifecycle (auto-pumps Dispatcher::Tick() for DevBridge & WatchManager!)
    Sx::Unity::Lifecycle::Start();

#if SX_ENABLE_CRASHGUARD
    // 2. Arm async-safe crash reporter -> <WritableDir>/sx_last_crash.txt
    Sx::CrashGuard::Install({
        .outputDir            = outDir,
        .captureManagedStack  = false,
        .chainPreviousHandler = true,
    });
#endif

#if SX_ENABLE_DEVBRIDGE
    // 3. Start loopback HTTP/WS Live Explorer (forward over USB with adb forward / iproxy)
    Sx::DevBridge::Options db{};
    db.bindAddress       = "127.0.0.1";
    db.port              = 9229;
    db.authToken         = "local-dev-token";
    db.allowWrites       = true;
    db.dispatchTimeoutMs = 3000;
    if (Sx::DevBridge::Start(db)) {
        SX_LOG_INFO("Boot", "DevBridge listening at %s", Sx::DevBridge::EndpointUrl().c_str());
    }
#endif

#if SX_ENABLE_WATCH
    // 4. Pump Tier 1 field-polling watches every Unity frame
    g_watchPollTok = Sx::Unity::Lifecycle::OnFrame([](float /*dt*/) {
        (void)Sx::Watch::WatchManager::PollAll();
    });
#endif
}

void InspectAndTracePlayer(Sx::Object player, const Sx::Binary::FunctionIndex* fnIdx) {
    // One-shot cycle-safe dump
    SX_LOG_INFO("Inspect", "\n%s", Sx::Inspector::DumpObject(player.Raw(), { .maxDepth = 2 }).c_str());

#if SX_ENABLE_DEVBRIDGE
    // Register opaque handle ("h_1") & notify connected WebSocket clients
    std::string h = Sx::DevBridge::RegisterObject(player.Raw());
    Sx::DevBridge::BroadcastEvent("playerAttached", std::string("{\"handle\":\"") + h + "\"}");
#endif

#if SX_ENABLE_WATCH
    // Tier 1 diff: snapshot now, take damage, then call g_playerDiff.Diff("pre_hit")
    g_playerDiff.Reset(player, /*includeInherited=*/true);
    (void)g_playerDiff.Capture("pre_hit");

    // Tier 2 write attribution on a discovered float field:
    if (auto hpField = player.GetClass().Field("health")) {
        (void)Sx::Watch::WatchManager::InstallDataWatch(
            hpField.Ptr<float>(player), sizeof(float),
            [](const Sx::Watch::WriteHit& hit, void* ud) {
                const auto* idx = static_cast<const Sx::Binary::FunctionIndex*>(ud);
#if SX_ENABLE_BINARY_ANALYSIS
                if (idx) {
                    if (auto m = idx->FindMethodContaining(hit.faultingPc); m.Valid()) {
                        SX_LOG_INFO("Watch", "health written by %s::%s (PC=0x%llx)",
                                    m.DeclaringClass().FullName().c_str(),
                                    std::string(m.Name()).c_str(),
                                    static_cast<unsigned long long>(hit.faultingPc));
                        return;
                    }
                }
#endif
                SX_LOG_INFO("Watch", "health written from RVA=0x%llx (tid=%u)",
                            static_cast<unsigned long long>(hit.faultingPc - Sx::ModuleBase()),
                            hit.threadId);
            },
            const_cast<Sx::Binary::FunctionIndex*>(fnIdx));
    }
#endif

#if SX_ENABLE_TRACER
    // Zero-HW-slot class profiling -> export Perfetto JSON to WritableDir
    (void)Sx::Tracer::TraceClass(player.GetClass(), { .includeStatic = false, .maxEvents = 32768u });
#endif
}
```

### USB Forwarding & Live CLI Commands (Android & iOS)

```bash
# Android (non-root USB):
adb forward tcp:9229 tcp:9229

# iOS (sideloaded/non-JB USB via libimobiledevice):
iproxy 9229 9229

# Open http://127.0.0.1:9229 in a desktop browser, OR use the zero-pip CLI:
python tools/sx_cli.py connect 127.0.0.1:9229 --token local-dev-token
python tools/sx_cli.py connect 127.0.0.1:9229 --token local-dev-token --cmd object.inspect --params '{"handle":"h_1"}'
python tools/sx_cli.py connect 127.0.0.1:9229 --token local-dev-token --dump-out live_dump.json
```
