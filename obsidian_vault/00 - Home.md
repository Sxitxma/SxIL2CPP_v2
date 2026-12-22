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

> [!tip] Interactive Visual Map
> Open **[[Architecture Map.canvas]]** for a spatial, node-and-edge visual overview of every subsystem layer, or press `Ctrl+G` (`Cmd+G` on macOS) to explore the color-coded **Graph View** grouped by vault layer (`01` through `08`).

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
| **02 — Platform & Core** | [[_Platform & Core MOC\|Platform & Core]] | `core.h` / `config.h` | OS/ABI abstraction, `DynLib`, `SafeMem`, `Paths`, `ModuleWatcher`, `Env`, `Exports`, `Initializer`, `RuntimeLayout`, `ThreadGuard`, `GcHandle`, `Marshal`, `Bindings`, `ICall`, `Log`, `Result`, `DebugChecks`, `UnityDispatcher`, `Profile` |
| **03 — API & Reflection** | [[_API & Reflection MOC\|API & Reflection]] | `api.h` | Metadata handles (`Domain`, `Assembly`, `Image`, `Class`, `Type`, `Field`, `Method`, `Property`, `Event`, `Object`, `Exception`), `Query v2`, `MetadataIndex`, `NameClassifier`, declarative `Mirror` |
| **04 — System Types** | [[_System Types MOC\|System Types]] | `system.h` | `TypeMap`, `ManagedArg`, `String`, `Array`/`ByteArray`, `List`, `Dictionary`, `HashSet`/`Queue`/`Stack`, `Delegate`/`MulticastDelegate`, `ManagedCallback`, `Enum`, `Nullable`/`Span`, `ModernTypes`, `Diagnostics`, `Math` |
| **05 — Unity Engine** | [[_Unity Engine MOC\|Unity Engine]] | `unity.h` | `UnityObjectPtr`, `Engine` facades, zero-HW-hook `Lifecycle`, wait-free `TripleSnapshot` & `UnityObjectCache`, `Screen`/`CameraProjection`, `Coroutines`, `Physics`, `Rendering`, `Services` |
| **06 — Hooking & Memory** | [[_Hooking & Memory MOC\|Hooking & Memory]] | `hooks.h` (+ `core.h` for `Patch`) | `Hook`/`ScopedHook`, `VTableHook`, 16-stripe `Quiescence`, `HookHub` RCU chains, zero-slot-first `SmartRouter`/`ICallHook`, atomic RAII `Memory::Patch`, Non-JB iOS `Titanox` |
| **07 — Dumpers & Tooling** | [[_Dumpers & Tooling MOC\|Dumpers, Binary & Tooling]] | `dumper.h`, `inspector.h`, `include.h` | Standalone `DumperPipeline`, zero-pip `sx_cli.py`, `ObjectInspector`, `ObjectScanner`, opt-in `DevBridge`, `CrashGuard`, `Tracer`, `Watch`, and `Binary::*` |
| **08 — Real-World Recipes** | [[_Recipes MOC\|Real-World Recipes]] | `include.h` | End-to-end production blueprints for ESP/aimbot pipelines, BeeByte survival, Non-JB iOS 6-hook budgets, Non-Root Android/BlueStacks, and mobile live debugging |

---

## Core Architectural Concepts (`01 - Concepts/`)

Read these foundational guides first to understand the invariants that govern the entire toolkit:

1. **[[ManagedHandle & GC Safety]]** — Why handles are pointer-sized and trivially copyable, when to promote to `GcRoot`/`GcPinned`/`GcWeakRef`, and why reference fields require `GcWriteField`.
2. **[[C-Sharp Style Ergonomics]]** — Natural UTF-8 literals, initializer lists, `ManagedArg<T>`, `ValueProxy`, and zero-overhead `Sx::*` convenience aliases.
3. **[[Obfuscation & Pattern Matching]]** — Surviving BeeByte, non-ASCII identifiers, and stripped exports using 3-tier `RuntimeLayout`, `O(S)` export affix recovery, `NameClassifier`, `MetadataIndex`, and canonical patterns.
4. **[[Cross-Platform Architecture]]** — Unified C++20 abstractions across Windows (`x64`/`x86`), Linux (`x64`/`arm64`), Android (Root & Non-Root, emulators), and iOS (Jailbroken & Non-Jailbroken `arm64`/`arm64e`).
5. **[[Non-JB iOS 6-Hook Budget Strategy]]** — Operating cleanly under ARM64's 6 hardware-breakpoint ceiling with `SmartRouter`, `ICallHook`, `VTableHook`, `HookHub`, `EngineHint::Page`, and zero-HW-hook `Lifecycle`.
6. **[[Threading & Main-Thread Dispatch]]** — Safe thread attachment (`ThreadGuard`), `UnityDispatcher` (`Post`/`RunSync`/`RunSyncResult`), `Lifecycle` pumping, and wait-free `TripleSnapshot<T>` render handoff.
7. **[[Compile-Time & Opt-In Policy]]** — Strict thin-header hygiene, modular umbrella headers, CMake targets, `SX_DEBUG_CHECKS`, and zero-overhead opt-in stubs.

---

## Featured Real-World Recipes (`08 - Real-World Recipes/`)

- **[[Recipe - ESP & Aimbot Snapshot Pipeline]]** — Zero-HW-hook frame capture, `UnityObjectCache`, `CameraProjection`, and wait-free `TripleSnapshot<T>` rendering.
- **[[Recipe - Surviving BeeByte Obfuscation & Game Updates]]** — Declarative `Sx::Mirror`, `ClassQuery` v2 structural fingerprints, `BindingSet` health reports, and `Sx::Profile` JSON hotfixes.
- **[[Recipe - Non-JB iOS Mod Under 6-Hook Limit]]** — Budget-aware `SmartRouter` routing, `HookHub` multiplexing, `arm64e` PAC, and Titanox telemetry.
- **[[Recipe - Non-Root Android & BlueStacks Setup]]** — Split-APK `DynLib`, zero-JNI `Paths`, `DiagnoseAbiMismatch()`, and non-root `mprotect` watch traps.
- **[[Recipe - Mobile Live Debugging with DevBridge & Watch]]** — Localhost `DevBridge` explorer over `adb forward` / `iproxy`, `sx_cli.py connect`, `Tracer`, and `FieldWatcher`.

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
// #include "./SxIL2CPP_v2/inspector.h" // api.h + Live heap inspector
// #include "./SxIL2CPP_v2/dumper.h"    // 100% standalone dumper (no Sx::Init!)
```

See **[[Config & Umbrellas]]** and **[[Initializer]]** for full startup and configuration details.
