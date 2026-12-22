---
title: Real-World Recipes — Map of Content
tags:
  - moc
  - recipes
  - guides
  - workflows
  - production
aliases:
  - Recipes MOC
  - Layer 08 MOC
  - Real-World Guides
layer: recipes
header: include.h
namespace: Sx, Sx::Unity, Sx::Hook, Sx::Dumper, Sx::DevBridge, Sx::Watch, Sx::Binary
toggle: Varies by recipe (see individual notes)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Real-World Recipes — MOC

> [!abstract] End-to-End Production Blueprints
> Layer 08 connects the individual APIs across Layers 02–07 into **complete, production-hardened workflows** for real Unity IL2CPP reverse-engineering and modding scenarios across Windows, Linux, Android (Root & Non-Root / BlueStacks), and iOS (Jailbroken & Non-Jailbroken).

## Recipe Index

| Recipe | Target Platforms | Primary Subsystems Used | Problem Solved |
|---|---|---|---|
| [[Recipe - ESP & Aimbot Snapshot Pipeline]] | Windows, Linux, Android, iOS | [[Lifecycle]], [[Mirror]], [[TripleSnapshot & ObjectCache]], [[Screen & CameraProjection]], [[Engine Facades]] | Lock-free 1000+ FPS ImGui ESP & aimbot rendering with **zero IL2CPP calls on the render thread** and **zero HW hook slots** |
| [[Recipe - Surviving BeeByte Obfuscation & Game Updates]] | Windows, Linux, Android, iOS | [[Query v2]], [[Mirror]], [[Bindings & BindingSet]], [[Profile]], [[Dumper Pipeline]], [[Offline CLI (sx_cli)]], [[Binary ExportRecovery]] | Zero-offset structural resolution, patch-day semantic `diff`, cross-platform `--matrix` SDK codegen, and ABI-validated hotfix overrides |
| [[Recipe - Non-JB iOS Mod Under 6-Hook Limit]] | Non-JB iOS (`arm64`/`arm64e`) | [[Titanox Non-JB iOS]], [[SmartRouter & ICallHook]], [[HookHub]], [[VTableHook]], [[Lifecycle]], [[Action Func & ManagedCallback]], [[Tracer & Perfetto]] | Building full-featured Non-JB iOS mods that ship **dozens of features while spending ≤ 2 of the 6 ARM64 HW slots** |
| [[Recipe - Non-Root Android & BlueStacks Setup]] | Non-Root Android & Emulators (`arm64`/`arm32`/`x86_64`) | [[Initializer]] (`InitAsync`), [[Env]], [[Paths]], [[DynLib]], [[Dumper Pipeline]], [[CrashGuard]], [[Watch & FieldWatcher]] | Split-APK injection, non-blocking `JNI_OnLoad`, BlueStacks `libhoudini` ABI diagnosis, zero-JNI storage, and non-root `mprotect` traps |
| [[Recipe - Mobile Live Debugging with DevBridge & Watch]] | Android, iOS, Windows, Linux | [[DevBridge]], [[Offline CLI (sx_cli)]], [[Watch & FieldWatcher]], [[Binary ImageView & FunctionIndex]], [[Tracer & Perfetto]], [[CrashGuard]] | USB port-forwarded remote explorer, discovering obfuscated fields via `FieldWatcher`, attributing writers via `InstallDataWatch` + `FunctionIndex`, and Perfetto profiling |

## Workflow Progression

```mermaid
flowchart LR
    R4["Non-Root Android /<br/>iOS / PC Setup"] --> R5["Live Discovery:<br/>DevBridge + Watch +<br/>Dumper Pipeline"]
    R5 --> R2["Resilient SDK:<br/>Query v2 + Mirror +<br/>sx_cli diff &amp; --matrix"]
    R2 --> R1["Production Feature:<br/>Zero-Lock ESP &amp; Aimbot<br/>TripleSnapshot"]
    R2 --> R3["Mobile Shipping:<br/>Non-JB iOS Under<br/>6-Hook Budget"]
```

## Cross-References (XRefs)

- **Vault Home:** [[00 - Home]] · [[Architecture Map.canvas]]
- **Foundational Concepts:** [[ManagedHandle & GC Safety]] · [[C-Sharp Style Ergonomics]] · [[Obfuscation & Pattern Matching]] · [[Cross-Platform Architecture]] · [[Non-JB iOS 6-Hook Budget Strategy]] · [[Threading & Main-Thread Dispatch]] · [[Compile-Time & Opt-In Policy]]
- **Layer MOCs:** [[_Platform & Core MOC]] · [[_API & Reflection MOC]] · [[_System Types MOC]] · [[_Unity Engine MOC]] · [[_Hooking & Memory MOC]] · [[_Dumpers & Tooling MOC]]
