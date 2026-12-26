# Hooking & Memory Patching (`Sx::Hook` & `Sx::Memory`)

`Sx::Hook` and `Sx::Memory` let you intercept IL2CPP methods, Unity internal calls, and native functions — or patch raw bytes — across Windows, Linux, Android, and iOS. They are built to avoid unload crashes and stay inside non-jailbroken iOS's 6 hardware breakpoint limit.

Include `#include "./SxIL2CPP_v2/hooks.h"` (or `#include "./SxIL2CPP_v2/include.h"`). Native hooking is controlled by `SX_ENABLE_HOOKS` (default `1` in `config.h`); `VTableHook` and `Sx::Memory::Patch` are always compiled into `Core` even when `SX_ENABLE_HOOKS == 0`.

> **See also:** [All 80 Features Index](APIReference.md) · [Platforms.md](Platforms.md) · [UnityHelpers.md](UnityHelpers.md) · [BinaryAnalysis.md](BinaryAnalysis.md) · [setup/iOS.md](setup/iOS.md)

## Feature Guides

Each hooking and patching tool below has its own short guide with quick examples. For the full catalog, see the [All 80 Features Index](APIReference.md).

| Feature Guide | Header / Component | What it covers |
| --- | --- | --- |
| [SmartRouter](features/hooking/SmartRouter.md) | `Hooking/SmartRouter.hpp` | Auto-tiered hooking for C# methods, `ICallHook`, and native addresses |
| [HookHub](features/hooking/HookHub.md) | `Hooking/HookHub.hpp` | Priority-ordered callback chains sharing 1 hook slot |
| [VTableHook](features/hooking/VTableHook.md) | `Hooking/VTableHook.hpp` | Zero-HW-slot, zero-code-patch hooks on virtual methods and messages |
| [Hook](features/hooking/Hook.md) | `Hooking/Hook.hpp` | `ScopedHook<Sig>` and named native hook registry (MinHook/Dobby/Titanox) |
| [Quiescence](features/hooking/Quiescence.md) | `Hooking/Quiescence.hpp` | Lock-free in-flight detour tracking for crash-free unhook and unload |
| [Patch](features/hooking/Patch.md) | `Memory/Patch.hpp` | Atomic RAII byte patches, NOPs, and early returns |
| [Titanox](features/hooking/Titanox.md) | `third_party/titanox/` | Non-jailbroken iOS Mach exception hook engine (HW + NX page faults) |

## Which Hook Should I Use?

| What you want to do | Use this | Non-JB iOS HW slots | Why |
| --- | --- | :---: | --- |
| Run code every frame or on scene load | [Unity::Lifecycle](features/unity/Lifecycle.md) ([UnityHelpers.md](UnityHelpers.md)) | `0` | Uses VTable hooks automatically |
| Hook almost any C# method or ICall | [SmartRouter](features/hooking/SmartRouter.md) (`Hooking/SmartRouter.hpp`) | `0` if virtual/ICall/cold, `1` if hot AOT | Picks the cheapest safe tier + shares slots |
| Hook a virtual C# method directly | [VTableHook](features/hooking/VTableHook.md) (`Hooking/VTableHook.hpp`) | `0` | Swaps pointer slots only, zero `.text` writes |
| Hook a Unity internal call by name | [`ICallHook`](features/hooking/SmartRouter.md) (`Hooking/SmartRouter.hpp`) | `0` (tries `il2cpp_add_internal_call` first) | Swaps `MethodInfo` or ICall table entry |
| Share one target across multiple features | [HookHub](features/hooking/HookHub.md) (`Hooking/HookHub.hpp`) | `1` total (`0` per extra subscriber) | Priority-ordered callback chain |
| Hook one native function (`Present`, etc.) | [`ScopedHook<Sig>`](features/hooking/Hook.md) (`Hooking/Hook.hpp`) | `1` | Simple RAII native hook + safe `Original()` |
| Force a tiny constant return or NOP | [Sx::Memory::Patch](features/hooking/Patch.md) (`Memory/Patch.hpp`) | N/A (data pages only) | Fastest byte/instruction patch with auto-revert |

## Platform Backends

| Platform | Config | `ActiveBackend()` | `MaxHooks()` | Notes |
| --- | --- | --- | :---: | --- |
| Windows (`x64`/`x86`) | Default | `Backend::MinHook` | Unlimited | Vendored static MinHook |
| Linux & Android (Root, Non-Root, BlueStacks) | Default | `Backend::Dobby` | Unlimited | Vendored Dobby; works without root on Android |
| iOS Jailbroken (`arm64`/`arm64e`) | `SX_IOS_JAILBROKEN=1` | `Backend::Dobby` or `Substrate` | Unlimited | Set `SX_IOS_USE_SUBSTRATE=1` for ElleKit/Substrate |
| iOS Non-Jailbroken (`arm64`/`arm64e`) | `SX_IOS_JAILBROKEN=0` | `Backend::Titanox` | `6` HW slots | HW breakpoints (6) + NX page faults (0 HW slots) |

---

## 1. Automatic Tiered Hooking: `SmartRouter` & `ICallHook` (`Hooking/SmartRouter.hpp`)

`SmartRouter` is the recommended hook API for IL2CPP methods, ICalls, and native addresses. Under `HookTier::Auto`, it picks the cheapest safe hook tier (`ICall` → `VTable` → `PageFault` on cold Non-JB iOS → `Hardware`/`Inline`) and automatically reuses existing `HookHub` slots. → Full guide: [SmartRouter](features/hooking/SmartRouter.md)

| API | What it does |
| --- | --- |
| `SmartRouter::HookMethod<Sig>(method, cb, userData, opts)` | Hooks an `Sx::Method` or `MethodInfo*` using a `HookHub` callback |
| `SmartRouter::HookMethodDirect<Sig>(method, detourFn, opts)` | Hooks with a plain `Ret(*)(Args...)` function while still sharing `HookHub` slots |
| `SmartRouter::InstallICall<Sig>(icallName, cb, userData, opts)` | Hooks a Unity internal call by name (tries 0-slot `il2cpp_add_internal_call` first under default `Auto`) |
| `SmartRouter::Install<Sig>(addr, cb, userData, opts)` | Hooks a raw native function pointer through the tier waterfall |
| `SmartHookHandle::InstallMethod` / `InstallMethodDirect` / `InstallICall` / `Install` | Race-free in-place install overloads that pre-publish target/original before activating |
| `SmartRouter::ResolveTier(method, opts)` / `GetBudget()` / `BudgetSummary()` | Predicts chosen tier and inspects active slots across all tiers |
| `SmartHookHandle::CallOriginal<Ret>(args...)` / `CallMethodOriginal<Ret>(h, args...)` | Calls original safely (handles trailing `MethodInfo*`, Unity `<2021.2` static dummy `this`, PAC signing, and iOS Titanox) |
| `ICallHook` (`Install`, `Restore`, `CallOriginal<Fn>()`, `LastStatus`, `NeedsTitanoxArm`) | Move-only RAII hooker dedicated to IL2CPP internal calls (`CallOriginal<Fn>` is always Titanox-safe) |

**Must know:**

- `SmartHookOptions` fields: `tier` (`Auto`, `ZeroSlotOnly`, `ICall`, `VTable`, `PageFault`, `Hardware`, `Inline`), `freq` (`Hot`, `Normal`, `Cold`, `OneShot`), `propagateSubclasses = true`, `priority = 0`.
- `SmartRouter` never routes a non-virtual AOT C# method to `VTable` automatically, because direct C#-to-C# calls skip `MethodInfo`. Only force `HookTier::VTable` for Unity-invoked messages like `Update` or `Start`.
- Use `HookFreq::Cold` or `HookFreq::OneShot` for rare functions (like login or level load) — on Non-JB iOS they automatically use `PageFault` (`0` HW slots). `HookFreq::OneShot` auto-unhooks after its first hit on **typed `HookHub`-backed overloads** (`HookMethod<Sig>`, `HookMethodDirect<Sig>`, `InstallICall<Sig>`, `Install<Sig>`), not raw `void*` `SmartRouter` overloads.

```cpp
#include "./SxIL2CPP_v2/hooks.h"

using DmgSig = void(Il2CppObject*, float, const MethodInfo*);
static Sx::Hook::SmartHookHandle g_dmgHook;

void HookTakeDamage(Sx::Method takeDamage) {
    using namespace Sx::Hook;
    g_dmgHook = SmartRouter::HookMethod<DmgSig>(
        takeDamage,
        [](HookContext<DmgSig>& ctx, Il2CppObject* self, float dmg, const MethodInfo* mi) {
            ctx.SkipOriginal();
            ctx.Original(self, dmg * 0.25f, mi); // Safe on all platforms including Non-JB iOS
        },
        nullptr,
        SmartHookOptions{ .tier = HookTier::Auto, .freq = HookFreq::Normal });
}
```

```cpp
static Sx::Hook::ICallHook g_timeIcall;

// Always use CallOriginal<Fn>() — safe on Non-JB iOS even if il2cpp_add_internal_call
// is absent and ICallHook falls back to Mode::NativeHook (Titanox)!
float DetourTimeScale() { return g_timeIcall.CallOriginal<float()>() * 1.5f; }

void HookTimeScale() {
    g_timeIcall.Install("UnityEngine.Time::get_timeScale", reinterpret_cast<void*>(&DetourTimeScale),
                        Sx::Hook::EngineHint::Auto, /*zeroSlotOnly=*/true);
}
```

---

## 2. Shared Priority Chains: `HookHub` (`Hooking/HookHub.hpp`)

`HookHub` lets multiple independent features hook the same function while spending only **1** native/Titanox hook slot total. Use it when two modules both need to inspect or override the same target in priority order. → Full guide: [HookHub](features/hooking/HookHub.md)

| API | What it does |
| --- | --- |
| `HookHub::Attach<Sig>(target, priority, cb, userData, opts)` | Adds a subscriber (lower `priority` runs first); returns move-only `ChainHandle` |
| `HookHub::AttachOneShot<Sig>(target, priority, cb, userData, opts)` | Fires once and auto-detaches cleanly |
| `HookContext::Original(args...)` / `SkipOriginal([val])` / `SetReturnValue(val)` | Calls original (Titanox-safe), skips default original call, or overrides return value (with or without skipping original) |
| `HookContext::StopPropagation()` / `UserDataAs<T>()` / `Target()` | Stops lower-priority callbacks and reads per-subscriber context |
| `HookHub::ActiveTargetCount()` / `SlotsSaved()` / `Shutdown()` | Slot-sharing stats and full teardown (auto-called on `Sx::Shutdown()`) |

**Must know:**

- Uses a compile-time pool of 32 static stubs per unique C++ signature (zero runtime JIT — safe on Apple W^X and `arm64e` PAC).
- All subscribers on the same target must use the exact same C++ signature. Removing the last `ChainHandle` unhooks the target automatically.

```cpp
using SpreadSig = float(Il2CppObject*, float, const MethodInfo*);
static Sx::Hook::ChainHandle g_zeroSpread;
static Sx::Hook::ChainHandle g_logSpread;

void AttachSpreadChain(void* targetFn) {
    using namespace Sx::Hook;
    g_zeroSpread = HookHub::Attach<SpreadSig>(targetFn, /*priority=*/10,
        [](HookContext<SpreadSig>& ctx, Il2CppObject*, float, const MethodInfo*) {
            ctx.SkipOriginal(0.0f);
        });
    g_logSpread = HookHub::Attach<SpreadSig>(targetFn, /*priority=*/20,
        [](HookContext<SpreadSig>& ctx, Il2CppObject*, float base, const MethodInfo*) {
            SX_LOG_INFO("Aim", "base=%.2f skipped=%d", base, ctx.IsSkipped() ? 1 : 0);
        }); // Spends 0 extra slots!
}
```

---

## 3. Zero-Code-Patch Hooks: `VTableHook` (`Hooking/VTableHook.hpp`)

`VTableHook` swaps writable function pointers inside `MethodInfo` and `Il2CppClass` vtables without touching executable `.text` memory. Use it for virtual methods, interface methods, or Unity messages when you want guaranteed **0 HW slots** and zero code patches. → Full guide: [VTableHook](features/hooking/VTableHook.md)

| API | What it does |
| --- | --- |
| `Install(method, detour)` | Swaps `MethodInfo::methodPointer` (and Unity 2021.2+ `virtualMethodPointer`) |
| `Install(klass, method, detour, propagateSubclasses = true)` | Also patches matching class vtable slots and inherited (non-overridden) slots on initialized derived classes |
| `Install(instance, virtualMethod, detour, propagateSubclasses = true)` | Resolves the concrete override on `instance` and installs |
| `Restore()` / `Original<FnPtr>()` / `IsInstalled()` | Restores every patched slot atomically (also runs in destructor) |

**Must know:**

- Always available inside `Core` even when `SX_ENABLE_HOOKS == 0`.
- Does not catch direct non-virtual AOT C#-to-C# calls; use `SmartRouter` for those.

```cpp
static Sx::Hook::VTableHook g_virtHook;

void DetourDie(Il2CppObject* self, const MethodInfo* mi) {
    SX_LOG_INFO("Game", "Blocked Die()");
    // Or forward: g_virtHook.Original<void(*)(Il2CppObject*, const MethodInfo*)>()(self, mi);
}

void HookVirtualDie(Sx::Class enemyCls, Sx::Method dieMethod) {
    g_virtHook.Install(enemyCls.Raw(), dieMethod.Raw(), reinterpret_cast<void*>(&DetourDie), true);
}
```

---

## 4. Direct Native Hooks & Safe Unhooking (`Hooking/Hook.hpp` & `Hooking/Quiescence.hpp`)

`Hook.hpp` provides `ScopedHook<Ret(Args...)>` and the low-level `Sx::Hook::Install/Remove` registry for single-owner native hooks (like `Present` or `eglSwapBuffers`). `Quiescence.hpp` tracks threads currently inside a detour with lock-free per-thread counters so unhooking or unloading a DLL waits until every thread exits cleanly. → Full guides: [Hook](features/hooking/Hook.md) · [Quiescence](features/hooking/Quiescence.md)

| API | What it does |
| --- | --- |
| `ScopedHook<Ret(Args...)>` (`InstallHook`, `Reset`, `Original`, `EnterQuiescence`) | Move-only RAII native hook with safe trampoline + iOS Titanox original calls |
| `Hook::Install`, `Enable`, `Disable`, `Remove`, `RemoveAll`, `ListHooks` | Named native hook registry (`Disable` returns `Status::Unsupported` on Substrate) |
| `CallOriginal<Fn>(target, origFn, args...)` / `OriginalCallGuard` | Portable Titanox-safe original invoker and token-based RAII pass-through guard |
| `ActiveBackend()`, `MaxHooks()`, `ActiveHookCount()`, `GetTelemetry()` | Runtime backend info and `HookTelemetry` exception stats (including `lastForeignPc`) |
| `QuiescenceSlot`, `QuiescenceGuard`, `WaitForQuiescence`, `WaitForQuiescenceBatch` | Lock-free in-flight detour tracking and timeout drain (default `2000` ms) |

**Must know:**

- Put `auto q = g_hook.EnterQuiescence();` as the **first line** of every manual `ScopedHook` detour (`SmartRouter` and `HookHub` do this automatically). Self-unhooking inside your own detour will not deadlock.
- On Non-JB iOS, **always** call `g_hook.Original(args...)` or `Sx::Hook::CallOriginal<Fn>(target, origFn, args...)` — never invoke raw `*origOut`, `Hook::Original()`, or `g_hook.OriginalFn()` directly, because calling the raw pointer re-triggers the Titanox breakpoint/page fault in an infinite loop.

```cpp
using SwapFn = int(void*, void*);
static Sx::Hook::ScopedHook<SwapFn> g_swapHook;

int DetourSwap(void* dpy, void* surf) {
    auto q = g_swapHook.EnterQuiescence(); // Prevents crash if unhooked/unloaded mid-call
    return g_swapHook.Original(dpy, surf); // Safe on MinHook, Dobby, Substrate & Titanox
}

void HookSwap(void* eglSwapBuffersAddr) {
    g_swapHook.InstallHook("eglSwapBuffers", eglSwapBuffersAddr, reinterpret_cast<void*>(&DetourSwap));
}
```

---

## 5. Atomic Memory Patching (`Memory/Patch.hpp`)

`Sx::Memory::Patch` is a move-only RAII byte/code patcher (always compiled in `Core`) that saves original bytes, patches atomically when `<= 8` bytes, flushes the CPU instruction cache, and restores exact original OS page permissions. Use it for small one-line patches like forcing a function to return early or NOPing a check. → Full guide: [Patch](features/hooking/Patch.md)

| API | What it does |
| --- | --- |
| `Patch::Create(addr, bytes, autoEnable = true)` | Patches arbitrary bytes and saves originals |
| `Patch::Nop(addr, byteCount, autoEnable = true)` | Writes arch-correct NOPs (`x86`/`x64` `0x90`, `ARM64`/`ARM32` 4-byte NOPs) |
| `Patch::ReturnVoid(addr)` / `ReturnBool(addr, val)` / `ReturnInt(addr, val)` | Emits arch-accurate early return machine code (`x64`/`x86`/`ARM64`/`ARM32`) |
| `Enable()` / `Disable()` / `IsActive()` / `LastStatus()` | Re-applies or restores exact original bytes (auto-reverts in destructor) |

**Must know:**

- On **Non-JB iOS**, executable `.text` pages cannot be written — `Patch` detects this and cleanly returns `PatchStatus::CodesignForbidden` instead of crashing (data pages still work). Fall back to `SmartRouter` for code on Non-JB iOS.

```cpp
static Sx::Memory::Patch         g_staminaPatch;
static Sx::Hook::SmartHookHandle g_staminaHook;

void DisableStaminaCost(Sx::Method consumeStamina) {
    void* addr = reinterpret_cast<void*>(consumeStamina.MethodPointer());
    g_staminaPatch = Sx::Memory::Patch::ReturnVoid(addr, true);
    if (g_staminaPatch.LastStatus() == Sx::Memory::PatchStatus::CodesignForbidden) {
        using Sig = void(Il2CppObject*, float, const MethodInfo*);
        g_staminaHook = Sx::Hook::SmartRouter::HookMethod<Sig>(consumeStamina,
            [](Sx::Hook::HookContext<Sig>& ctx, Il2CppObject*, float, const MethodInfo*) { ctx.SkipOriginal(); });
    }
}
```

---

## 6. Non-Jailbroken iOS Titanox Engine (`third_party/titanox/`)

On stock sideloaded iOS (`SX_IOS_JAILBROKEN == 0`), Apple forbids writing executable code. SxIL2CPP bundles an audited **Titanox** Mach exception engine (`third_party/titanox/include/hook.h`, `titanox_orig.h`, `titanox_hook.h`) that hooks ARM64 functions with zero JIT, zero entitlements, and zero `.text` writes. → Full guide: [Titanox](features/hooking/Titanox.md)

| Engine | Capacity | When to use |
| --- | --- | --- |
| `TITANOX_ENGINE_HW` (`EngineHint::Hardware`) | **6** typical Apple Silicon HW slots (`titanox::MaxHooks()`) | Fast hot-path hooks on non-virtual AOT functions |
| `TITANOX_ENGINE_PAGE` (`EngineHint::Page`) | **0 HW slots** (up to **256** combined hooks, `titanox::MaxTotalHooks()`) | **Cold pages only** (strips page execute, single-steps neighbor instructions on that 16 KB page) |

**Must know:**

- **Budget your 6 HW slots:** Use `Unity::Lifecycle`, `VTableHook`, `ICallHook`, `EngineHint::Page`, and `HookHub` sharing first so you stay well under 6 HW slots.
- **Cold-page / 16 KB RX-window & LL/SC notes:** Only place `TITANOX_ENGINE_PAGE` hooks on **cold** pages — while another thread steps an unrelated instruction on the same 16 KB page, the page briefly opens `RX` so concurrent calls to your target can bypass the hook. Functions starting with ARMv8-A exclusive loads (`LDXR`/`LDAXR`/`LDXP`/`LDAXP`) are rejected with `TITANOX_ERR_LLSC_PROLOGUE`.
- **Safe original call & diagnostics:** Because Titanox never builds an executable trampoline, calling the original arms a token-based per-thread one-shot single-step first. Prefer `SmartRouter`, `HookHub`, `ScopedHook`, or `Sx::Hook::CallOriginal<Fn>` — if calling Titanox directly (`#include "titanox_hook.h"` works directly in both CMake and Theos), use `titanox::OrigFn<R(Args...)>`, `titanox::OrigGuard`, or `TITANOX_CALL_ORIG*`, check `titanox::LastError()` and `titanox::Stats().last_foreign_pc`, and call `titanox::Shutdown()` on teardown.

```cpp
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
#include "titanox_hook.h"

static titanox::OrigFn<int(int)> g_origCalc;
int MyCalc(int x) { return g_origCalc(x) + 1; } // Evaluates args BEFORE arming OrigGuard

void DirectTitanoxExample(void* target) {
    // Pre-publishes PAC-signed g_origCalc.Target BEFORE arming the hook across threads:
    if (titanox::InstallHook(target, reinterpret_cast<void*>(&MyCalc), &g_origCalc.Target, TITANOX_ENGINE_PAGE)) {
        auto st = titanox::Stats();
        SX_LOG_INFO("iOS", "Hooks=%d/%zu, HW=%d/%d, lastForeignPc=0x%llx",
                    titanox::ActiveHookCount(), titanox::MaxTotalHooks(),
                    titanox::ActiveHwHookCount(), titanox::MaxHooks(),
                    static_cast<unsigned long long>(st.last_foreign_pc));
    }
}
#endif
```

**Summary of SxIL2CPP fixes in `third_party/titanox/CHANGES.md`:**

- **No port leaks, deadlocks, or watchpoint clobbers:** Fixed Mach port `urefs` leaks, excluded the exception thread, added `task_swap_exception_ports` chaining (LLDB/crash reporters), preserved `__wvr`/`__wcr` hardware watchpoints, and guarded against `arm64e` FPAC traps (`ptrauth_strip`).
- **Safe single-stepping & HW/PAGE co-location:** Added token-based `OrigGuard` (`arm_stack[8]`), unhook tombstones, orthogonal HW + PAGE state on shared 16 KB pages, LL/SC prologue rejection, `titanox_shutdown()`, and strict fault checks so IL2CPP `NullReferenceException`s are never swallowed.
- **Fast, portable & tested:** Zero-syscall HW hot path, `os_unfair_lock`, `<mach/mach.h>` only (no `<mach/mach_vm.h>`), zero Foundation/ObjC dependencies, and standalone host Mach-mock unit test coverage (`tests/TestTitanox.cpp`).
