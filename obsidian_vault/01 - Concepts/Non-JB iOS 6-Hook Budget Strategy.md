---
title: Non-JB iOS 6-Hook Budget Strategy
tags:
  - concept
  - ios
  - non-jb
  - titanox
  - hooking
aliases:
  - iOS 6-Hook Budget
  - Titanox Strategy
  - Zero-Slot-First Hooking
layer: Concepts
header: include/SxIL2CPP/Hooking/SmartRouter.hpp
namespace: Sx::Hook
toggle: SX_ENABLE_HOOKS
platforms:
  - iOS
  - Windows
  - Linux
  - Android
---

# Non-JB iOS 6-Hook Budget Strategy

On **Non-Jailbroken (sideloaded / jailed) iOS** (`SX_IOS_JAILBROKEN == 0`), Apple's kernel enforces strict **W^X code-signing** (`CS_KILL` / AMFI): executable `__TEXT` pages cannot be remapped writable to write inline `BR X16` trampolines.

Instead, `SxIL2CPP_v2` vendors **Titanox** (`third_party/titanox/`), which hooks native functions without modifying `.text` pages using **ARM64 hardware breakpoint registers** (`DBGBVR0..5` / `DBGBCR0..5` via Mach exception handling). Because Apple Silicon exposes **at most 6 usable hardware breakpoint registers per thread**, a naive mod that installs inline hooks on 7 functions immediately hits `Status::LimitReached`!

`SxIL2CPP_v2` solves this architecturally so full-featured mods routinely intercept **20–50+ game methods while consuming 0 to 2 hardware slots**.

---

## 1. Zero-Slot-First Tier Cascade (`SmartRouter`)

When you install hooks via **`Sx::Hook::SmartRouter::HookMethod`** (see [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md)), the router automatically chooses the **cheapest safe tier** for the target method instead of blindly burning a hardware breakpoint:

```mermaid
flowchart TD
    Req["SmartRouter::HookMethod(method, cb, opts)"] --> Q1{"InternalCall method?"}
    Q1 -->|Yes| T1["Tier 1: HookTier::ICall\nMethodInfo::methodPointer / icall table\n0 HW slots!"]
    Q1 -->|No| Q2{"Virtual / Interface method?"}
    Q2 -->|Yes| T2["Tier 2: HookTier::VTable\nMethodInfo + Class & Subclass VTables\n0 HW slots!"]
    Q2 -->|No| Q3{"Non-JB iOS & Cold / OneShot?"}
    Q3 -->|Yes| T3["Tier 3: HookTier::PageFault\nTitanox NX EngineHint::Page\n0 HW slots!"]
    Q3 -->|No| T4["Tier 4: HookTier::Hardware (Non-JB iOS: 1 of 6)\nor HookTier::Inline (Win/Linux/Android/JB iOS)"]

    T1 --> Hub["Multiplexed via HookHub RCU Chain\nSubscribers #2..#N cost 0 extra slots!"]
    T2 --> Hub
    T3 --> Hub
    T4 --> Hub
```

---

## 2. The Five Weapons That Preserve Your 6 Hardware Slots

| Mechanism | HW Slots Used | Best For | Reference |
|---|---|---|---|
| **1. `HookTier::ICall` (`ICallHook`)** | **0** | Unity engine `[MethodImpl(InternalCall)]` methods (`Transform`, `Physics`, `Camera`, `Time`) — `SmartRouter::InstallICall` tries 0-slot `il2cpp_add_internal_call` first even under default `HookTier::Auto`! | [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md), [ICall](../02%20-%20Platform%20&%20Core/ICall.md) |
| **2. `HookTier::VTable` (`VTableHook`)** | **0** | Any virtual or interface method (`MonoBehaviour`, `Damageable.TakeDamage`, `ToString`, `ExecuteTasks`) — propagates across subclasses/implementers & signs `arm64e` PAC pointers automatically! | [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md), [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) |
| **3. `HookHub` Priority Chains** | **0 extra** | Multiple features hooking the **same** method — 32 static zero-JIT stubs per signature in `__TEXT`; subscribers #2..#N share the exact same underlying slot without double-counting `TierBudget`! | [HookHub](../06%20-%20Hooking%20&%20Memory/HookHub.md) |
| **4. `EngineHint::Page` (`HookTier::PageFault`)** | **0** *(256 total cap)* | Cold or one-shot non-virtual functions on **cold pages only** (login, purchase, scene init) via Titanox NX page faults (up to `TITANOX_MAX_HOOKS = 256` combined Titanox hooks) — avoid on 60 FPS hot paths! | [Titanox Non-JB iOS](../06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md), [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md) |
| **5. Zero-HW-Hook `Unity::Lifecycle`** | **0** | Per-frame callbacks (`OnFrame`), `Dispatcher::Tick()`, and scene events — uses `VTableHook` on `UnitySynchronizationContext.ExecuteTasks()`, lazy `PlayerLoop`, or `Application.onBeforeRender`! | [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md), [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) |

> [!TIP]
> **Keep Hardware Slots Strictly for Hot Non-Virtual Native Functions**
> Reserve your 6 Titanox hardware breakpoint slots exclusively for **hot, non-virtual, non-ICall C# or native C++ methods** (e.g., an obfuscated non-virtual `Weapon.Fire()` or `Recoil.Apply()` called every frame). Everything else belongs on **ICall**, **VTable**, **PageFault**, or **HookHub**.

---

## 3. Monitoring Your Budget Live (`TierBudget` & `Telemetry`)

Always inspect your hook budget during development using `SmartRouter::GetBudget()` and `Sx::Hook::GetTelemetry()`:

```cpp
#include "./SxIL2CPP_v2/include.h"

void LogIosHookBudget() {
    const Sx::Hook::TierBudget b = Sx::Hook::SmartRouter::GetBudget();
    SX_LOG_INFO("Budget",
        "SmartHooks=%zu (ZeroSlot=%zu: ICall=%zu, VTable=%zu, Page=%zu) | "
        "HW Slots=%zu/%zu (remaining=%zu) | SavedByHub=%zu",
        b.totalSmartHooks, b.zeroSlotHooks,
        b.activeICall, b.activeVTable, b.activePageFault,
        b.activeHwSlots, b.maxHwSlots, b.remainingHwSlots,
        b.slotsSavedByHub);

    const Sx::Hook::HookTelemetry t = Sx::Hook::GetTelemetry();
    SX_LOG_INFO("Titanox",
        "exceptions=%llu stray=%llu foreign=%llu lastForeignPc=0x%llx busyMs=%llu",
        (unsigned long long)t.exceptionsHandled,
        (unsigned long long)t.strayBreakpoints,
        (unsigned long long)t.foreignBreakpoints,
        (unsigned long long)t.lastForeignPc,
        (unsigned long long)t.handlerBusyMs);
}
```

---

## 4. Non-JB iOS Single-Step Safety (`OriginalCallGuard` & `CallOriginal`)

Because Titanox intercepts execution at the original function's first instruction (there is no copied inline trampoline in writable memory), calling the original function from inside your detour requires arming a thread-local tokenized one-shot single-step pass-through (`OriginalCallGuard` / `titanox_orig_arm_token`) **immediately before** the indirect call.

- **`ScopedHook::Original(...)`**, **`HookContext::Original(...)`**, **`SmartHookHandle::CallOriginal<Ret>(...)`** (`CallMethodOriginal`), **`ICallHook::CallOriginal<Fn>(...)`**, and **`Sx::Hook::CallOriginal<Fn>(target, origFn, ...)`** all evaluate arguments **first**, PAC-sign via `SX_SIGN_PAC_FN`, and guard the indirect call with token-based **`OriginalCallGuard`** — safe under nested same-target calls, C++ exceptions, and PAGE RX-window skips!
- For raw detours using `SmartHookHandle`, prefer race-free in-place **`g_hook.InstallMethod(...)` / `InstallICall(...)` / `Install(...)`** so immediate concurrent hits never observe an empty handle.
- **Never** cast `*origOut`, `Hook::Original(name)`, `ScopedHook::OriginalFn()`, or `ICallHook::Original<Fn>()` (when `NeedsTitanoxArm()` is true) to a raw function pointer and call it directly on Non-JB iOS — it will infinitely re-trigger the hook!

---

## 5. Additional Zero-Slot Tools on Non-JB iOS

- **Call Tracing (`Sx::Tracer`, `SX_ENABLE_TRACER=1`):** Swaps `MethodInfo::invoker_method` — **0 HW slots, 0 `.text` patches**! See [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md).
- **Memory Reads (`Sx::Platform::SafeMem`):** `ReadNoFault` uses `vm_read_overwrite` / `mach_vm_read_overwrite`, which **never raises a Mach exception** and therefore never collides with Titanox's Mach exception port. Titanox itself also chains saved exception ports (`task_swap_exception_ports`) and preserves `__wvr`/`__wcr` hardware watchpoints (`g_owned_hw_mask`). See [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md).
- **Jailbroken Switch:** When building for jailbroken devices (ElleKit / Dopamine / Palera1n), set `SX_IOS_JAILBROKEN 1` (and optionally `SX_IOS_USE_SUBSTRATE 1`; if `0`, pass `SX_DOBBY_LIB` in Theos) in `config.h` / `Makefile` to unlock unlimited Dobby/Substrate inline hooks while keeping the exact same `SmartRouter` code!

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Use `EngineHint::Page` / `HookTier::PageFault` on Hot Per-Frame Functions**
> NX page-fault hooking unprotects/reprotects an entire 16 KB iOS memory page on every hit — including every **unrelated** function sharing that same 16 KB page — and briefly opens a process-wide `RX` window while another thread steps a neighbor instruction (during which concurrent hits to your hooked function can bypass the hook). Use `HookFreq::Cold` / `HookTier::PageFault` strictly on **cold pages** (startup, shop purchases, matchmaking). Also note ARMv8-A LL/SC prologues (`LDXR`/`LDAXR`/`LDXP`/`LDAXP`) cannot be single-stepped and fail cleanly (`TITANOX_ERR_LLSC_PROLOGUE`).

> [!TIP]
> **Enforce Zero-Slot Hooks Explicitly Where Required**
> Pass `SmartHookOptions{ .tier = HookTier::ZeroSlotOnly }` if you want a hook to **fail cleanly** rather than ever consuming one of your 6 precious hardware breakpoint slots.

---

## Cross-References (XRefs)

- **Hooking Stack:** [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) · [HookHub](../06%20-%20Hooking%20&%20Memory/HookHub.md) · [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md) · [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md) · [Titanox Non-JB iOS](../06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md) · [Quiescence](../06%20-%20Hooking%20&%20Memory/Quiescence.md)
- **Zero-Slot Engine & Diagnostics:** [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [ICall](../02%20-%20Platform%20&%20Core/ICall.md) · [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) · [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md)
- **End-to-End Blueprint:** [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
