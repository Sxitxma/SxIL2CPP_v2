---
title: Recipe — Non-JB iOS Mod Under 6-Hook Limit
tags:
  - recipe
  - ios
  - non-jb
  - titanox
  - 6-hook-limit
  - smart-router
  - zero-hw-slot
aliases:
  - Non-JB iOS Mod Under 6-Hook Limit
  - Recipe Non-JB iOS
layer: recipes
header: include.h, hooks.h
namespace: Sx::Hook, Sx::Unity, Sx::System, Sx::Tracer
toggle: SX_IOS_JAILBROKEN=0 (default on iOS)
platforms:
  - ios
---

# Recipe — Non-JB iOS Mod Under 6-Hook Limit

## Goal

On **non-jailbroken (sideloaded / jailed) iOS**, Apple's W^X and codesigning enforcement forbids modifying executable `__TEXT` pages. **SxIL2CPP_v2** therefore uses its audited **Titanox** backend (`SX_IOS_JAILBROKEN=0`), where ARM64 hardware breakpoints (`__bvr`/`__bcr`) impose a strict **6-slot maximum** (`Sx::Hook::MaxHooks() == 6`).

Naively installing inline/HW hooks on every feature runs out of slots immediately. This recipe shows how to build a **rich, multi-feature Non-JB iOS mod (20+ hooks, frame loop, UI events, telemetry, and method profiling) while consuming only 1–2 of your 6 hardware slots!**

```mermaid
flowchart TD
    Req["Hook / Interception Need"] --> Q1{"Frame / Scene Loop?"}
    Q1 -->|"Yes"| Life["Unity::Lifecycle::Start()<br/>0 HW Slots (ExecuteTasks VTable)"]
    Q1 -->|"No"| Q2{"C# Event or UnityEvent?"}
    Q2 -->|"Yes"| Ev["ManagedCallback + EventSubscription<br/>0 HW Slots (Zero-JIT Closure)"]
    Q2 -->|"No"| Q3{"InternalCall or Virtual Method?"}
    Q3 -->|"Yes"| SR1["SmartRouter::HookMethod / InstallICall<br/>Tier: ICall / VTable -> 0 HW Slots!"]
    Q3 -->|"No"| Q4{"Cold or One-Shot Target?"}
    Q4 -->|"Yes"| SR2["SmartRouter (HookFreq::Cold / OneShot)<br/>Tier: PageFault (Titanox Page) -> 0 HW Slots!"]
    Q4 -->|"No (Hot Non-Virtual)"| SR3["SmartRouter + HookHub Sharing<br/>Tier: Hardware -> 1 Shared Slot for N Features!"]
```

---

## Step 1 — Theos `Makefile` Configuration (`SX_IOS_JAILBROKEN=0`)

Use `build/SxIL2CPP_v2.theos.mk` with zero Objective-C overhead required by SxIL2CPP_v2:

```makefile
TARGET := iphone:clang:latest:14.0
ARCHS  := arm64

include $(THEOS)/makefiles/common.mk

TWEAK_NAME := MyJailedUnityMod

# MUST be configured BEFORE including SxIL2CPP_v2.theos.mk
SX_IOS_JAILBROKEN    ?= 0   # 0 = Non-JB Titanox (6 HW slots + Page engine)
SX_IOS_USE_SUBSTRATE ?= 0
SX_ENABLE_DUMPER     ?= 1
SX_ENABLE_PROFILES   ?= 1
SX_ENABLE_CRASHGUARD ?= 1
SX_ENABLE_TRACER     ?= 0   # Enable during profiling (0 HW slots!)
SX_ENABLE_DEVBRIDGE  ?= 0   # Enable in Debug builds only!

SXIL2CPP_DIR := ./SxIL2CPP_v2
include $(SXIL2CPP_DIR)/build/SxIL2CPP_v2.theos.mk

$(TWEAK_NAME)_FILES   := Tweak.mm $(SXIL2CPP_SOURCES)
$(TWEAK_NAME)_CFLAGS  := $(SXIL2CPP_CFLAGS)
$(TWEAK_NAME)_CCFLAGS := -std=c++20 $(SXIL2CPP_CCFLAGS)
$(TWEAK_NAME)_LDFLAGS := $(SXIL2CPP_LDFLAGS)

include $(THEOS_MAKE_PATH)/tweak.mk
```

---

## Step 2 — Spend **0 Hardware Slots** Everywhere Possible

### 1. Frame Loop & Scene Events → `Unity::Lifecycle` (0 HW Slots)

```cpp
#include "./SxIL2CPP_v2/include.h"

static Sx::Unity::Lifecycle::LifecycleToken g_frameTok;
static Sx::Unity::Lifecycle::LifecycleToken g_sceneTok;

void AttachZeroSlotLifecycle() {
    // Hooks UnitySynchronizationContext.ExecuteTasks() via VTableHook (0 HW slots!)
    auto mode = Sx::Unity::Lifecycle::Start();
    SX_LOG_INFO("iOS", "Lifecycle mode: %s", Sx::Unity::Lifecycle::AttachModeName(mode));

    g_frameTok = Sx::Unity::Lifecycle::OnFrame([](float dt) {
        (void)dt;
        // Per-frame ESP snapshot, menu logic, Dispatcher::Tick auto-drained!
    });

    g_sceneTok = Sx::Unity::Lifecycle::OnSceneLoaded([](std::string_view name, int loadMode) {
        SX_LOG_INFO("iOS", "Scene loaded: %.*s (mode=%d)",
                    static_cast<int>(name.size()), name.data(), loadMode);
    });
}
```

### 2. C# Events & UI Button Callbacks → `ManagedCallback` (0 HW Slots, 100% W^X / PAC Safe)

```cpp
static Sx::System::EventSubscription g_btnSub;

void HookUnityButtonZeroSlot(Sx::Object onClickUnityEvent, int* clickCounter) {
    // Zero-JIT closure via fabricated MethodInfo + static C++ trampoline!
    auto cb = Sx::System::ManagedCallback::CreateUnityAction([clickCounter]() {
        ++(*clickCounter);
        SX_LOG_INFO("iOS", "Button clicked (%d)", *clickCounter);
    });
    g_btnSub = Sx::System::EventSubscription::SubscribeUnityEvent(onClickUnityEvent, std::move(cb));
}
```

### 3. Virtual, ICall, Cold, One-Shot & Multiplexed Hot Hooks → `SmartRouter` + `HookHub`

```cpp
struct ModHooks {
    Sx::Hook::SmartHookHandle virtualUpdate;     // Tier: VTable     -> 0 HW slots!
    Sx::Hook::SmartHookHandle timeScaleICall;    // Tier: ICall      -> 0 HW slots!
    Sx::Hook::SmartHookHandle loginOneShot;      // Tier: PageFault  -> 0 HW slots! (auto-unhooks!)
    Sx::Hook::SmartHookHandle dmgModA;           // Tier: Hardware   -> Slot #1 (shared!)
    Sx::Hook::SmartHookHandle dmgLoggerB;        // Tier: Hardware   -> 0 EXTRA slots (HookHub!)
};

static ModHooks g_hooks;

void InstallBudgetedHooks(Sx::Method virtTakeDamage,
                          Sx::Method coldOnLogin,
                          Sx::Method hotCalcDamage) {
    using namespace Sx::Hook;

    // 1. Virtual method -> SmartRouter picks VTableHook (0 HW slots, propagates to subclasses!)
    g_hooks.virtualUpdate = SmartRouter::HookMethod<void(void*, float, const MethodInfo*)>(
        virtTakeDamage,
        [](HookContext<void(void*, float, const MethodInfo*)>& ctx,
           void* self, float dmg, const MethodInfo* mi) {
            ctx.Original(self, dmg * 0.25f, mi);
            ctx.SkipOriginal();
        });

    // 2. InternalCall -> 0 HW slots via il2cpp_add_internal_call / Page fallback
    SmartHookOptions icallOpts{};
    icallOpts.tier = HookTier::ZeroSlotOnly;
    g_hooks.timeScaleICall = SmartRouter::InstallICall<float()>(
        "UnityEngine.Time::get_timeScale",
        [](HookContext<float()>& ctx) {
            ctx.SkipOriginal(ctx.Original() * 1.5f);
        },
        nullptr,
        icallOpts);

    // 3. Cold / One-Shot init method -> Titanox PageFault engine (0 HW slots) + auto-unhook!
    SmartHookOptions coldOpts{};
    coldOpts.freq = HookFreq::OneShot;
    g_hooks.loginOneShot = SmartRouter::HookMethod<void(void*, const MethodInfo*)>(
        coldOnLogin,
        [](HookContext<void(void*, const MethodInfo*)>& /*ctx*/, void* /*self*/, const MethodInfo* /*mi*/) {
            SX_LOG_INFO("iOS", "Login triggered once — PageFault hook auto-detaching!");
        },
        nullptr,
        coldOpts);

    // 4. Hot non-virtual method: TWO independent features share ONE single HW slot via HookHub!
    SmartHookOptions hotA{};
    hotA.freq     = HookFreq::Hot;
    hotA.priority = 10; // runs first
    g_hooks.dmgModA = SmartRouter::HookMethod<float(void*, float, const MethodInfo*)>(
        hotCalcDamage,
        [](HookContext<float(void*, float, const MethodInfo*)>& ctx,
           void* self, float rawDmg, const MethodInfo* mi) {
            ctx.SetReturnValue(ctx.Original(self, rawDmg * 2.0f, mi));
            ctx.SkipOriginal();
        },
        nullptr,
        hotA);

    SmartHookOptions hotB{};
    hotB.freq     = HookFreq::Hot;
    hotB.priority = 5; // runs BEFORE dmgModA, costs 0 EXTRA HW slots!
    g_hooks.dmgLoggerB = SmartRouter::HookMethod<float(void*, float, const MethodInfo*)>(
        hotCalcDamage,
        [](HookContext<float(void*, float, const MethodInfo*)>& /*ctx*/,
           void* /*self*/, float rawDmg, const MethodInfo* /*mi*/) {
            SX_LOG_DEBUG("iOS", "CalcDamage raw=%.1f", rawDmg);
        },
        nullptr,
        hotB);

    // Print live slot budget report!
    const TierBudget b = SmartRouter::GetBudget();
    SX_LOG_INFO("iOS", "%s", SmartRouter::BudgetSummary().c_str());
    SX_LOG_INFO("iOS", "HW Slots Used: %zu / %zu (saved by HookHub: %zu, zero-slot hooks: %zu)",
                b.activeHwSlots, b.maxHwSlots, b.slotsSavedByHub, b.zeroSlotHooks);
}
```

---

## Step 3 — Audit Runtime Telemetry & Never Touch `__TEXT`

Check Titanox telemetry (`Sx::Hook::GetTelemetry()`) to ensure `strayBreakpoints` stays low and `activeHwHooks <= 6`.

> [!CAUTION]
> **Never Patch Executable `__TEXT` Code Pages on Non-JB iOS**
> Calling `Sx::Memory::Patch::Nop()` or `ReturnBool()` on an executable IL2CPP function when `SX_IOS_JAILBROKEN == 0` cleanly returns `PatchStatus::CodesignForbidden` rather than crashing — iOS kills any jailed process attempting unsigned `__TEXT` modification. Use `SmartRouter` (`VTable` / `ICall` / `PageFault` / `Hardware`) for code interception, and use `Memory::Patch` only on writable data pages or jailbroken (`SX_IOS_JAILBROKEN=1`) builds.

> [!WARNING]
> **Always Call Originals Through `ctx.Original(...)` or `CallMethodOriginal(...)`**
> On Non-JB iOS, calling the raw target pointer directly from inside a Titanox hardware-breakpoint detour re-triggers the breakpoint infinitely. `HookContext::Original(...)`, `ScopedHook::Original(...)`, and `SmartHookHandle::CallOriginal<Ret>(...)` automatically invoke `Detail::ArmOriginalCall(target)` *after* argument evaluation and immediately before the indirect branch so every original call passes through cleanly once.

> [!TIP]
> **Need to Profile 100 Methods on Non-JB iOS? Use `Sx::Tracer`!**
> [Sx::Tracer](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) swaps writable `MethodInfo::invoker_method` slots instead of touching `__TEXT` or HW breakpoints — giving you full Perfetto flamegraphs on jailed iOS with **0 HW slots spent**.

---

## Cross-References (XRefs)

- **Strategy & Engine Deep Dives:** [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Titanox Non-JB iOS](../06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md) · [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) · [HookHub](../06%20-%20Hooking%20&%20Memory/HookHub.md) · [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md) · [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md)
- **Zero-Slot Subsystems:** [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [Action Func & ManagedCallback](../04%20-%20System%20Types/Action%20Func%20&%20ManagedCallback.md) · [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) · [Memory Patch](../06%20-%20Hooking%20&%20Memory/Memory%20Patch.md)
- **Mobile Debugging:** [Recipe - Mobile Live Debugging with DevBridge & Watch](Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md) · [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [Paths](../02%20-%20Platform%20&%20Core/Paths.md)
- **Layer MOC:** [_Recipes MOC](_Recipes%20MOC.md)
