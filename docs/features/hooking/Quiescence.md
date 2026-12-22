# Quiescence (Safe Unhooking)

`Quiescence.hpp` tracks active threads running inside hook detours using a lock-free, cache-line-striped counter (`QuiescenceSlot`) and a scoped RAII guard (`QuiescenceGuard`). Use it to make sure every thread has exited your detour before freeing trampolines or unloading your DLL/dylib.

```cpp
#include <SxIL2CPP/Hooking/Quiescence.hpp> // or #include "hooks.h"
```

Header: `include/SxIL2CPP/Hooking/Quiescence.hpp`

## Quick Examples

### 1. Guard a `ScopedHook` detour so `Remove()` drains safely

```cpp
#include <SxIL2CPP/Hooking/Hook.hpp>

Sx::Hook::ScopedHook<void(void*, float)> g_hook;

void OnTick(void* self, float dt) {
    // Automatically tracks entry/exit; Hook::Remove() waits for this to finish:
    auto guard = g_hook.EnterQuiescence();
    g_hook.Original(self, dt);
}
```

### 2. Drain a custom `VTableHook` detour with a standalone `QuiescenceSlot`

```cpp
#include <SxIL2CPP/Hooking/Quiescence.hpp>
#include <SxIL2CPP/Hooking/VTableHook.hpp>

Sx::Hook::QuiescenceSlot g_slot;
Sx::Hook::VTableHook     g_vtableHook;

void OnCustomDetour(Il2CppObject* self, const MethodInfo* mi) {
    Sx::Hook::QuiescenceGuard guard(g_slot);
    g_vtableHook.Original<void(*)(Il2CppObject*, const MethodInfo*)>()(self, mi);
}

// During teardown:
g_vtableHook.Restore();
bool drained = Sx::Hook::WaitForQuiescence(g_slot, 2000); // waits up to 2000 ms
```

### 3. Drain multiple hooks together before DLL unload

```cpp
Sx::Hook::QuiescenceSlot* slots[] = { &g_slotA, &g_slotB };
bool allIdle = Sx::Hook::WaitForQuiescenceBatch(slots, 2, 2000);
```

## Key APIs

| API | What it does |
| --- | --- |
| `QuiescenceSlot` | Lock-free in-flight detour counter split across 16 cache-line-padded stripes (`64` bytes each). |
| `QuiescenceGuard(slot)` | Non-movable RAII guard that calls `slot.Enter()` on construction and `slot.Leave()` on exit. |
| `QuiescenceSlot::Enter()` / `Leave(stripe)` | Low-level entry/exit pair when RAII cannot be used directly. |
| `QuiescenceSlot::ActiveCount()` / `SelfActiveCount()` | Returns total active calls across all threads, or nested depth on the calling thread. |
| `QuiescenceSlot::IsQuiescentForCaller()` / `IsIdle()` | Checks if no other thread (or zero threads total) is inside the detour. |
| `WaitForQuiescence(slot, timeoutMs)` | Waits until all other threads leave `slot` (default `2000` ms); returns `false` on timeout. |
| `WaitForQuiescenceBatch(slots, count, timeoutMs)` | Waits for multiple slots under one shared timeout budget. |

## Good to Know

- `WaitForQuiescence()` automatically excludes the calling thread's own active guard count, so a detour can safely request its own unhook without deadlocking.
- `QuiescenceGuard` is non-copyable and non-movable so a guard can never be moved onto a different thread before releasing.
- `HookHub`, `SmartRouter`, and `Hook::Remove()` use `Quiescence` automatically; you only need `EnterQuiescence()` directly when writing raw `ScopedHook` or `VTableHook` detours.

## See Also

- [Hook](Hook.md) — `ScopedHook::EnterQuiescence()` and `SetQuiescenceTimeoutMs()`
- [HookHub](HookHub.md) — Automatic quiescence protection for shared callback chains
- [VTableHook](VTableHook.md) — Pairing pointer hooks with safe shutdown draining
- [Back to All Features](../../APIReference.md)
