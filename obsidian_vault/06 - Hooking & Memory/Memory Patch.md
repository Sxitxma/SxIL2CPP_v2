---
title: "Memory Patch"
tags:
  - sxil2cpp
  - memory
  - patching
  - atomic
  - cross-arch
aliases:
  - Memory::Patch
  - Sx::Memory::Patch
  - PatchStatus
  - PatchStatusName
  - Patch.hpp
layer: "06 - Hooking & Memory"
header: "include/SxIL2CPP/Memory/Patch.hpp"
namespace: "Sx::Memory"
toggle: "Always On (SxIL2CPP_Core)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `Sx::Memory::Patch` (Atomic Cross-Architecture Memory & Code Patcher)

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Memory/Patch.hpp` provides a move-only RAII byte and instruction patcher that **captures exact original bytes** (via [SafeMem::ReadNoFault](../02%20-%20Platform%20&%20Core/SafeMem.md)), performs **tear-free atomic writes** (`std::atomic_ref` when `__cpp_lib_atomic_ref >= 201806L`, with Clang/GCC `__atomic_*` fallbacks for Apple Clang 14–18) for any patch fitting inside an aligned 1-, 2-, 4-, or 8-byte word (with CAS loops for unaligned sub-word spans), flushes the CPU instruction cache, **restores exact original OS memory permissions** (never leaving pages `RWX`!), and automatically restores the original bytes on `Disable()` or destruction.
>
> Built-in cross-architecture factories (`Nop`, `ReturnVoid`, `ReturnBool`, `ReturnInt`) emit exact native machine code for **x64, x86, ARM64, and ARM32** automatically.

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Windows (x64 / x86):** Walks `VirtualQuery` across multi-region spans, promotes executable pages to `PAGE_EXECUTE_READWRITE` and data pages to `PAGE_READWRITE`, applies atomic write, restores **exact** per-region `oldProt`, and calls `FlushInstructionCache`.
> - **Linux & Android Non-Root / BlueStacks (ARM64 / ARM32 / x86 / x86_64):** Parses `/proc/self/maps` to record the **exact original `rwx` permissions** of every covered page before `mprotect`, restores exact original permissions immediately after writing (so `r-xp` code pages never stay `rwxp`!), and calls `__builtin___clear_cache`. Works with **zero root** on physical Android devices and BlueStacks emulators.
> - **iOS Jailbroken (`SX_IOS_JAILBROKEN == 1`):** Queries Mach VM regions strictly via `<mach/mach.h>` `vm_region_64` (`0` `<mach/mach_vm.h>` dependencies, `iPhoneOS.sdk`-clean), attempts atomic Copy-on-Write scratch-page `vm_remap` (`RemapIosCowPatch`), and automatically falls back to `vm_protect(..., VM_PROT_READ | VM_PROT_WRITE | VM_PROT_COPY)` for Dopamine / ElleKit PPL environments before `sys_icache_invalidate`.
> - **iOS Non-Jailbroken / Sideloaded (`SX_IOS_JAILBROKEN == 0`):** Proactively inspects Mach VM regions and **returns `PatchStatus::CodesignForbidden` cleanly whenever `(r.curProt & VM_PROT_EXECUTE) || (r.maxProt & VM_PROT_EXECUTE) || (r.maxProt & VM_PROT_WRITE) == 0`** (even if a `TITANOX_ENGINE_PAGE` hook temporarily stripped `VM_PROT_EXECUTE` from `__TEXT`!) instead of crashing the app with `SIGBUS` / codesign kill! Writable/read-only **data pages** (e.g., `const` tables, IL2CPP metadata pointers) remain fully patchable. For executable code on Non-JB iOS, use [SmartRouter](SmartRouter%20&%20ICallHook.md) / [Titanox](Titanox%20Non-JB%20iOS.md) or [VTableHook](VTableHook.md) instead.
> - **ARM64e PAC & Alignment:** Automatically strips PAC via `SX_STRIP_PAC(addr)` and enforces 4-byte alignment & 4-byte multiple lengths for ARM64/ARM32 instruction factories (`Nop`, `ReturnVoid`, `ReturnBool`, `ReturnInt`).
> - **Always On:** Lives in `SxIL2CPP_Core` (`core.h` / `include.h`), requiring zero external hooking libraries.

---

## Complete API Reference

### `Sx::Memory::PatchStatus` & Helper

```cpp
enum class PatchStatus : uint8_t {
    Ok = 0,
    InvalidArgument,
    ProtectFailed,
    CodesignForbidden,
    AlreadyActive,
    NotActive,
};

constexpr const char* PatchStatusName(PatchStatus status) noexcept;
```

### `Sx::Memory::Patch`

Move-only RAII class (`copy` deleted; `~Patch()` automatically calls `Disable()` if active).

| Method | Description |
| --- | --- |
| `Patch() noexcept = default` / `~Patch() noexcept` | Empty construction / automatic byte restoration on destruction. |
| `Patch(Patch&&)` / `operator=(Patch&&)` | Move-only transfer (move-assignment disables any active patch on `*this` first). |
| `PatchStatus Enable() noexcept` | Applies (or re-applies) `patchedBytes_` atomically. Returns `AlreadyActive` if already enabled, `CodesignForbidden` on jailed iOS `.text`. |
| `PatchStatus Disable() noexcept` | Restores exact `originalBytes_` atomically. Returns `NotActive` if not enabled. |
| `bool IsActive() const noexcept` / `explicit operator bool() const noexcept` | Returns `true` iff the patch is currently applied in memory. |
| `bool Valid() const noexcept` | Returns `address_ != nullptr && !originalBytes_.empty()`. |
| `void* Address() const noexcept` | PAC-stripped target address. |
| `std::span<const uint8_t> OriginalBytes() const noexcept` | Exact original bytes captured before patching. |
| `std::span<const uint8_t> PatchedBytes() const noexcept` | Configured replacement byte sequence. |
| `PatchStatus LastStatus() const noexcept` | Status returned by the most recent factory / `Enable()` / `Disable()` call. |

### Cross-Architecture Patch Factories

All factories accept `bool autoEnable = true` (pass `false` to construct an armed-but-disabled `Patch` for toggle menus).

| Factory | x64 / x86 Machine Code | ARM64 Machine Code | ARM32 Machine Code |
| --- | --- | --- | --- |
| `static Patch Create(void* addr, std::span<const uint8_t> bytes, bool autoEnable = true)` | Arbitrary raw bytes | Arbitrary raw bytes | Arbitrary raw bytes |
| `static Patch Nop(void* addr, size_t byteCount, bool autoEnable = true)` | `0x90` × `byteCount` | `0xD503201F` (`NOP`) × `byteCount/4` (requires 4B align & multiple) | `0xE320F000` (`NOP`) × `byteCount/4` (requires 4B align & multiple) |
| `static Patch ReturnVoid(void* addr, bool autoEnable = true)` | `C3` (`ret`) | `D65F03C0` (`RET`) | `E12FFF1E` (`BX LR`) |
| `static Patch ReturnBool(void* addr, bool val, bool autoEnable = true)` | `true`: `B0 01 C3` (`mov al, 1; ret`)<br>`false`: `30 C0 C3` (`xor al, al; ret`) | `true`: `MOV W0, #1; RET`<br>`false`: `MOV W0, #0; RET` | `true`: `MOV R0, #1; BX LR`<br>`false`: `MOV R0, #0; BX LR` |
| `static Patch ReturnInt(void* addr, int32_t val, bool autoEnable = true)` | `B8 <imm32> C3` (`mov eax, imm32; ret`) | `MOVZ`/`MOVN` (+ `MOVK LSL #16` if needed) + `RET` | `MOV #imm8` or `MOVW` (+ `MOVT` if `hi != 0`) + `BX LR` |

---

## Real-World C++20 Examples

### 1. Toggleable Feature Patch (Windows / Android / Linux / Jailbroken iOS)

```cpp
#include "./SxIL2CPP_v2/core.h"
#include "./SxIL2CPP_v2/api.h"

struct CheatPatches {
    Sx::Memory::Patch infiniteAmmo;
    Sx::Memory::Patch unlockPremium;

    void Prepare() {
        auto weaponCls = Sx::Image::AssemblyCSharp().GetClass("Game", "Weapon");
        auto storeCls  = Sx::Image::AssemblyCSharp().GetClass("Game", "StoreManager");

        // Build disabled patches ready for ImGui checkbox toggles
        if (auto m = weaponCls.Method("ConsumeAmmo", 1); m && m.MethodPointer()) {
            infiniteAmmo = Sx::Memory::Patch::ReturnVoid(
                reinterpret_cast<void*>(m.MethodPointer()), /*autoEnable=*/false);
        }
        if (auto m = storeCls.Method("HasPremiumPass", 0); m && m.MethodPointer()) {
            unlockPremium = Sx::Memory::Patch::ReturnBool(
                reinterpret_cast<void*>(m.MethodPointer()), true, /*autoEnable=*/false);
        }
    }

    void SetInfiniteAmmo(bool on) {
        auto st = on ? infiniteAmmo.Enable() : infiniteAmmo.Disable();
        if (st == Sx::Memory::PatchStatus::CodesignForbidden) {
            SX_LOG_WARN("Patch", "Non-JB iOS forbids .text patching — use SmartRouter instead!");
        }
    }
};
```

### 2. Graceful Cross-Platform Pattern: `Patch` on RWX Platforms, `SmartRouter` on Non-JB iOS

```cpp
void ForceUnlimitedStamina(const Sx::Method& drainMethod) {
#if SX_PLATFORM_IOS && !SX_IOS_JAILBROKEN
    // Zero .text writes on jailed iOS!
    using DrainSig = void(Il2CppObject*, float, const MethodInfo*);
    static auto h = Sx::Hook::SmartRouter::HookMethod<DrainSig>(
        drainMethod,
        [](Sx::Hook::HookContext<DrainSig>& ctx, Il2CppObject*, float, const MethodInfo*) {
            ctx.SkipOriginal();
        });
#else
    static auto p = Sx::Memory::Patch::ReturnVoid(
        reinterpret_cast<void*>(drainMethod.MethodPointer()));
#endif
}
```

---

## Pitfalls & Best Practices

> [!CAUTION]
> **Never Assume `Patch::ReturnVoid` / `ReturnBool` Succeeds on Non-JB iOS `.text`**
> Always check `patch.IsActive()` or `patch.LastStatus()`. On Non-JB iOS (`SX_IOS_JAILBROKEN == 0`), patching executable instructions intentionally returns `PatchStatus::CodesignForbidden` to prevent a fatal Darwin kernel codesign kill. Use [SmartRouter](SmartRouter%20&%20ICallHook.md) or [VTableHook](VTableHook.md) for code redirection on jailed iOS!

> [!WARNING]
> **Mind Patch Length vs. Target Function Size**
> `Patch::ReturnInt` emits up to **12 bytes** on ARM64/ARM32 (3 instructions) and **6 bytes** on x64/x86. Make sure the target function body is at least that long (especially for tiny 4-byte getter stubs) so you don't overwrite the start of the adjacent function.

> [!TIP]
> **Tear-Free Atomicity Applies Up to 8 Bytes**
> On ARM64, `ReturnVoid` (4B) and `ReturnBool` (8B) and single `MOVZ+RET` `ReturnInt` (8B) are updated in a **single atomic 4- or 8-byte `std::atomic_ref::exchange`**, so concurrent threads executing the function never observe half-written instructions. Patches `> 8` bytes fall back to fenced `std::memcpy`.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Hooking & Memory MOC](_Hooking%20&%20Memory%20MOC.md)
- **Jailed iOS Alternatives:** [SmartRouter & ICallHook](SmartRouter%20&%20ICallHook.md) · [VTableHook](VTableHook.md) · [Titanox Non-JB iOS](Titanox%20Non-JB%20iOS.md)
- **Core & Binary Tooling:** [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [Binary Pattern & Arm64Pattern](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20Pattern%20&%20Arm64Pattern.md) · [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md)
- **Recipes:** [Recipe - Non-Root Android & BlueStacks Setup](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-Root%20Android%20&%20BlueStacks%20Setup.md) · [Recipe - Non-JB iOS Mod Under 6-Hook Limit](../08%20-%20Real-World%20Recipes/Recipe%20-%20Non-JB%20iOS%20Mod%20Under%206-Hook%20Limit.md)
