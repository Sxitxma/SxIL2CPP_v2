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
header: dumper.h, inspector.h, include.h
namespace: Sx::Dumper, Sx::Inspector, Sx::DevBridge, Sx::CrashGuard, Sx::Tracer, Sx::Watch, Sx::Binary
toggle: SX_ENABLE_DUMPER (1), SX_ENABLE_DEVBRIDGE/CRASHGUARD/TRACER/WATCH/BINARY_ANALYSIS (0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Dumpers, Binary Analysis & Tooling — MOC

> [!abstract] Layer Overview
> Layer 07 houses every runtime extraction, heap inspection, remote debugging, crash forensics, profiling, field-diff/write-trap, offline CLI, and binary reverse-engineering subsystem in **SxIL2CPP_v2**. Its architecture obeys two strict engineering rules:
> 1. **Standalone Dumper Isolation** — `Sx::Dumper` (`dumper.h` / `SxIL2CPP::Dumper`) has **zero dependency** on `Core/`, `API/`, `System/`, or `Sx::Init()`, and streams through bounded flat buffers so it never triggers iOS Jetsam kills.
> 2. **Strict Opt-In Policy** — Heavy development and binary-analysis subsystems (`DevBridge`, `CrashGuard`, `Tracer`, `Watch`, `Binary`) default to **`0` (`OFF`)** in [[Config & Umbrellas|config.h]] and compile down to zero-overhead inline no-op stubs unless explicitly enabled.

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
| [[Dumper Pipeline]] | `Sx::Dumper` | `dumper.h` / `SxIL2CPP::Dumper` | `SX_ENABLE_DUMPER=1` | Yes | Standalone `Normal`, `Advanced`, `Json`, `StreamJsonToCallback`, and single-pass `RunPipeline` with Pattern Collision Linter |
| [[Offline CLI (sx_cli)]] | `tools/sx_cli.py` | Python 3.10+ stdlib only | N/A (Host) | N/A | Semantic `diff`, C++20 `Mirror`/`--matrix` `sdkgen`, 6-tool RE `export`, and live `DevBridge` `connect` REPL |
| [[ObjectInspector]] | `Sx::Inspector` | `inspector.h` / `SxIL2CPP::Inspector` | Always on | Yes | Cycle-safe live `DumpObject` & zero-`.cctor` `DumpStaticFields` |
| [[ObjectScanner]] | `Sx::Inspector` | `inspector.h` / `SxIL2CPP::Inspector` | Always on | Yes | `il2cpp_gc_foreach_heap` scanner returning RAII `GcRoot<Il2CppObject>` handles |
| [[DevBridge]] | `Sx::DevBridge` | `DevBridge/DevBridge.hpp` (in `include.h`) | `SX_ENABLE_DEVBRIDGE=0` | Yes | Embedded HTTP/1.1 + RFC 6455 WebSocket live explorer, 13 JSON-RPC methods, GC-safe opaque `HandleTable` |
| [[CrashGuard]] | `Sx::CrashGuard` | `Diagnostics/CrashGuard.hpp` (in `include.h`) | `SX_ENABLE_CRASHGUARD=0` | Yes | Last-chance VEH/UEF & async-signal-safe POSIX crash reporter writing `sx_last_crash.txt` |
| [[Tracer & Perfetto]] | `Sx::Tracer` | `Diagnostics/Tracer.hpp` (in `include.h`) | `SX_ENABLE_TRACER=0` | **Yes (0 slots)** | Zero-ASM `MethodInfo::invoker_method` profiler exporting Chrome/Perfetto UI JSON |
| [[Watch & FieldWatcher]] | `Sx::Watch` | `Diagnostics/Watch.hpp` (in `include.h`) | `SX_ENABLE_WATCH=0` | Tier 1: Yes; Tier 2: HW/Page | Tier 1 GC-safe `FieldWatcher` diffs + Tier 2 4-platform write-attribution traps |
| [[Binary ImageView & FunctionIndex]] | `Sx::Binary` | `Binary/ImageView.hpp` (in `include.h`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | XOM-safe PE/ELF/Mach-O segment & unwind parser + `O(log N)` VA → `Sx::Method` index |
| [[Binary Pattern & Arm64Pattern]] | `Sx::Binary` | `Binary/Pattern.hpp` (in `include.h`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | SSE2/NEON IDA byte scanner + register-agnostic 32-bit masked ARM64 instruction scanner |
| [[Binary XRefEngine]] | `Sx::Binary` | `Binary/XRefEngine.hpp` (in `include.h`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | Zero-Capstone x86/x64/ARM64 call, jump, data, and string/metadata XRef index |
| [[Binary GlobalMetadata]] | `Sx::Binary` | `Binary/GlobalMetadata.hpp` (in `include.h`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | Live decrypted `global-metadata.dat` (`0xFAB11BAF`, v24–31) scanner & file dumper |
| [[Binary ExportRecovery]] | `Sx::Binary` | `Binary/ExportRecovery.hpp` (in `include.h`) | `SX_ENABLE_BINARY_ANALYSIS=0` | Yes | 4-stage stripped `il2cpp_*` export recovery producing `Sx::CustomExportResolver` |

## Choosing the Right Tool

> [!tip] Quick Decision Guide
> - **Starting reverse engineering on a new Unity game?** Run [[Dumper Pipeline|RunPipeline]] (or stream via [[DevBridge]] + `sx_cli.py connect --dump-out`) to capture `dump-advanced.cs` and `dump.json`, then run `sx_cli.py export` into IDA/Ghidra/Frida and `sx_cli.py sdkgen` to generate [[Mirror]] structs.
> - **Game updated and obfuscated names scrambled?** Run `sx_cli.py diff old.json new.json --bindings ...` alongside [[Query v2]] and [[Bindings & BindingSet]]. See [[Recipe - Surviving BeeByte Obfuscation & Game Updates]].
> - **Trying to discover which unknown field holds HP or ammo, and what writes it?** Snapshot with [[Watch & FieldWatcher|FieldWatcher]], then attach `WatchManager::InstallDataWatch` and resolve `hit.faultingPc` through [[Binary ImageView & FunctionIndex|FunctionIndex::FindMethodContaining]]. See [[Recipe - Mobile Live Debugging with DevBridge & Watch]].
> - **Stripped `il2cpp_*` symbols or encrypted `global-metadata.dat`?** Enable `SX_ENABLE_BINARY_ANALYSIS=1`, recover exports with [[Binary ExportRecovery|ExportRecovery::BuildResolver]] before `Sx::Init()`, and dump decrypted metadata with [[Binary GlobalMetadata|GlobalMetadataView::FindInMemory]].
> - **Debugging intermittent crashes or frame spikes on mobile?** Enable [[CrashGuard]] for automatic `sx_last_crash.txt` forensics and [[Tracer & Perfetto]] for zero-HW-slot Perfetto timelines.

## Cross-References (XRefs)

- **Vault Navigation:** [[00 - Home]] · [[Architecture Map.canvas]]
- **Concepts:** [[Compile-Time & Opt-In Policy]] · [[Obfuscation & Pattern Matching]] · [[Cross-Platform Architecture]] · [[Non-JB iOS 6-Hook Budget Strategy]] · [[Threading & Main-Thread Dispatch]]
- **Sibling Layer MOCs:** [[_Platform & Core MOC]] · [[_API & Reflection MOC]] · [[_System Types MOC]] · [[_Unity Engine MOC]] · [[_Hooking & Memory MOC]] · [[_Recipes MOC]]
- **Key Core Integration Points:** [[Config & Umbrellas]] · [[SafeMem]] · [[Paths]] · [[Env]] · [[Initializer]] · [[CacheRegistry]] · [[Profile]] · [[Memory Patch]]
- **End-to-End Recipes:** [[Recipe - Surviving BeeByte Obfuscation & Game Updates]] · [[Recipe - Mobile Live Debugging with DevBridge & Watch]] · [[Recipe - Non-JB iOS Mod Under 6-Hook Limit]]
