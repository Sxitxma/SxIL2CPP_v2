---
title: Dumpers, Binary Analysis & Tooling — Map of Content
tags:
  - moc
  - tooling
  - dumper
  - inspector
  - diagnostics
  - binary-analysis
  - devbridge
aliases:
  - Dumpers & Tooling MOC
  - Tooling MOC
  - Layer 07 MOC
layer: tooling
header: dumper.h, inspector.h, binary.h, diagnostics.h, devbridge.h, include.h
namespace: Sx::Dumper, Sx::Inspector, Sx::DevBridge, Sx::CrashGuard, Sx::Tracer, Sx::Watch, Sx::Binary
toggle: SX_ENABLE_DUMPER (1), SX_ENABLE_DEVBRIDGE/CRASHGUARD/TRACER/WATCH/BINARY_ANALYSIS (0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Dumpers, Binary Analysis & Tooling — MOC

> [!NOTE]
> **Layer Overview**
> Layer 07 houses every runtime extraction, heap inspection, remote debugging, crash forensics, profiling, field-diff/write-trap, offline CLI, and binary reverse-engineering subsystem in **SxIL2CPP_v2**. Its architecture obeys two strict engineering rules:
> 1. **Standalone Dumper Isolation** — `Sx::Dumper` (`dumper.h` / `SxIL2CPP::Dumper`) has **zero dependency** on `Core/`, `API/`, `System/`, or `Sx::Init()`, and streams through bounded flat buffers so it never triggers iOS Jetsam kills.
> 2. **Strict Opt-In Policy** — Heavy development and binary-analysis subsystems (`DevBridge`, `CrashGuard`, `Tracer`, `Watch`, `Binary`) default to **`0` (`OFF`)** in [config.h](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md) and compile down to zero-overhead inline no-op stubs unless explicitly enabled.

## Architecture & Dataflow

```mermaid
flowchart TD
    subgraph Runtime["In-Process Runtime Extraction & Diagnostics"]
        D["Dumper Pipeline<br/>(Standalone, Zero Core Dep)"]
        OI["ObjectInspector<br/>(Cycle-Safe Zero-.cctor)"]
        OS["ObjectScanner<br/>(GC Heap Walk)"]
        DB["DevBridge<br/>(HTTP/WS + 13 RPC + SPA)"]
        CG["CrashGuard<br/>(VEH / POSIX Signals)"]
        TR["Tracer & Perfetto<br/>(Zero-HW-Slot Invoker)"]
        WA["Watch & FieldWatcher<br/>(Tier 1 Diff + Tier 2 Traps)"]
    end

    subgraph Binary["Opt-In Zero-Capstone Binary Analysis (SX_ENABLE_BINARY_ANALYSIS=1)"]
        IV["ImageView & FunctionIndex<br/>(PE/ELF/Mach-O, XOM-Safe)"]
        PT["Pattern & Arm64Pattern<br/>(SSE2 / NEON / Masked ARM64)"]
        XR["XRefEngine<br/>(x86/x64/ARM64 Call & Data XRefs)"]
        GM["GlobalMetadataView<br/>(Live Decrypted Metadata)"]
        ER["ExportRecovery<br/>(4-Stage Stripped Export Recovery)"]
    end

    subgraph Offline["Host / Offline Workflow (Zero-Pip Python 3.10+)"]
        CLI["Offline CLI (sx_cli.py)<br/>diff | sdkgen | export | connect"]
    end

    D -->|"Streamed JSON Schema v1"| CLI
    D -->|"StreamJsonToCallback"| DB
    DB <-->|"HTTP JSON-RPC 2.0 / GET /dump"| CLI
    OI --> DB
    WA -->|"faultingPc"| IV
    CG -->|"faultAddr / RVA"| IV
    IV --> PT
    IV --> XR
    GM -->|"String Literals"| XR
    IV --> ER
    XR --> ER
    ER -->|"CustomExportResolver -> Sx::Init()"| Runtime
```

## Subsystem Catalog & Opt-In Matrix

| Note | Namespace / Tool | Header / Target | Default Toggle | Zero-HW-Slot? | Core Purpose |
|---|---|---|---|---|---|
| [Dumper Pipeline](Dumper%20Pipeline.md) | `Sx::Dumper` | `dumper.h` / `SxIL2CPP::Dumper` | `SX_ENABLE_DUMPER=1` | Yes | Standalone `Normal`, `Advanced`, `Json`, `StreamJsonToCallback`, and single-pass `RunPipeline` with Pattern Collision Linter |
| [Offline CLI (sx_cli)](Offline%20CLI%20%28sx_cli%29.md) | `tools/sx_cli.py` | Python 3.10+ stdlib only | N/A (Host) | N/A | Semantic `diff`, C++20 `Mirror`/`--matrix` `sdkgen`, 6-tool RE `export`, and live `DevBridge` `connect` REPL |
| [ObjectInspector](ObjectInspector.md) | `Sx::Inspector` | `inspector.h` / `SxIL2CPP::Inspector` | Always on | Yes | `SafeMem`-guarded cycle-safe live `DumpObject` & zero-`.cctor` / bounds-checked `DumpStaticFields` |
| [ObjectScanner](ObjectScanner.md) | `Sx::Inspector` | `inspector.h` / `SxIL2CPP::Inspector` | Always on | Yes | BoehmGC `hblk` chunk scanner (`FindHeapObjects`) & zero-world-stop GCHandle scanner (`FindGCHandleObjects`) returning RAII `GcRoot<Il2CppObject>` handles |
| [DevBridge](DevBridge.md) | `Sx::DevBridge` | `devbridge.h` (`DevBridge/DevBridge.hpp`) | `SX_ENABLE_DEVBRIDGE=0` | Yes | Embedded HTTP/1.1 + RFC 6455 WebSocket live explorer, 13 JSON-RPC methods, loopback CSRF/DNS-rebinding protection, GC-safe opaque `HandleTable` |
| [CrashGuard](CrashGuard.md) | `Sx::CrashGuard` | `diagnostics.h` (`Diagnostics/CrashGuard.hpp`) | `SX_ENABLE_CRASHGUARD=0` | Yes | Async-signal-safe VEH/UEF & POSIX crash reporter (`SafeMem::IsInSafeGuard()`-aware) writing `sx_last_crash.txt` |
| [Tracer & Perfetto](Tracer%20&%20Perfetto.md) | `Sx::Tracer` | `diagnostics.h` (`Diagnostics/Tracer.hpp`) | `SX_ENABLE_TRACER=0` | **Yes (0 slots)** | Zero-ASM `MethodInfo::invoker_method` profiler exporting Chrome/Perfetto UI JSON |
| [Watch & FieldWatcher](Watch%20&%20FieldWatcher.md) | `Sx::Watch` | `diagnostics.h` (`Diagnostics/Watch.hpp`) | `SX_ENABLE_WATCH=0` | Tier 1: Yes; Tier 2: HW/Page | Tier 1 GC-safe `FieldWatcher` diffs + Tier 2 4-platform write-attribution traps |
| [Binary ImageView & FunctionIndex](Binary%20ImageView%20&%20FunctionIndex.md) | `Sx::Binary` | `binary.h` (`Binary/ImageView.hpp`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | XOM-safe PE/ELF/Mach-O segment & unwind parser + `O(log N)` VA → `Sx::Method` index |
| [Binary Pattern & Arm64Pattern](Binary%20Pattern%20&%20Arm64Pattern.md) | `Sx::Binary` | `binary.h` (`Binary/Pattern.hpp`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | SSE2/NEON IDA byte scanner + register-agnostic 32-bit masked ARM64 instruction scanner |
| [Binary XRefEngine](Binary%20XRefEngine.md) | `Sx::Binary` | `binary.h` (`Binary/XRefEngine.hpp`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | Zero-Capstone x86/x64/ARM64 call, jump, data, and string/metadata XRef index |
| [Binary GlobalMetadata](Binary%20GlobalMetadata.md) | `Sx::Binary` | `binary.h` (`Binary/GlobalMetadata.hpp`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | Live decrypted `global-metadata.dat` (`0xFAB11BAF`, v24–38) scanner & file dumper |
| [Binary ExportRecovery](Binary%20ExportRecovery.md) | `Sx::Binary` | `binary.h` (`Binary/ExportRecovery.hpp`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | 4-stage stripped `il2cpp_*` export recovery producing `Sx::CustomExportResolver` |

## Choosing the Right Tool

> [!TIP]
> **Quick Decision Guide**
> - **Starting reverse engineering on a new Unity game?** Run [RunPipeline](Dumper%20Pipeline.md) (or stream via [DevBridge](DevBridge.md) + `sx_cli.py connect --dump-out`) to capture `dump-advanced.cs` and `dump.json`, then run `sx_cli.py export` into IDA/Ghidra/Frida and `sx_cli.py sdkgen` to generate [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md) structs.
> - **Game updated and obfuscated names scrambled?** Run `sx_cli.py diff old.json new.json --bindings ...` alongside [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) and [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md). See [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md).
> - **Trying to discover which unknown field holds HP or ammo, and what writes it?** Snapshot with [FieldWatcher](Watch%20&%20FieldWatcher.md), then attach `WatchManager::InstallDataWatch` and resolve `hit.faultingPc` through [FunctionIndex::FindMethodContaining](Binary%20ImageView%20&%20FunctionIndex.md). See [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md).
> - **Stripped `il2cpp_*` symbols or encrypted `global-metadata.dat`?** Enable `SX_ENABLE_BINARY_ANALYSIS=1`, recover exports with [ExportRecovery::BuildResolver](Binary%20ExportRecovery.md) before `Sx::Init()`, and dump decrypted metadata with [GlobalMetadataView::FindInMemory](Binary%20GlobalMetadata.md).
> - **Debugging intermittent crashes or frame spikes on mobile?** Enable [CrashGuard](CrashGuard.md) for automatic `sx_last_crash.txt` forensics and [Tracer & Perfetto](Tracer%20&%20Perfetto.md) for zero-HW-slot Perfetto timelines.

## Cross-References (XRefs)

- **Vault Navigation:** [00 - Home](../00%20-%20Home.md) · [Architecture Map.canvas](../Architecture%20Map.canvas)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md)
- **Sibling Layer MOCs:** [_Platform & Core MOC](../02%20-%20Platform%20&%20Core/_Platform%20&%20Core%20MOC.md) · [_API & Reflection MOC](../03%20-%20API%20&%20Reflection/_API%20&%20Reflection%20MOC.md) · [_System Types MOC](../04%20-%20System%20Types/_System%20Types%20MOC.md) · [_Unity Engine MOC](../05%20-%20Unity%20Engine/_Unity%20Engine%20MOC.md) · [_Hooking & Memory MOC](../06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md) · [_Recipes MOC](../08%20-%20Real-World%20Recipes/_Recipes%20MOC.md)
- **Key Core Integration Points:** [Config & Umbrellas](../02%20-%20Platform%20&%20Core/Config%20&%20Umbrellas.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Paths](../02%20-%20Platform%20&%20Core/Paths.md) · [Env](../02%20-%20Platform%20&%20Core/Env.md) · [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Profile](../02%20-%20Platform%20&%20Core/Profile.md) · [Memory Patch](../06%20-%20Hooking%20&%20Memory/Memory%20Patch.md)
- **End-to-End Recipes:** [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md) · [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
