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

> [!NOTE]
> **End-to-End Production Blueprints**
> Layer 08 connects the individual APIs across Layers 02–07 into **complete, production-hardened workflows** for real Unity IL2CPP reverse-engineering and modding scenarios across Windows, Linux, Android (Root & Non-Root / BlueStacks), and iOS (Jailbroken & Non-Jailbroken).

## Recipe Index

| Recipe | Target Platforms | Primary Subsystems Used | Problem Solved |
|---|---|---|---|
| [Recipe - ESP & Aimbot Snapshot Pipeline](Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md) | Windows, Linux, Android, iOS | [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md), [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md), [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md), [Screen & CameraProjection](../05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md), [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md) | Lock-free 1000+ FPS ImGui ESP & aimbot rendering with **zero IL2CPP calls on the render thread** and **zero HW hook slots** |
| [Recipe - Surviving BeeByte Obfuscation & Game Updates](Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md) | Windows, Linux, Android, iOS | [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md), [Mirror](../03%20-%20API%20&%20Reflection/Mirror.md), [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md), [Profile](../02%20-%20Platform%20&%20Core/Profile.md), [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md), [Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md), [Binary ExportRecovery](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ExportRecovery.md) | Zero-offset structural resolution, patch-day semantic `diff`, cross-platform `--matrix` SDK codegen, and ABI-validated hotfix overrides |
| [Recipe - Non-JB iOS Mod Under 6-Hook Limit](Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md) | Non-JB iOS (`arm64`/`arm64e`) | [Titanox Non-JB iOS](../06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md), [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md), [HookHub](../06%20-%20Hooking%20&%20Memory/HookHub.md), [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md), [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md), [Action Func & ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md), [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) | Building full-featured Non-JB iOS mods that ship **dozens of features while spending ≤ 2 of the 6 ARM64 HW slots** |
| [Recipe - Non-Root Android & BlueStacks Setup](Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md) | Non-Root Android & Emulators (`arm64`/`arm32`/`x86_64`) | [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md) (`InitAsync`), [Env](../02%20-%20Platform%20&%20Core/Env.md), [Paths](../02%20-%20Platform%20&%20Core/Paths.md), [DynLib](../02%20-%20Platform%20&%20Core/DynLib.md), [Dumper Pipeline](../07%20-%20Dumpers%20Binary%20&%20Tooling/Dumper%20Pipeline.md), [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md), [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md) | Split-APK injection, non-blocking `JNI_OnLoad`, BlueStacks `libhoudini` ABI diagnosis, zero-JNI storage, and non-root `mprotect` traps |
| [Recipe - Mobile Live Debugging with DevBridge & Watch](Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md) | Android, iOS, Windows, Linux | [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md), [Offline CLI (sx_cli)](../07%20-%20Dumpers%20Binary%20&%20Tooling/Offline%20CLI%20%28sx_cli%29.md), [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md), [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md), [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md), [CrashGuard](../07%20-%20Dumpers%20Binary%20&%20Tooling/CrashGuard.md) | USB port-forwarded remote explorer, discovering obfuscated fields via `FieldWatcher`, attributing writers via `InstallDataWatch` + `FunctionIndex`, and Perfetto profiling |

## Workflow Progression

```mermaid
flowchart LR
    R4["Non-Root Android /<br/>iOS / PC Setup"] --> R5["Live Discovery:<br/>DevBridge + Watch +<br/>Dumper Pipeline"]
    R5 --> R2["Resilient SDK:<br/>Query v2 + Mirror +<br/>sx_cli diff &amp; --matrix"]
    R2 --> R1["Production Feature:<br/>Zero-Lock ESP &amp; Aimbot<br/>TripleSnapshot"]
    R2 --> R3["Mobile Shipping:<br/>Non-JB iOS Under<br/>6-Hook Budget"]
```

## Cross-References (XRefs)

- **Vault Home:** [00 - Home](../00%20-%20Home.md) · [Architecture Map.canvas](../Architecture%20Map.canvas)
- **Foundational Concepts:** [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Threading & Main-Thread Dispatch](../01%20-%20Concepts/Threading%20&%20Main-Thread%20Dispatch.md) · [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)
- **Layer MOCs:** [_Platform & Core MOC](../02%20-%20Platform%20&%20Core/_Platform%20&%20Core%20MOC.md) · [_API & Reflection MOC](../03%20-%20API%20&%20Reflection/_API%20&%20Reflection%20MOC.md) · [_System Types MOC](../04%20-%20System%20Types/_System%20Types%20MOC.md) · [_Unity Engine MOC](../05%20-%20Unity%20Engine/_Unity%20Engine%20MOC.md) · [_Hooking & Memory MOC](../06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md) · [_Dumpers & Tooling MOC](../07%20-%20Dumpers%20Binary%20&%20Tooling/_Dumpers%20&%20Tooling%20MOC.md)
