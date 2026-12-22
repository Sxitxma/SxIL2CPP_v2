---
title: Recipe — Mobile Live Debugging with DevBridge & Watch
tags:
  - recipe
  - devbridge
  - watch
  - field-watcher
  - tracer
  - perfetto
  - mobile-debugging
  - usb-forwarding
aliases:
  - Mobile Live Debugging with DevBridge & Watch
  - Recipe Live Debugging
layer: recipes
header: include.h
namespace: Sx::DevBridge, Sx::Watch, Sx::Tracer, Sx::Binary, Sx::CrashGuard
toggle: SX_ENABLE_DEVBRIDGE=1, SX_ENABLE_WATCH=1, SX_ENABLE_TRACER=1, SX_ENABLE_BINARY_ANALYSIS=1, SX_ENABLE_CRASHGUARD=1 (Debug builds ONLY!)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Recipe — Mobile Live Debugging with `DevBridge` & `Watch`

## Goal

Reverse-engineering a live Unity game on an Android phone or iPhone usually involves blind rebuild-redeploy-crash loops. This recipe turns your mobile device into an **interactive desktop-connected RE workstation over a single USB cable** using:

- [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) (`127.0.0.1:9229` over `adb forward` or `iproxy`) + embedded browser UI & [sx_cli.py connect](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md),
- [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) (Tier 1 `FieldWatcher` diffs to pinpoint obfuscated offsets + Tier 2 `InstallDataWatch` to trap the exact writer PC),
- [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md) (`FunctionIndex::FindMethodContaining` to resolve raw writer PCs straight to live `Sx::Method` names!),
- [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) (zero-HW-slot Perfetto timeline profiling), and
- [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) (`sx_last_crash.txt` forensics if anything faults).

> [!CAUTION]
> **Debug / Development Builds ONLY**
> Keep `SX_ENABLE_DEVBRIDGE=0` in Release (`NDEBUG`) builds! Enabling `DevBridge` in Release triggers a compile-time warning and exposes a live HTTP/RPC inspection server.

```mermaid
sequenceDiagram
    participant Host as Host PC (Browser / sx_cli.py)
    participant USB as USB Tunnel (adb forward / iproxy :9229)
    participant Bridge as Sx::DevBridge (127.0.0.1:9229)
    participant Unity as Unity Main Thread (Lifecycle + Watch + Binary)

    Host->>USB: GET / (SxExplorer SPA) or POST /rpc
    USB->>Bridge: Forward loopback TCP:9229
    Bridge->>Unity: Dispatcher::RunSync (scenes.list / object.inspect)
    Unity-->>Bridge: Opaque Handles ("h_1") + Field Values
    Bridge-->>Host: JSON-RPC 2.0 + WS event.log / event.watchHit
    Note over Unity: FieldWatcher::Diff -> offset 0x28<br/>InstallDataWatch -> faultingPc<br/>FunctionIndex -> Combat::ApplyDamage
```

---

## Step 1 — Enable Opt-In Dev Toggles (Debug Config Only)

Pass via CMake (or `#define` in a Debug-only `config.h` override):

```bash
cmake -S . -B build_debug \
  -DSX_ENABLE_DEVBRIDGE=ON \
  -DSX_ENABLE_WATCH=ON \
  -DSX_ENABLE_TRACER=ON \
  -DSX_ENABLE_BINARY_ANALYSIS=ON \
  -DSX_ENABLE_CRASHGUARD=ON
```

---

## Step 2 — Bootstrap the Live Debug Harness Inside the Game

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <cstdio>

namespace {
    Sx::Unity::Lifecycle::LifecycleToken g_debugFrameTok;
    Sx::Binary::ImageView                g_imgView;
    Sx::Binary::FunctionIndex            g_fnIndex;
    Sx::Watch::FieldWatcher              g_targetWatcher;
    uint64_t                             g_dataWatchId = 0;
}

void StartMobileDebugSuite() {
    // 1. Crash forensics first (pre-allocates 64 KiB scratch & async-safe log ring)
#if SX_ENABLE_CRASHGUARD
    Sx::CrashGuard::CrashGuardOptions cg{};
    cg.outputDir = Sx::Platform::Paths::WritableDir();
    (void)Sx::CrashGuard::Install(cg);
#endif

    // 2. Build FunctionIndex once so Watch Tier 2 PCs resolve to C# Sx::Method names in O(log N)
#if SX_ENABLE_BINARY_ANALYSIS
    g_imgView = Sx::Binary::ImageView::FromModule(Sx::Module());
    if (g_imgView) {
        g_fnIndex = Sx::Binary::FunctionIndex::Build(g_imgView, /*indexIl2CppMethods=*/true);
        SX_LOG_INFO("Debug", "FunctionIndex ready: %zu ranges, %zu IL2CPP methods",
                    g_fnIndex.Count(), g_fnIndex.MethodMappingCount());
    }
#endif

    // 3. Zero-HW-slot Unity Lifecycle: auto-pumps Dispatcher::Tick() for DevBridge main-thread RPCs
    //    AND polls Tier 1 Sx::Watch::WatchManager watches every frame!
    (void)Sx::Unity::Lifecycle::Start();
    g_debugFrameTok = Sx::Unity::Lifecycle::OnFrame([](float /*dt*/) {
#if SX_ENABLE_WATCH
        (void)Sx::Watch::WatchManager::PollAll();
#endif
    });

    // 4. Launch loopback DevBridge (forward over USB with adb forward / iproxy)
#if SX_ENABLE_DEVBRIDGE
    Sx::DevBridge::Options db{};
    db.bindAddress       = "127.0.0.1";
    db.port              = 9229;
    db.authToken         = "dev-usb-secret";
    db.allowWrites       = true;  // enables live field editing in SxExplorer!
    db.dispatchTimeoutMs = 3000;

    if (Sx::DevBridge::Start(db)) {
        SX_LOG_INFO("Debug", "DevBridge listening on %s", Sx::DevBridge::EndpointUrl().c_str());
    }
#endif
}
```

---

## Step 3 — Connect Over USB from Your Desktop

```bash
# Android (Root or Non-Root):
adb forward tcp:9229 tcp:9229

# iOS (Jailbroken or Non-Jailbroken, via libimobiledevice):
iproxy 9229 9229
```

Now open **`http://127.0.0.1:9229`** in Chrome/Edge/Firefox (enter `dev-usb-secret` in the top-right token box), **OR** drive everything from your terminal:

```bash
# 1. Interactive live REPL (search, inspect, query, scenes, hooks, telemetry, logs, dump)
python tools/sx_cli.py connect 127.0.0.1:9229 --token dev-usb-secret

# 2. Stream a complete dump.json directly to your host disk (zero mobile storage used!)
python tools/sx_cli.py connect 127.0.0.1:9229 --token dev-usb-secret \
    --dump-out dumps/mobile_live.json --dump-mode json

# 3. Single-shot live structural query with auto-generated Sx::Mirror code
python tools/sx_cli.py connect 127.0.0.1:9229 --token dev-usb-secret \
    --cmd query.run --params '{"inherits":"MonoBehaviour","fieldTypes":["Single","Int32"]}'
```

---

## Step 4 — Pinpoint an Obfuscated Field & Trap Its Exact Writer

Combine **Tier 1 `FieldWatcher`** (find the offset) → **Tier 2 `InstallDataWatch`** (trap the writing instruction) → **`FunctionIndex` + `DevBridge::BroadcastEvent`** (push the resolved writer C# method live to your desktop WebSocket console!):

```cpp
void CapturePlayerBeforeAction(Sx::Object playerObj) {
#if SX_ENABLE_DEVBRIDGE
    // Register in DevBridge HandleTable so you can also inspect/edit fields live in browser
    const std::string handle = Sx::DevBridge::RegisterObject(playerObj.Raw());
    SX_LOG_INFO("Debug", "Player registered in DevBridge as '%s'", handle.c_str());
#endif

#if SX_ENABLE_WATCH
    g_targetWatcher.Reset(playerObj, /*includeInherited=*/true);
    (void)g_targetWatcher.Capture("baseline");
#endif
}

void DiffAndTrapFirstChangedFloat() {
#if SX_ENABLE_WATCH
    const auto diffs = g_targetWatcher.Diff("baseline");
    for (const Sx::Watch::FieldDiff& d : diffs) {
        SX_LOG_INFO("Watch", "DIFF +0x%zx %s: %s -> %s | %s",
                    d.offset,
                    std::string(d.field.Name()).c_str(),
                    d.before.c_str(),
                    d.after.c_str(),
                    d.suggestedQuery.c_str());

        // Attach Tier 2 write trap on the first changed field to discover WHO writes it!
        if (g_dataWatchId == 0 && g_targetWatcher.TargetRaw() != nullptr) {
            auto* fieldAddr = reinterpret_cast<uint8_t*>(g_targetWatcher.TargetRaw()) + d.offset;
            g_dataWatchId = Sx::Watch::WatchManager::InstallDataWatch(
                fieldAddr,
                sizeof(uint32_t),
                [](const Sx::Watch::WriteHit& hit, void* /*ud*/) {
                    const uint64_t rva = static_cast<uint64_t>(hit.faultingPc - Sx::ModuleBase());
#if SX_ENABLE_BINARY_ANALYSIS
                    // Read-only O(log N) binary search — safe to look up PC against pre-built FunctionIndex
                    const Sx::Method m = g_fnIndex.FindMethodContaining(hit.faultingPc);
                    const std::string mName = m.Valid()
                        ? (m.DeclaringClass().FullName() + "::" + std::string(m.Name()))
                        : std::string("native");
#else
                    const std::string mName = "unknown";
#endif
                    SX_LOG_INFO("WatchHit", "Write @0x%llx from %s (RVA=0x%llx, tid=%u)",
                                static_cast<unsigned long long>(hit.watchAddr),
                                mName.c_str(),
                                static_cast<unsigned long long>(rva),
                                hit.threadId);
                });
        }
    }
#endif
}
```

---

## Step 5 — Profile Frame Spikes with Zero-HW-Slot `Tracer` → Perfetto UI

```cpp
void ProfileClassForPerfetto(Sx::Class targetCls) {
#if SX_ENABLE_TRACER
    Sx::Tracer::Clear();
    Sx::Tracer::TraceFilter filter{};
    filter.includeStatic = true;
    filter.maxEvents     = 65536u;
    (void)Sx::Tracer::TraceClass(targetCls, filter);
#endif
}

void StopAndSavePerfetto() {
#if SX_ENABLE_TRACER
    Sx::Tracer::StopAll();
    const std::string path = Sx::Platform::Paths::Join(
        Sx::Platform::Paths::WritableDir(), "mobile_trace.perfetto.json");
    if (Sx::Tracer::ExportPerfettoJson(path)) {
        SX_LOG_INFO("Tracer", "Saved Perfetto JSON -> %s (load at https://ui.perfetto.dev)", path.c_str());
    }
#endif
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Call `DevBridge::BroadcastEvent` Inside a Tier 2 Signal/Mach Trap Handler**
> On Linux/Android (`SIGSEGV` page trap) and iOS (Mach exception thread), `InstallDataWatch` callbacks run in an async-signal or foreign Mach thread context where taking mutexes or allocating `std::string` may deadlock. For strict production trap hygiene, store `WriteHit` into a small lock-free ring buffer inside the callback and resolve `g_fnIndex.FindMethodContaining()` + call `DevBridge::BroadcastEvent()` on the next `Lifecycle::OnFrame` tick!

> [!WARNING]
> **Never Bind `0.0.0.0` on Public Wi-Fi**
> Prefer `127.0.0.1` + USB forwarding (`adb forward` / `iproxy`). If you must inspect over a trusted dev LAN (`bindAddress = "0.0.0.0"`), `DevBridge` enforces mandatory constant-time Bearer token auth and logs an auto-generated random hex token if `authToken` is empty.

> [!TIP]
> **Clean Teardown Is Automatic**
> `DevBridge`, `CrashGuard`, `Tracer`, `Watch`, and `Lifecycle` all register shutdown hooks in [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md). A single `Sx::Shutdown()` call closes sockets, joins threads, removes hardware watchpoints and crash handlers, restores `invoker_method` slots, and frees every weak GC handle in clean LIFO order.

---

## Cross-References (XRefs)

- **Tooling Stack:** [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) · [Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md) · [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) · [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) · [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) · [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md) · [ObjectScanner](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectScanner.md)
- **Binary Attribution:** [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md) · [Binary XRefEngine](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20XRefEngine.md)
- **Core Runtime Wiring:** [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Paths](../02%20-%20Platform%20&%20Core/Paths.md) · [Log](../02%20-%20Platform%20&%20Core/Log.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)
- **Sibling Recipes:** [Recipe - Non-Root Android & BlueStacks Setup](Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
- **Layer MOC:** [_Recipes MOC](_Recipes%20MOC.md)
