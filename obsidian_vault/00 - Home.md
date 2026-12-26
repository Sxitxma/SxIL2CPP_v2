---
title: SxIL2CPP_v2 Knowledge Base Home
tags:
  - moc
  - home
  - sxil2cpp
aliases:
  - Home
  - Dashboard
  - SxIL2CPP_v2
layer: Home
header: include.h
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# SxIL2CPP_v2 Documentation Vault

Welcome to the complete, interactive Obsidian knowledge base for **SxIL2CPP_v2** — a modern, cross-platform **C++20 IL2CPP runtime toolkit** engineered for Unity IL2CPP games (Unity 2018 through Unity 6 / 6000+), including heavily obfuscated (BeeByte, non-ASCII, stripped-export) builds.

> [!TIP]
> **Interactive Visual Map**
> Open **[Architecture Map.canvas](Architecture%20Map.canvas)** for a spatial, node-and-edge visual overview of every subsystem layer, or press `Ctrl+G` (`Cmd+G` on macOS) to explore the color-coded **Graph View** grouped by vault layer (`01` through `08`).

---

## Layered Architecture Map

Every box below links directly to its subsystem Map of Content (MOC).

```mermaid
flowchart TB
    Home["00 - Home"]
    Concepts["ManagedHandle & GC Safety"]

    subgraph Foundations["Foundations & Core Runtime"]
        L2["_Platform & Core MOC"]
    end

    subgraph Reflection["Reflection & Managed BCL"]
        L3["_API & Reflection MOC"]
        L4["_System Types MOC"]
    end

    subgraph EngineAndHooks["Engine, Hooking & Memory"]
        L5["_Unity Engine MOC"]
        L6["_Hooking & Memory MOC"]
    end

    subgraph ToolingAndRecipes["Tooling, Binary Analysis & Recipes"]
        L7["_Dumpers & Tooling MOC"]
        L8["_Recipes MOC"]
    end

    Home --> L2
    Home --> Concepts
    L2 --> L3
    L2 --> L6
    L3 --> L4
    L4 --> L5
    L6 --> L5
    L3 --> L7
    L5 --> L8
    L6 --> L8
    L7 --> L8

    class Home,Concepts,L2,L3,L4,L5,L6,L7,L8 internal-link;
```

---

## Subsystem Maps of Content (MOCs)

| Layer | Map of Content | Modular Umbrella | Scope |
|---|---|---|---|
| **02 — Platform & Core** | [Platform & Core](02%20-%20Platform%20&%20Core/_Platform%20&%20Core%20MOC.md) | `core.h` / `config.h` | OS/ABI abstraction, `DynLib`, `SafeMem`, `Paths`, `ModuleWatcher`, `Env`, `Exports`, `Initializer`, `RuntimeLayout`, `ThreadGuard`, `GcHandle`, `Marshal`, `Bindings`, `ICall`, `Log`, `Result`, `DebugChecks`, `UnityDispatcher`, `Profile` |
| **03 — API & Reflection** | [API & Reflection](03%20-%20API%20&%20Reflection/_API%20&%20Reflection%20MOC.md) | `api.h` | Metadata handles (`Domain`, `Assembly`, `Image`, `Class`, `Type`, `Field`, `Method`, `Property`, `Event`, `Object`, `Exception`), `Query v2`, `MetadataIndex`, `NameClassifier`, declarative `Mirror` |
| **04 — System Types** | [System Types](04%20-%20System%20Types/_System%20Types%20MOC.md) | `system.h` | `TypeMap`, `ManagedArg`, `String`, `Array`/`ByteArray`, `List`, `Dictionary`, `HashSet`/`Queue`/`Stack`, `Delegate`/`MulticastDelegate`, `ManagedCallback`, `Enum`, `Nullable`/`Span`, `ModernTypes`, `Diagnostics`, `Math` |
| **05 — Unity Engine** | [Unity Engine](05%20-%20Unity%20Engine/_Unity%20Engine%20MOC.md) | `unity.h` | `UnityObjectPtr`, `Engine` facades, zero-HW-hook `Lifecycle`, wait-free `TripleSnapshot` & `UnityObjectCache`, `Screen`/`CameraProjection`, `Coroutines`, `Physics`, `Rendering`, `Services` |
| **06 — Hooking & Memory** | [Hooking & Memory](06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md) | `hooks.h` (+ `core.h` for `Patch`) | `Hook`/`ScopedHook`, `VTableHook`, 16-stripe `Quiescence`, `HookHub` RCU chains, zero-slot-first `SmartRouter`/`ICallHook`, atomic RAII `Memory::Patch`, Non-JB iOS `Titanox` |
| **07 — Dumpers & Tooling** | [Dumpers, Binary & Tooling](07%20-%20Dumpers%20Binary%20&%20Tooling/_Dumpers%20&%20Tooling%20MOC.md) | `dumper.h`, `inspector.h`, `binary.h`, `diagnostics.h`, `devbridge.h` | Standalone `DumperPipeline`, zero-pip `sx_cli.py`, `ObjectInspector`, `ObjectScanner`, opt-in `DevBridge`, `CrashGuard`, `Tracer`, `Watch`, and `Binary::*` |
| **08 — Real-World Recipes** | [Real-World Recipes](08%20-%20Real-World%20Recipes/_Recipes%20MOC.md) | `include.h` | End-to-end production blueprints for ESP/aimbot pipelines, BeeByte survival, Non-JB iOS 6-hook budgets, Non-Root Android/BlueStacks, and mobile live debugging |

---

## Core Architectural Concepts (`01 - Concepts/`)

Read these foundational guides first to understand the invariants that govern the entire toolkit:

1. **[ManagedHandle & GC Safety](01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md)** — Why handles are pointer-sized and trivially copyable, when to promote to `GcRoot`/`GcPinned`/`GcWeakRef`, and why reference fields require `GcWriteField`.
2. **[C-Sharp Style Ergonomics](01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md)** — Natural UTF-8 literals, initializer lists, `ManagedArg<T>`, `ValueProxy`, and zero-overhead `Sx::*` convenience aliases.
3. **[Obfuscation & Pattern Matching](01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)** — Surviving BeeByte, non-ASCII identifiers, and stripped exports using 3-tier `RuntimeLayout`, `O(S)` export affix recovery, `NameClassifier`, `MetadataIndex`, and canonical patterns.
4. **[Cross-Platform Architecture](01%20-%20Concepts/Cross-Platform%20Architecture.md)** — Unified C++20 abstractions across Windows (`x64`/`x86`), Linux (`x64`/`arm64`), Android (Root & Non-Root, emulators), and iOS (Jailbroken & Non-Jailbroken `arm64`/`arm64e`).
5. **[Non-JB iOS 6-Hook Budget Strategy](01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)** — Operating cleanly under ARM64's 6 hardware-breakpoint ceiling with `SmartRouter`, `ICallHook`, `VTableHook`, `HookHub`, `EngineHint::Page`, and zero-HW-hook `Lifecycle`.
6. **[Threading & Main-Thread Dispatch](01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md)** — Safe thread attachment (`ThreadGuard`), `UnityDispatcher` (`Post`/`RunSync`/`RunSyncResult`), `Lifecycle` pumping, and wait-free `TripleSnapshot<T>` render handoff.
7. **[Compile-Time & Opt-In Policy](01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)** — Strict thin-header hygiene, modular umbrella headers, CMake targets, `SX_DEBUG_CHECKS`, and zero-overhead opt-in stubs.

---

## Featured Real-World Recipes (`08 - Real-World Recipes/`)

- **[Recipe - ESP & Aimbot Snapshot Pipeline](08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)** — Zero-HW-hook frame capture, `UnityObjectCache`, `CameraProjection`, and wait-free `TripleSnapshot<T>` rendering.
- **[Recipe - Surviving BeeByte Obfuscation & Game Updates](08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)** — Declarative `Sx::Mirror`, `ClassQuery` v2 structural fingerprints, `BindingSet` health reports, and `Sx::Profile` JSON hotfixes.
- **[Recipe - Non-JB iOS Mod Under 6-Hook Limit](08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)** — Budget-aware `SmartRouter` routing, `HookHub` multiplexing, `arm64e` PAC, and Titanox telemetry.
- **[Recipe - Non-Root Android & BlueStacks Setup](08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md)** — Split-APK `DynLib`, zero-JNI `Paths`, `DiagnoseAbiMismatch()`, and non-root `mprotect` watch traps.
- **[Recipe - Mobile Live Debugging with DevBridge & Watch](08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)** — Localhost `DevBridge` explorer over `adb forward` / `iproxy`, `sx_cli.py connect`, `Tracer`, and `FieldWatcher`.

---

## Quick Start Reference

```cpp
// Drop-in single header (zero -I flags required):
#include "./SxIL2CPP_v2/include.h"

// Or modular umbrellas for faster incremental compilation:
// #include "./SxIL2CPP_v2/core.h"      // Platform, Core, Memory::Patch
// #include "./SxIL2CPP_v2/api.h"       // core.h + Reflection, Query v2, Mirror
// #include "./SxIL2CPP_v2/system.h"    // api.h + Managed BCL & Math
// #include "./SxIL2CPP_v2/unity.h"     // system.h + UnityEngine & Lifecycle
// #include "./SxIL2CPP_v2/hooks.h"     // core.h + Hooking stack
// #include "./SxIL2CPP_v2/inspector.h"   // api.h + Live heap inspector
// #include "./SxIL2CPP_v2/dumper.h"      // 100% standalone dumper (no Sx::Init!)
// #include "./SxIL2CPP_v2/binary.h"      // core.h + Opt-in Binary/*
// #include "./SxIL2CPP_v2/diagnostics.h" // core.h + Opt-in CrashGuard, Tracer, Watch
// #include "./SxIL2CPP_v2/devbridge.h"   // core.h + Opt-in DevBridge explorer
```

See **[Config & Umbrellas](02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md)** and **[Initializer](02%20-%20Platform%20&%20Core/Initializer.md)** for full startup and configuration details.
