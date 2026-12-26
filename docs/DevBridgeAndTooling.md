# Live Inspector, DevBridge & Diagnostics

These 6 headers let you inspect live C# objects, scan the GC heap, explore a running game from your browser or terminal, record crash reports, profile Unity calls in Perfetto, and find which code modifies an obfuscated field.

Include `#include "./SxIL2CPP_v2/inspector.h"` for the Inspector alone, `#include "./SxIL2CPP_v2/diagnostics.h"` for `CrashGuard`/`Tracer`/`Watch`, `#include "./SxIL2CPP_v2/devbridge.h"` for `DevBridge`, or `#include "./SxIL2CPP_v2/include.h"` for all 6 tools.

> **See also:** [All 80 Features Index](APIReference.md) · [Dumpers.md](Dumpers.md) · [UnityHelpers.md](UnityHelpers.md) · [BinaryAnalysis.md](BinaryAnalysis.md) · [ResolverAndPatterns.md](ResolverAndPatterns.md) *(for `SX_ENABLE_PROFILES` binding caches & hotfix overrides)*

## Feature Guides

Each inspection and diagnostics tool below has its own short guide with quick examples. For the full catalog, see the [All 80 Features Index](APIReference.md).

| Feature Guide | Header | Macro (`config.h`) | Default | What it is used for |
| --- | --- | --- | :---: | --- |
| [ObjectInspector](features/tooling/ObjectInspector.md) | `Inspector/ObjectInspector.hpp` | *(always on)* | `1` | Print all fields of a live object or static class |
| [ObjectScanner](features/tooling/ObjectScanner.md) | `Inspector/ObjectScanner.hpp` | *(always on)* | `1` | Find live C# instances on BoehmGC's heap |
| [DevBridge](features/tooling/DevBridge.md) | `DevBridge/DevBridge.hpp` | `SX_ENABLE_DEVBRIDGE` | `0` | Built-in HTTP/WebSocket live explorer & JSON-RPC server |
| [CrashGuard](features/tooling/CrashGuard.md) | `Diagnostics/CrashGuard.hpp` | `SX_ENABLE_CRASHGUARD` | `0` | Write `sx_last_crash.txt` with RVA, stack, hooks & logs on crash |
| [Tracer](features/tooling/Tracer.md) | `Diagnostics/Tracer.hpp` | `SX_ENABLE_TRACER` | `0` | Zero-HW-slot method profiler exporting Perfetto JSON |
| [Watch](features/tooling/Watch.md) | `Diagnostics/Watch.hpp` | `SX_ENABLE_WATCH` | `0` | Field diffing (`FieldWatcher`) & exact-writer traps (`WatchManager`) |

**Must know:** When an opt-in macro is `0`, its functions compile to zero-cost no-op stubs. All active services auto-stop during `Sx::Shutdown()`.

---

## 1. Live Object Inspector (`Inspector/ObjectInspector.hpp`)

`ObjectInspector` formats all fields of a live C# object or a class's static fields into readable text with offsets and addresses. Use it to inspect unfamiliar or obfuscated game objects right in your logs. → Full guide: [ObjectInspector](features/tooling/ObjectInspector.md)

| API | What it does |
| --- | --- |
| `Sx::Inspector::DumpObject(obj, opts)` | Dumps instance fields, nested structs, arrays, enums, and UTF-16 strings |
| `Sx::Inspector::DumpStaticFields(klass, opts)` | Dumps static fields without running static constructors (`.cctor`) |
| `InspectOptions` | `maxDepth = 3`, `maxArrayElements = 16`, `maxStringLength = 256`, `includeInherited = true`, `includeStatic = false`, `includeAddresses = true`, `includeFieldOffsets = true` |

**Must know:** Performs zero managed allocations, guards live memory reads with `SafeMem` for safe ImGui/render-thread inspection, handles object & parent-chain cycles safely, skips RVA/out-of-bounds static slots (`<rva>` / `<out-of-bounds>`), and never triggers `.cctor`.

```cpp
#include "./SxIL2CPP_v2/inspector.h"

void PrintPlayer(Sx::Object player) {
    Sx::Inspector::InspectOptions opts{};
    opts.maxDepth = 2;
    opts.includeFieldOffsets = true;
    SX_LOG_INFO("Inspect", "\n%s", Sx::Inspector::DumpObject(player.Raw(), opts).c_str());
    SX_LOG_INFO("Statics", "\n%s", Sx::Inspector::DumpStaticFields(player.GetClass().Raw()).c_str());
}
```

---

## 2. GC Heap Object Scanner (`Inspector/ObjectScanner.hpp`)

`FindHeapObjects` scans IL2CPP's BoehmGC heap (`hblk` chunk pairs) for live instances of a class or interface, and `FindGCHandleObjects` scans live strong/pinned GCHandles with zero world-stop. Use them to locate pure C# singletons and managers (like `Inventory` or `NetworkClient`) that do not inherit `UnityEngine.Object` and cannot be found with `GameObject::FindObjectsByType`. → Full guide: [ObjectScanner](features/tooling/ObjectScanner.md)

| API | What it does |
| --- | --- |
| `Sx::Inspector::FindHeapObjects(klass, includeSubclasses = true, maxResults = 4096)` | Walks BoehmGC `hblk` chunks safely (with `il2cpp_gchandle_foreach_get_target` fallback) and returns `std::vector<Sx::GcRoot<Il2CppObject>>` |
| `Sx::Inspector::FindGCHandleObjects(klass, includeSubclasses = true, maxResults = 4096)` | Scans strong/pinned GCHandles with zero world-stop — great for ImGui menus |

**Must know:** Release the returned `GcRoot` vector promptly so you don't keep objects pinned across scene unloads. `FindHeapObjects` automatically falls back to `il2cpp_gchandle_foreach_get_target` if `il2cpp_gc_foreach_heap` is missing; for `UnityEngine.Object`, also check `m_CachedPtr != nullptr` due to BoehmGC lazy sweeping.

```cpp
#include "./SxIL2CPP_v2/inspector.h"

void FindInventoryManagers() {
    Sx::Class invCls = Sx::Image::AssemblyCSharp().Class("Game.InventoryManager");
    if (!invCls) return;

    auto roots = Sx::Inspector::FindHeapObjects(invCls.Raw(), /*includeSubclasses=*/true, 64);
    for (const auto& root : roots) {
        SX_LOG_INFO("Heap", "Found %p", root.Get());
    }
}
```

---

## 3. Remote Live Explorer (`DevBridge/DevBridge.hpp`)

> [!WARNING]
> Development tool only — never ship `SX_ENABLE_DEVBRIDGE=1` in Release builds (the header emits a compile-time warning when `NDEBUG` is defined).

`Sx::DevBridge` runs a built-in HTTP/1.1 + WebSocket server (default `127.0.0.1:9229`) with a built-in web UI (**SxExplorer**), JSON-RPC 2.0 API, and live streaming dump endpoint. Use it to browse classes, inspect or edit live objects, read logs, and pull `dump.json` from Android or iOS over USB. → Full guide: [DevBridge](features/tooling/DevBridge.md)

| API (`Sx::DevBridge`) | What it does |
| --- | --- |
| `Start(opts)` / `Stop()` / `IsRunning()` | Starts/stops the server (`Options`: `bindAddress = "127.0.0.1"`, `port = 9229`, `authToken`, `maxClients = 16`, `maxHandles = 2048`, `dispatchTimeoutMs = 3000`, `allowWrites = true`) |
| `BoundPort()` / `AuthToken()` / `EndpointUrl()` / `GetStatus()` | Reads bound port, active/generated token, URL, and client/request counts |
| `RegisterObject(obj)` | Registers a live object as a GC-safe opaque ID (`"h_1"`, `"h_2"`, ...) |
| `BroadcastEvent(name, jsonPayload)` | Pushes a live `event.<name>` WebSocket notification to all connected clients |

**Routes & JSON-RPC methods:**

- **HTTP / WS:** `GET /` (SxExplorer web UI), `POST /rpc` (JSON-RPC 2.0), `GET /dump?mode=json|advanced|normal` (64 KiB streaming dump), `GET /ws` (WebSocket RPC + live logs/events).
- **13 RPC methods:** `ping`, `info`, `logs.recent`, `hooks.list`, `hooks.telemetry`, `images.list`, `classes.search`, `class.inspect`, `query.run`, `scenes.list`, `handles.list`, `object.inspect`, `object.setField`.

**Must know:**

- Start `Sx::Unity::Lifecycle::Start()` too so `scenes.list`, `object.inspect`, and `object.setField` can execute on Unity's main thread.
- Loopback binding (`127.0.0.1`, `::1` / `[::1]`, or `localhost` on port `9229`) strictly validates `Host` and `Origin` headers against DNS rebinding (`127.evil.com`, `[::1].evil.com`) and cross-origin browser CSRF (`403`); binding to `"0.0.0.0"` or `"::"` requires auth (if `authToken` is empty, a random 32-char hex token is generated and logged). Clients never send raw pointers — only opaque `"h_*"` handle IDs.

```cpp
#if SX_ENABLE_DEVBRIDGE
void StartDevServer(Sx::Object player) {
    Sx::Unity::Lifecycle::Start(); // Pumps main-thread RPCs
    Sx::DevBridge::Options opts{};
    opts.bindAddress = "127.0.0.1";
    opts.port        = 9229;
    opts.authToken   = "local-dev-token";
    if (Sx::DevBridge::Start(opts)) {
        std::string handleId = Sx::DevBridge::RegisterObject(player.Raw());
        Sx::DevBridge::BroadcastEvent("playerReady", "{\"handle\":\"" + handleId + "\"}");
    }
}
#endif
```

**USB forwarding & CLI connect (Android & iOS):**

```bash
adb forward tcp:9229 tcp:9229                                            # Android (non-root USB)
iproxy 9229 9229                                                         # iOS (sideloaded USB)
python tools/sx_cli.py connect 127.0.0.1:9229 --token local-dev-token    # Interactive REPL (or open http://127.0.0.1:9229)
```

---

## 4. Crash Forensics (`Diagnostics/CrashGuard.hpp`)

`Sx::CrashGuard` installs last-chance crash handlers on Windows, Linux, Android, and iOS that write `sx_last_crash.txt` using pre-allocated buffers (zero `malloc` during a crash). Use it to capture the faulting module + RVA, native stack trace, active hooks, and last 64 `Sx::Log` lines whenever a crash happens. → Full guide: [CrashGuard](features/tooling/CrashGuard.md)

| API (`Sx::CrashGuard`) | What it does |
| --- | --- |
| `Install(opts)` / `Uninstall()` / `IsInstalled()` | Installs/removes handlers (`outputDir` defaults to `Paths::WritableDir()`, `captureManagedStack = false`, `chainPreviousHandler = true`) |
| `LastCrashPath()` | Returns full path to `sx_last_crash.txt` |
| `FormatDiagnosticsSnapshot(faultAddr, code)` | Builds the same full report on demand for non-fatal bug reports |

**Must know:** Leaves `chainPreviousHandler = true` by default so `SafeMem` and IL2CPP `NullReferenceException` handlers keep working normally. Re-call `Install()` after `Sx::Init()` if you installed before IL2CPP loaded.

```cpp
#if SX_ENABLE_CRASHGUARD
void EnableCrashReports() {
    Sx::CrashGuard::Install({
        .outputDir            = Sx::Platform::Paths::WritableDir(),
        .captureManagedStack  = false,
        .chainPreviousHandler = true,
    });
    SX_LOG_INFO("Crash", "Crash report path: %s", Sx::CrashGuard::LastCrashPath().c_str());
}
#endif
```

---

## 5. Call Tracer & Perfetto Profiler (`Diagnostics/Tracer.hpp`)

`Sx::Tracer` times managed calls by swapping `MethodInfo::invoker_method` — spending **0 hardware hook slots** and **0 `.text` patches** — and exports Chrome/Perfetto JSON timelines. Use it to see which Unity messages or managed methods run most often or cause frame spikes. → Full guide: [Tracer](features/tooling/Tracer.md)

| API (`Sx::Tracer`) | What it does |
| --- | --- |
| `TraceMethod(m)` / `UntraceMethod(m)` / `TraceClass(cls, filter)` | Starts/stops tracing one method or all matching methods on a class |
| `StopAll()` / `Clear()` / `SetMaxEvents(n)` | Stops tracing (keeping data for export) / wipes buffers / sets ring cap (`65536` default) |
| `GetEvents()` / `GetStats()` / `GetTopMethods(limit)` | Reads raw `TraceEvent`s or per-method stats sorted by total time |
| `FormatPerfettoJson()` / `ExportPerfettoJson(path)` | Exports JSON ready to load in `https://ui.perfetto.dev` |

**Must know:** Because it hooks `invoker_method`, it traces Unity messages (`Update`, `Start`, `LateUpdate`), delegates, reflection, and `RuntimeInvoke` — not direct AOT C#-to-C# calls (use `SmartRouter` for those).

```cpp
#if SX_ENABLE_TRACER
void ProfileClassToPerfetto(Sx::Class cls) {
    Sx::Tracer::TraceClass(cls, { .includeStatic = false, .maxEvents = 32768u });
    // ... let the game run for a few seconds ...
    Sx::Tracer::StopAll(); // Restores invokers while keeping recorded events
    Sx::Tracer::ExportPerfettoJson(Sx::Platform::Paths::Join(Sx::Platform::Paths::WritableDir(), "trace.json"));
}
#endif
```

---

## 6. Field Diffing & Write Watchpoints (`Diagnostics/Watch.hpp`)

`Sx::Watch` has two tiers: **Tier 1 (`FieldWatcher` & `WatchManager::WatchField`)** snapshots and diffs all fields on an object to pinpoint obfuscated fields, and **Tier 2 (`WatchManager::InstallDataWatch`)** sets a write watchpoint to catch the exact instruction address that modified a field. → Full guide: [Watch](features/tooling/Watch.md)

| API (`Sx::Watch`) | What it does |
| --- | --- |
| `FieldWatcher(obj, includeInherited)` (`Capture(tag)`, `Diff(tag)`, `Reset`, `IsAlive`) | Weak-ref snapshot & diff returning `std::vector<FieldDiff>` (includes ready-to-copy `suggestedQuery`) |
| `WatchManager::WatchField(obj, field, cb, ud)` / `UnwatchField(id)` / `PollAll()` | Tier 1 continuous single-field polling watch (pump `PollAll()` inside `Lifecycle::OnFrame`) |
| `WatchManager::InstallDataWatch(addr, size, cb, ud)` / `RemoveDataWatch(id)` | Tier 2 write trap delivering `WriteHit` (`watchAddr`, `faultingPc`, `framePointer`, `threadId`) |
| `WatchManager::ClearAll()` / `ActiveFieldWatchCount()` / `ActiveDataWatchCount()` | Clears all watches (auto-called on `Sx::Shutdown()`) and queries counts |

**Must know:**

- **Tier 1** works everywhere with zero root/jailbreak, uses weak GC handles, and never allocates managed memory.
- **Tier 2** uses `DR0–DR3` (4 slots) on Windows, non-root page traps on Linux/Android, and `arm_debug_state64_t` hardware watchpoints on iOS. Pass `hit.faultingPc` to `Sx::Binary::FunctionIndex::FindMethodContaining()` ([BinaryAnalysis.md](BinaryAnalysis.md)) to resolve the writing C# method.

```cpp
#if SX_ENABLE_WATCH
void DiffAndWatchPlayer(Sx::Object player, Sx::Field hpField) {
    // Tier 1: find which obfuscated field changed after taking damage
    Sx::Watch::FieldWatcher watcher(player);
    watcher.Capture("before_hit");
    // ... after taking damage in-game:
    for (const Sx::Watch::FieldDiff& d : watcher.Diff("before_hit")) {
        SX_LOG_INFO("Diff", "+0x%zx: %s -> %s (%s)", d.offset, d.before.c_str(), d.after.c_str(), d.suggestedQuery.c_str());
    }

    // Tier 2: catch exact writer PC when health is written
    (void)Sx::Watch::WatchManager::InstallDataWatch(hpField.Ptr<float>(player), sizeof(float),
        [](const Sx::Watch::WriteHit& hit, void*) {
            SX_LOG_INFO("Watch", "Written from RVA=0x%llx (tid=%u)",
                        (unsigned long long)(hit.faultingPc - Sx::ModuleBase()), hit.threadId);
        });
}
#endif
```
