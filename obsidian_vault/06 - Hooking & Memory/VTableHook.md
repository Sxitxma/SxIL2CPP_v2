---
title: "VTableHook"
tags:
  - sxil2cpp
  - hooking
  - vtable
  - zero-hw-slot
  - pac
aliases:
  - VTableHook
  - Sx::Hook::VTableHook
  - VTableHook.hpp
layer: "06 - Hooking & Memory"
header: "include/SxIL2CPP/Hooking/VTableHook.hpp"
namespace: "Sx::Hook"
toggle: "Always On (SxIL2CPP_Core — Zero Third-Party Hook Deps)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `Sx::Hook::VTableHook` (Zero-`.text`-Patch Metadata & VTable Hooker)

> [!NOTE]
> **Plain-English Overview**
> `Sx::Hook::VTableHook` hooks managed IL2CPP methods **without ever modifying executable `.text` code pages** and **without needing MinHook, Dobby, Substrate, or Titanox**. Instead, it atomically swaps writable function pointer slots inside IL2CPP's heap metadata:
> 1. `MethodInfo::methodPointer` (slot `[0]`),
> 2. Unity 2021.2+ `MethodInfo::virtualMethodPointer` (slot `[1]`, auto-probed), and
> 3. Matching `VirtualInvokeData::methodPtr` slot(s) inside `Il2CppClass::vtable[]` — **automatically propagating to all initialized derived subclasses** via `il2cpp_class_for_each`!
>
> On destruction or `Restore()`, every single patched pointer slot is atomically restored via `AtomicStorePtr` (`std::atomic_ref<void*>::store(..., std::memory_order_release)` when `__cpp_lib_atomic_ref >= 201806L`, with a Clang/GCC `__atomic_store_n(..., __ATOMIC_RELEASE)` fallback for Apple Clang 14–18 / `iPhoneOS16.5.sdk` `libc++`!).

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Unity 2018 – Unity 6 (6000+) Zero-Hardcoded-Offsets Probing:**
>   - **`MethodInfo` Layout Detection:** Inspects the first 5 pointer words via [SafeMem::ReadNoFault](../02%20-%20Platform%20&%20Core/SafeMem.md) and cross-checks `il2cpp_method_get_name` and `il2cpp_method_get_declaring_type` against slots `[2]/[3]` (Unity `< 2021.2` / IL2CPP `<= v27`) vs. slots `[3]/[4]` (Unity `>= 2021.2` / IL2CPP `v29+`, where slot `[1]` is `virtualMethodPointer`). Both slots are patched and restored cleanly on Unity 2021.2–6000+!
>   - **Bounded `Il2CppClass::vtable` & `vtable_count` Probing:** Probes `System.Object`'s virtual methods (`Equals`, `GetHashCode`, `ToString`, `Finalize`) within tight arch-aware bounds (`[4*ptr, 48*ptr]`) and cross-validates `uint16_t vtable_count` against `System.Object` + larger corlib classes (`System.String`, `Exception`, `Type`) so it **never reads past an `Il2CppClass` allocation**. Registered with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) to reset cleanly on `Sx::Shutdown()`.
>   - **Interface, Abstract & Safe Non-Overridden Subclass Propagation:** The 4-arg `Install(klass, method, detour, propagateSubclasses)` calls `Restore()` *before* probing (making re-install on an already-active `VTableHook` safe without corrupting saved originals). Because `VTableHook` stores a single original pointer, `CollectClassVTableSlots` **only propagates `propagateSubclasses` into derived/implementing vtable slots whose normalized pre-hook `methodPtr` matches the base method's pre-hook `methodPtr`** (never hijacking distinct subclass overrides into a single-original detour), and requires null-`methodPointer` interface/abstract targets to resolve to a single shared implementation pointer across matched slots.
>   - **Zero Lazy-Init Side Effects:** Subclass propagation walks `il2cpp_class_get_parent` (up to depth 64) for classes and `il2cpp_class_is_assignable_from` for interfaces without triggering uninitialized class `.cctor`s.
> - **Apple Clang 14–18 & Non-JB iOS (`arm64e` PAC):** Guards `std::atomic_ref` on `__cpp_lib_atomic_ref >= 201806L` with `__atomic_store_n` fallback so it builds cleanly on Theos Clang 14–18 + `iPhoneOS16.5.sdk`. Consumes **0 hardware breakpoint slots**, touches **0 executable pages**, and strips/signs function pointers using `SX_STRIP_PAC` / `SX_SIGN_PAC_FN` (see [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md)).
> - **Android Non-Root & BlueStacks:** Zero `mprotect` on `.text`, zero SELinux `execmem` violations, zero root needed. Works on ARM64, ARM32, x86, and x86_64.
> - **Always-On Core Availability:** Compiled into `SxIL2CPP_Core` even when `SX_ENABLE_HOOKS=0` (used internally by [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md)!).

---

## Complete API Reference

### `Sx::Hook::VTableHook`

Move-only RAII class (`copy` deleted, `move` transfers all patched slots and resets source).

| Signature | Description |
| --- | --- |
| `constexpr VTableHook() noexcept = default` | Constructs an uninstalled hook. |
| `~VTableHook() noexcept` | Calls `Restore()`. |
| `VTableHook(VTableHook&&)` / `operator=(VTableHook&&)` | Move-only ownership transfer (assignment restores any prior patch on `*this`). |
| `bool Install(const MethodInfo* method, void* detour) noexcept` | Swaps `MethodInfo::methodPointer` (and Unity 2021.2+ `virtualMethodPointer` if present) using release-ordered atomic stores (`std::atomic_ref` / `__atomic_store_n`) and PAC signing. Best for `InternalCall`s or Unity engine messages dispatched via `il2cpp_runtime_invoke` (e.g., `ExecuteTasks`, `MonoBehaviour.Update`). |
| `bool Install(Il2CppClass* klass, const MethodInfo* method, void* detour, bool propagateSubclasses = true) noexcept` | Restores any prior patch first, swaps `MethodInfo` pointers (supports null-`methodPointer` interface/abstract methods), **and** patches all matching `VirtualInvokeData::methodPtr` slots on `klass` and (when `propagateSubclasses == true` and `il2cpp_class_for_each` is exported) every initialized subclass/implementer — including overriding `MethodInfo*` entries! |
| `bool Install(Il2CppObject* instance, const MethodInfo* virtualMethod, void* detour, bool propagateSubclasses = true) noexcept` | Resolves `instance`'s concrete `Il2CppClass*` and concrete overriding `MethodInfo*` (via `il2cpp_object_get_virtual_method`), then installs on the concrete class + its subclasses. |
| `void Restore() noexcept` | Atomically restores all extra subclass vtable slots, primary vtable slot, `virtualMethodPointer`, and `methodPointer` back to their exact original values. |
| `bool IsInstalled() const noexcept` / `explicit operator bool() const noexcept` | Returns `true` if currently installed. |
| `bool HasVTablePatch() const noexcept` | Returns `true` if at least one `Il2CppClass::vtable[]` slot was matched and patched. |
| `size_t PatchedVTableSlotCount() const noexcept` | Total number of patched `VirtualInvokeData::methodPtr` slots across `klass` + subclasses. |
| `void* OriginalPtr() const noexcept` | Returns saved original `MethodInfo::methodPointer`. |
| `void* OriginalVirtualPtr() const noexcept` | Returns saved original `virtualMethodPointer` (or `OriginalPtr()` on Unity `< 2021.2`). |
| `template <typename FnPtr> FnPtr Original() const noexcept` | Casts `SX_SIGN_PAC_FN(OriginalPtr())` to `FnPtr` (`arm64e` PAC-safe). |

---

## Real-World C++20 Examples

### 1. Hooking a Virtual Method Across an Entire Enemy Class Hierarchy (0 HW Slots)

```cpp
#include "./SxIL2CPP_v2/hooks.h"

static Sx::Hook::VTableHook g_takeDamageHook;

using TakeDamageFn = void (*)(Il2CppObject* self, float dmg, const MethodInfo* method);

void DetourTakeDamage(Il2CppObject* self, float dmg, const MethodInfo* method) {
    // Multiply outgoing player damage against all derived enemy types!
    if (auto orig = g_takeDamageHook.Original<TakeDamageFn>()) {
        orig(self, dmg * 2.5f, method);
    }
}

bool HookBaseEnemyDamage() {
    auto enemyBase = Sx::Image::AssemblyCSharp().GetClass("Game.Combat", "EnemyBase");
    auto method    = enemyBase.Method("TakeDamage", 1); // virtual method
    if (!enemyBase || !method) return false;

    // Patches EnemyBase AND all initialized subclasses (BossEnemy, SniperEnemy, etc.)!
    if (g_takeDamageHook.Install(enemyBase.Raw(), method.Raw(),
                                 reinterpret_cast<void*>(&DetourTakeDamage),
                                 /*propagateSubclasses=*/true)) {
        SX_LOG_INFO("VTable", "Patched %zu vtable slot(s) with 0 HW breakpoints!",
                    g_takeDamageHook.PatchedVTableSlotCount());
        return true;
    }
    return false;
}
```

### 2. Hooking a Concrete Instance's Overridden Virtual Method

```cpp
void HookSpecificController(Il2CppObject* liveInstance, const MethodInfo* baseVirtualMethod) {
    static Sx::Hook::VTableHook instanceHook;
    // Automatically resolves concrete override via il2cpp_object_get_virtual_method!
    instanceHook.Install(liveInstance, baseVirtualMethod, reinterpret_cast<void*>(&DetourTakeDamage));
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **When Does `VTableHook` Intercept a Call vs. Miss It?**
> - **Always intercepted:**
>   1. Virtual & interface calls (`callvirt` / `Il2CppClass::vtable[]` dispatch).
>   2. Engine-to-managed callbacks invoked through `il2cpp_runtime_invoke` (`MonoBehaviour.Update`, `FixedUpdate`, `LateUpdate`, `Start`, `Awake`, `UnitySynchronizationContext.ExecuteTasks`, `SceneManager.Internal_SceneLoaded`).
>   3. Delegate invocations and `MethodInfo::methodPointer` lookups (`InternalCall`s).
> - **NOT intercepted:** Direct C#-to-C# calls to **non-virtual** AOT methods (IL2CPP compiles those into direct `CALL`/`BL` machine instructions). For general managed methods, use [SmartRouter::HookMethod](SmartRouter%20&%20ICallHook.md), which inspects `MethodAttr::Virtual` / `kMethodImplInternalCall` and only auto-routes safe targets to `VTableHook`.

> [!CAUTION]
> **Static-Method Pre-2021.2 Dummy `this` ABI**
> When hooking a **static** `MethodInfo` directly via `VTableHook::Install(method, detour)`, remember that Unity `< 2021.2` passes an extra hidden `void* dummyThis` first parameter (`Sx::Layout().staticMethodHasDummyThis`). If you want automatic cross-version ABI handling plus HookHub multiplexing, route through [SmartRouter](SmartRouter%20&%20ICallHook.md) + `CallMethodOriginal<Ret>()`.

> [!TIP]
> **Store Original Pointer in an Atomic Before Calling `Install()` If Calling Immediately on Another Thread**
> On multi-threaded calls, a thread can enter your detour immediately after `AtomicStorePtr` runs inside `Install()`—before `Install()` returns! Capture `method->methodPointer` into an atomic beforehand (just like [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) does) or use [HookHub](HookHub.md) / [SmartRouter](SmartRouter%20&%20ICallHook.md) which pre-publish `OriginalSlot`.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Hooking & Memory MOC](_Hooking%20&%20Memory%20MOC.md)
- **Built Directly On `VTableHook`:** [SmartRouter & ICallHook](SmartRouter%20&%20ICallHook.md) · [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md)
- **Core Dependencies:** [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Class](../03%20-%20API%20&%20Reflection/Class.md) · [Method](../03%20-%20API%20&%20Reflection/Method.md)
- **Strategy & Recipes:** [Non-JB iOS 6-Hook Budget Strategy](../01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
