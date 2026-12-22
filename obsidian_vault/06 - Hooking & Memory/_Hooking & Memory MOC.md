---
title: "Hooking & Memory Layer (MOC)"
tags:
  - sxil2cpp
  - moc
  - hooking
  - memory
  - layer-06
aliases:
  - Hooking & Memory MOC
  - Sx::Hook
  - Sx::Memory
  - hooks.h
layer: "06 - Hooking & Memory"
header: "hooks.h"
namespace: "Sx::Hook / Sx::Memory"
toggle: "SX_ENABLE_HOOKS (Default: 1); VTableHook & Memory::Patch Always On in SxIL2CPP_Core"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# Hooking & Memory Layer (`Sx::Hook` & `Sx::Memory`)

> [!abstract] Plain-English Overview
> The **Hooking & Memory Layer** (`hooks.h`, `include/SxIL2CPP/Hooking/*.hpp`, `include/SxIL2CPP/Memory/Patch.hpp`, and `third_party/titanox/`) is SxIL2CPP_v2's unified, cross-platform interception and byte-patching architecture. Rather than blindly slapping inline trampolines on every function (which crashes jailed iOS with `SIGBUS` / codesign kills, exhausts Apple Silicon's 6 hardware breakpoint registers, and deadlocks on DLL unload), SxIL2CPP_v2 layers **zero-slot metadata hooks**, **lock-free RCU subscriber multiplexing**, **cache-line-striped quiescence draining**, **tiered automatic routing**, and **atomic cross-architecture byte patching** into one cohesive stack.

> [!info] 4-Platform & Unity 2018–6000+ Compatibility
> - **Backend Matrix (`SX_ENABLE_HOOKS=1`):**
>   - **Windows (x64 / x86):** Vendored **MinHook** (`Backend::MinHook`) — unlimited inline hooks, safe 2-phase disable → quiescence drain → trampoline removal.
>   - **Linux & Android Non-Root / BlueStacks (ARM64 / ARM32 / x86 / x86_64):** **Dobby** (`Backend::Dobby`, vendored or prebuilt via `SX_DOBBY_PREBUILT_DIR`) — unlimited inline hooks inside the app process with **zero root required** on physical devices and BlueStacks emulators.
>   - **iOS Jailbroken (`SX_IOS_JAILBROKEN=1`):** **Dobby** (`Backend::Dobby`) by default, or **ElleKit / Cydia Substrate** (`Backend::Substrate`, `MSHookFunction`) when `SX_IOS_USE_SUBSTRATE=1`.
>   - **iOS Non-Jailbroken / Sideloaded (`SX_IOS_JAILBROKEN=0`, Default):** Audited & optimized **Titanox** (`Backend::Titanox`) — dual **ARM64 Hardware Breakpoint (`HW`, strict 6-slot CPU limit)** + **NX Page-Fault (`Page`, 0 HW slots)** Mach exception engine requiring **zero entitlements, zero JIT, and zero `.text` writes**!
> - **Always-On Core Components (Even When `SX_ENABLE_HOOKS=0`):** [[VTableHook]] and [[Memory Patch|Sx::Memory::Patch]] live in `SxIL2CPP_Core` (`core.h` / `hooks.h`), enabling zero-`.text`-patch IL2CPP hooking and atomic data/code patching with zero third-party hooking library dependencies.
> - **Unity 2018 – Unity 6 (6000+) & ARM64e PAC:** [[VTableHook]] dynamically probes `MethodInfo::virtualMethodPointer` (Unity 2021.2+/IL2CPP v29+) and `Il2CppClass::vtable` / `vtable_count` offsets; [[SmartRouter & ICallHook|CallMethodOriginal]] automatically bridges Unity `<2021.2` static dummy `this` and trailing `const MethodInfo*`; every pointer write/compare uses `SX_STRIP_PAC` / `SX_SIGN_PAC_FN` on `arm64e`.

---

## `SmartRouter` Zero-Slot-First Waterfall Diagram

```mermaid
flowchart TD
    IN["SmartRouter::HookMethod(method, callback, opts)"] --> CHECK{"Target already hooked in HookHub?"}
    CHECK -- "Yes (same signature)" --> SHARE["HookHub RCU Multiplexing (0 extra slots, priority-ordered chain)"]
    CHECK -- "No" --> TIER{"Requested opts.tier?"}

    TIER -- "Auto" --> IC{"MethodImplAttributes::InternalCall?"}
    IC -- "Yes" --> T_ICALL["Tier 1: ICallHook (MethodInfo / il2cpp_add_internal_call — 0 HW slots, 0 .text patch)"]
    IC -- "No" --> VT{"Virtual or Interface method?"}
    VT -- "Yes" --> T_VTABLE["Tier 2: VTableHook + Subclass Propagation (0 HW slots, 0 .text patch)"]
    VT -- "No (Non-Virtual AOT)" --> PLAT{"Non-JB iOS (Titanox)?"}

    PLAT -- "Yes" --> FREQ{"opts.freq == Cold or OneShot?"}
    FREQ -- "Yes" --> T_PAGE["Tier 3: Titanox NX Page-Fault Engine (0 HW slots, unlimited)"]
    FREQ -- "No (Hot / Normal)" --> T_HW["Tier 4: Titanox ARM64 HW Breakpoint (consumes 1 of 6 BVR/BCR slots)"]

    PLAT -- "No (Win / Linux / Android / JB-iOS)" --> T_INLINE["Tier 5: Native Inline Hook (MinHook / Dobby / Substrate)"]

    TIER -- "ZeroSlotOnly" --> ZCHECK{"ICall -> VTable -> Non-JB iOS PageFault (else Status::Unsupported)"}
    TIER -- "Explicit ICall / VTable / PageFault / Hardware / Inline" --> EXPLICIT["Force Requested Tier (validated for platform)"]
```

---

## Subsystems in This Layer

| Note | Header | Core Types & Responsibilities | Toggle / Target |
| --- | --- | --- | --- |
| [[Hook & ScopedHook\|Hook & ScopedHook]] | `Hooking/Hook.hpp` | Low-level 4-platform hook registry (`Install`, `Enable`, `Disable`, `Remove`, `RemoveAll`, `GetTelemetry`), `ScopedHook<Ret(Args...)>`, `EngineHint`, `Backend`, `Status` | `SX_ENABLE_HOOKS` (`SxIL2CPP_Hooks`) |
| [[VTableHook\|VTableHook]] | `Hooking/VTableHook.hpp` | Zero-`.text`-patch `MethodInfo::methodPointer` + Unity 2021.2+ `virtualMethodPointer` + `Il2CppClass::vtable` + automatic subclass propagation | Always On (`SxIL2CPP_Core`) |
| [[Quiescence\|Quiescence]] | `Hooking/Quiescence.hpp` | 16x64B cache-line-striped lock-free active-detour tracker (`QuiescenceSlot`, `QuiescenceGuard`, `WaitForQuiescence`, `WaitForQuiescenceBatch`) for crash-free unhooking & DLL unload | `SxIL2CPP_Hooks` |
| [[HookHub\|HookHub]] | `Hooking/HookHub.hpp` | Zero-JIT 32-slot-per-signature compile-time stub pool, lock-free RCU priority hook chains (`HookContext<Sig>`, `ChainHandle`, `Attach`, `AttachOneShot`), 0-extra-slot target sharing | `SX_ENABLE_HOOKS` (`SxIL2CPP_Hooks`) |
| [[SmartRouter & ICallHook\|SmartRouter & ICallHook]] | `Hooking/SmartRouter.hpp` | Zero-slot-first routing engine (`SmartRouter`, `SmartHookHandle`, `SmartHookOptions`, `HookTier`, `HookFreq`, `TierBudget`), `ICallHook`, ABI-aware `CallMethodOriginal<Ret>` | `SX_ENABLE_HOOKS` (`SxIL2CPP_Hooks`) |
| [[Memory Patch\|Memory Patch]] | `Memory/Patch.hpp` | Move-only RAII atomic byte/code patcher (`Patch::Create`, `Nop`, `ReturnVoid`, `ReturnBool`, `ReturnInt`) across x64/x86/ARM64/ARM32 with exact original-perm restoration & Non-JB iOS codesign guard | Always On (`SxIL2CPP_Core`) |
| [[Titanox Non-JB iOS\|Titanox Non-JB iOS]] | `third_party/titanox/include/titanox_hook.h` | Vendored, audited ARM64 Mach exception hooking backend (`TITANOX_ENGINE_HW` + `TITANOX_ENGINE_PAGE`, `titanox::OrigFn`, 12 critical bugfixes + zero-syscall hot path) | `SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN` |

---

## Choosing the Right Hooking Primitive

| Use Case | Recommended API | Why |
| --- | --- | --- |
| Hooking any managed IL2CPP method (`Sx::Method` / `MethodInfo*`) | [[SmartRouter & ICallHook\|SmartRouter::HookMethod<Sig>]] | Automatically picks 0-slot `ICall` / `VTable` / `PageFault` before touching HW/inline slots, shares slots via `HookHub`, and handles Unity ABI + Titanox arming automatically. |
| Multiple independent features hooking the same native/managed function | [[HookHub\|HookHub::Attach<Sig>]] (or `SmartRouter::HookMethod<Sig>`) | Priority-ordered RCU chain spending **0 extra hardware/inline slots** for subscribers #2..#N, with `SkipOriginal` / `StopPropagation` and auto-detaching `AttachOneShot`. |
| Hooking a Unity frame loop or virtual method without `SX_ENABLE_HOOKS` | [[VTableHook\|Sx::Hook::VTableHook]] | Zero `.text` patches, zero dependencies, automatic subclass propagation, works in `SxIL2CPP_Core`. |
| Simple single-owner native C/C++ function hook (e.g., DX11 `Present`, engine C++ export) | [[Hook & ScopedHook\|ScopedHook<Ret(Args...)>]] | Type-safe RAII wrapper with `Original(args...)`, shared atomic trampoline slot, `QuiescenceGuard`, and automatic Titanox `ArmOriginalCall`. |
| Patching a constant, NOPing an anti-cheat check, or forcing `return true`/`false`/`int` | [[Memory Patch\|Sx::Memory::Patch]] | Atomic `<= 8B` `std::atomic_ref` writes + exact OS protection restore + cross-arch opcode generation (note: returns `CodesignForbidden` on jailed iOS `.text` pages—use `SmartRouter` instead). |

---

## Pitfalls & Best Practices

> [!caution] Never Route Arbitrary Non-Virtual AOT Methods to `VTableHook` Unless You Know They Go Through `il2cpp_runtime_invoke`
> In IL2CPP AOT builds, direct C#-to-C# calls to non-virtual methods are compiled into direct machine `CALL`/`BL` instructions that bypass `MethodInfo::methodPointer`. `SmartRouter` therefore **never** auto-routes non-virtual non-ICall methods to `VTableHook`! Only force `HookTier::VTable` on non-virtual methods that are guaranteed to be dispatched by Unity's native engine via `il2cpp_runtime_invoke` (such as `MonoBehaviour.Update`, `Start`, `Awake`, or `UnitySynchronizationContext.ExecuteTasks`).

> [!tip] Check `SmartRouter::BudgetSummary()` During Non-JB iOS Development
> Log `Sx::Hook::SmartRouter::BudgetSummary()` after initializing your mod to audit exact slot usage across `ICall`, `VTable`, `PageFault`, `Hardware`, `Inline`, `HookHub` sharing savings, and remaining Titanox hardware breakpoint comparators (`X/6`).

---

## Cross-References (XRefs)

- **Home & Concepts:** [[00 - Home]] · [[Non-JB iOS 6-Hook Budget Strategy]] · [[Cross-Platform Architecture]] · [[Compile-Time & Opt-In Policy]]
- **Core Foundations:** [[Platform & ABI]] · [[SafeMem]] · [[Exports]] · [[RuntimeLayout]] · [[CacheRegistry]] · [[ICall]] · [[Config & Umbrellas]]
- **Unity Consumers:** [[Lifecycle]] · [[_Unity Engine MOC]]
- **Tooling Built on Hooking:** [[Tracer & Perfetto]] · [[Watch & FieldWatcher]] · [[CrashGuard]] · [[DevBridge]]
- **Recipes:** [[Recipe - Non-JB iOS Mod Under 6-Hook Limit]] · [[Recipe - Non-Root Android & BlueStacks Setup]]
