---
title: "Quiescence"
tags:
  - sxil2cpp
  - hooking
  - concurrency
  - lock-free
  - unload-safety
aliases:
  - QuiescenceSlot
  - QuiescenceGuard
  - WaitForQuiescence
  - WaitForQuiescenceBatch
  - Quiescence.hpp
layer: "06 - Hooking & Memory"
header: "include/SxIL2CPP/Hooking/Quiescence.hpp"
namespace: "Sx::Hook"
toggle: "SxIL2CPP_Hooks (Always compiled with hooks)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `Quiescence` (Cache-Line-Striped Detour Draining & Safe Unload)

> [!NOTE]
> **Plain-English Overview**
> Removing a hook or unloading an injected DLL/dylib while another CPU core is still executing inside your detour is the #1 cause of crash-on-unhook and crash-on-eject in game mods. A naive global `std::atomic<int>` counter creates severe cache-line bouncing across cores on hot hooks, while a `std::shared_mutex` adds heavy contention and risks self-deadlock if a detour unhooks itself.
>
> `include/SxIL2CPP/Hooking/Quiescence.hpp` implements a **16 × 64-byte cache-line-striped, lock-free active-detour tracker** (`QuiescenceSlot`) paired with a zero-overhead, non-movable RAII guard (`QuiescenceGuard`) and a 3-phase progressive wait engine (`WaitForQuiescence` / `WaitForQuiescenceBatch`). Each OS thread hashes once to its own 64-byte cache line (eliminating false sharing) and tracks its own per-slot recursion depth in constant-initialized TLS (`ThreadQuiescenceState`)—so **self-unhooking from inside a detour never deadlocks**!

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **4-Platform CPU Relaxation:** Phase 1 spin uses `_mm_pause()` on x86/x64 (MSVC/Clang/GCC), `yield` / `__yield()` on ARM64 (iOS/Android/Windows ARM64), and `std::atomic_signal_fence` fallback on ARM32.
> - **Zero Dynamic TLS Overhead:** `ThreadQuiescenceState` is constant-initialized (`thread_local ThreadQuiescenceState state{}`) with zero dynamic TLS init guards, zero TLS destructors, and zero OS headers in `Quiescence.hpp`.
> - **Dekker Memory Ordering Guarantee:** `Enter()` uses `fetch_add(1, std::memory_order_seq_cst)` and `WaitForQuiescenceBatch()` opens with `std::atomic_thread_fence(std::memory_order_seq_cst)`, creating a full Dekker barrier across weakly-ordered ARM64 mobile CPUs (iOS & Android) as well as x86/x64 (Windows/Linux/BlueStacks) so no thread entering a detour simultaneously with hook removal can ever be missed.
> - **Unity 2018 – Unity 6 (6000+) & Non-JB iOS:** Pure C++20 synchronization primitive—0 hardware slots, used automatically by [Hook & ScopedHook](Hook%20&%20ScopedHook.md), [HookHub](HookHub.md), and [SmartRouter & ICallHook](SmartRouter%20&%20ICallHook.md).

---

## Architecture & 3-Phase Wait Protocol

1. **Stripe Assignment (`Enter()`):** The first time an OS thread calls `Enter()`, `Detail::AllocateQuiescenceStripe()` assigns it a stripe index `(nextStripe++ & 15)` permanently cached in `thread_local` storage. All subsequent entries/exits touch **only** `stripes_[stripe]` (64-byte aligned), incurring zero inter-core cache contention.
2. **Self-Deadlock Avoidance:** `Detail::PushSelfQuiescence(this)` / `PopSelfQuiescence(this)` track up to `kMaxTrackedSelfSlots = 16` active slots per thread with nesting depth. `IsQuiescentForCaller()` checks `ActiveCount() <= SelfActiveCount()`, so a thread unhooking from inside its own callback sees itself as quiescent immediately!
3. **3-Phase Progressive Wait (`WaitForQuiescenceBatch`):**
   - **Fast Path (0 syscalls):** Dekker `seq_cst` fence + immediate `AllSlotsQuiescent()` check.
   - **Phase 1 (Nanosecond–Microsecond detours):** Up to `64` iterations of `CpuRelax()` (`_mm_pause` / `yield`).
   - **Phase 2 (Short contention):** Up to `32` iterations of `std::this_thread::yield()`.
   - **Phase 3 (Long blocking detours):** Exponential backoff `sleep_for` from `100 µs` doubling up to `1000 µs` (1 ms) until quiescent or `timeoutMs` deadline expires (default `2000 ms`).

---

## Complete API Reference

### Constants

```cpp
inline constexpr size_t   kQuiescenceStripes          = 16u;
inline constexpr size_t   kQuiescenceCacheLine        = 64u;
inline constexpr uint32_t kDefaultQuiescenceTimeoutMs = 2000u;
```

### `Sx::Hook::QuiescenceSlot`

Non-copyable, non-movable. Contains `Stripe stripes_[16]` where each `Stripe` is `static_assert`-verified to be `sizeof == 64` and `alignof == 64`.

| Signature | Description |
| --- | --- |
| `QuiescenceSlot() noexcept = default` / `~QuiescenceSlot() noexcept = default` | Zero-initializes all 16 cache-line-aligned atomic counters. |
| `SX_FORCEINLINE size_t Enter() noexcept` | Increments the calling thread's stripe (`seq_cst`), pushes `this` onto the thread's self-tracking stack, and returns the stripe index to pass to `Leave()`. |
| `SX_FORCEINLINE void Leave(size_t stripe) noexcept` | Pops `this` from the thread's self-tracking stack and decrements `stripes_[stripe & 15]` (`release`). |
| `int64_t ActiveCount() const noexcept` | Sums all 16 stripes (`acquire`). |
| `int64_t SelfActiveCount() const noexcept` | Returns how many nested active frames the **calling thread** holds on this slot. |
| `bool IsQuiescentForCaller() const noexcept` | Returns `ActiveCount() <= SelfActiveCount()` (true iff no *other* thread is inside this slot). |
| `bool IsIdle() const noexcept` | Returns `ActiveCount() <= 0` (true iff *zero* threads—including caller—are inside this slot). |

### `Sx::Hook::QuiescenceGuard`

Non-copyable and **non-movable** (so a guard can never migrate across OS threads; C++17/20 guaranteed copy elision supports `auto g = hook.EnterQuiescence();`).

| Signature | Description |
| --- | --- |
| `explicit QuiescenceGuard(QuiescenceSlot& slot) noexcept` | Calls `slot.Enter()`. |
| `explicit QuiescenceGuard(QuiescenceSlot* slot) noexcept` | Calls `slot->Enter()` if `slot != nullptr` (safe no-op on null). |
| `~QuiescenceGuard() noexcept` | Calls `slot_->Leave(stripe_)` if non-null. |

### Free Functions

| Signature | Description |
| --- | --- |
| `bool WaitForQuiescence(QuiescenceSlot& slot, uint32_t timeoutMs = kDefaultQuiescenceTimeoutMs) noexcept` | Waits for `slot.IsQuiescentForCaller()` up to `timeoutMs`. Returns `true` if quiescent, `false` on timeout. |
| `bool WaitForQuiescenceBatch(QuiescenceSlot* const* slots, size_t count, uint32_t timeoutMs = kDefaultQuiescenceTimeoutMs) noexcept` | Waits for all non-null slots in `slots[0..count-1]` to become quiescent within **one shared timeout budget**. Used by `Hook::RemoveAll()` and `Hook::Shutdown()`. |

---

## Real-World C++20 Examples

### 1. Protecting a Raw `Sx::Hook::Install` Detour Before Unloading a DLL

```cpp
#include "./SxIL2CPP_v2/hooks.h"

static void* g_origPresent = nullptr;

long __stdcall DetourPresent(void* swapChain, unsigned sync, unsigned flags) {
    // Protects this detour so Hook::Shutdown() waits until Present returns before FreeLibrary!
    Sx::Hook::QuiescenceGuard guard(Sx::Hook::GlobalQuiescenceSlot());

    // Render ImGui overlay...
    return reinterpret_cast<long(__stdcall*)(void*, unsigned, unsigned)>(g_origPresent)(
        swapChain, sync, flags);
}

void UnloadModSafely() {
    Sx::Hook::SetQuiescenceTimeoutMs(3000u);
    Sx::Shutdown(); // Calls HookHub::Shutdown() -> Hook::Shutdown() -> WaitForQuiescenceBatch()
}
```

### 2. Custom Lock-Free RCU Pointer Reclamation Using `QuiescenceSlot`

```cpp
static Sx::Hook::QuiescenceSlot g_configSlot;
static std::atomic<MyConfig*>   g_activeConfig{nullptr};

void ReadConfigHotPath() {
    Sx::Hook::QuiescenceGuard guard(g_configSlot);
    if (const MyConfig* cfg = g_activeConfig.load(std::memory_order_acquire)) {
        // Guaranteed not deleted while guard is alive!
        (void)cfg;
    }
}

void SwapConfigSafe(MyConfig* nextCfg) {
    MyConfig* oldCfg = g_activeConfig.exchange(nextCfg, std::memory_order_acq_rel);
    if (oldCfg && Sx::Hook::WaitForQuiescence(g_configSlot, 2000u) && g_configSlot.IsIdle()) {
        delete oldCfg; // Safe to free: zero readers hold oldCfg
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Never Call `Enter()` on One Thread and `Leave()` on Another**
> `QuiescenceSlot` tracks per-thread self-depth in `thread_local` storage. Always use `QuiescenceGuard` on the stack so `Enter()` and `Leave()` are strictly paired on the same OS thread, even if an exception unwinds the stack.

> [!TIP]
> **Check `IsIdle()` vs. `IsQuiescentForCaller()` When Freeing Memory**
> - Use `WaitForQuiescence()` (`IsQuiescentForCaller()`) to check if *other* threads have finished.
> - Before deleting an RCU snapshot or recycling a slot, also verify `slot.IsIdle()` (meaning `SelfActiveCount() == 0` too)—just as [HookHub](HookHub.md) does, deferring cleanup until after `QuiescenceGuard` exits on self-detach!

---

## Cross-References (XRefs)

- **Layer MOC:** [_Hooking & Memory MOC](_Hooking%20&%20Memory%20MOC.md)
- **Primary Consumers:** [Hook & ScopedHook](Hook%20&%20ScopedHook.md) · [HookHub](HookHub.md) · [SmartRouter & ICallHook](SmartRouter%20&%20ICallHook.md)
- **Platform Primitives:** [Platform & ABI](../02%20-%20Platform%20&%20Core/Platform%20&%20ABI.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)
