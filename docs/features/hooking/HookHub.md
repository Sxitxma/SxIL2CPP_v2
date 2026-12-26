# HookHub (Priority Hook Chains)

`Sx::Hook::HookHub` lets multiple features attach priority-ordered callbacks to the same target function while spending only **one** underlying hook slot. It uses compile-time static stubs (no runtime JIT) and lock-free reads, making it fast, W^X safe, and ideal for sharing scarce hook slots on non-jailbroken iOS.

```cpp
#include <SxIL2CPP/Hooking/HookHub.hpp> // or #include "hooks.h"
```

Header: `include/SxIL2CPP/Hooking/HookHub.hpp`

## Quick Examples

### 1. Attach two priority-ordered callbacks to one function

```cpp
#include <SxIL2CPP/Hooking/HookHub.hpp>

using DamageSig = float(void* self, float amount);
using Ctx       = Sx::Hook::HookContext<DamageSig>;

void LogDamage(Ctx& ctx, void* self, float amount) {
    // Runs first (priority 0); original function runs automatically afterward
}

void CapDamage(Ctx& ctx, void* self, float amount) {
    // Runs second (priority 10); spends 0 extra native hook slots
    if (amount > 50.0f) {
        ctx.SkipOriginal(ctx.Original(self, 50.0f));
    }
}

auto h1 = Sx::Hook::HookHub::Attach<DamageSig>(targetAddr, 0,  &LogDamage);
auto h2 = Sx::Hook::HookHub::Attach<DamageSig>(targetAddr, 10, &CapDamage);
// h2.SharedExistingSlot() == true
```

### 2. Block the original function and stop lower-priority subscribers

```cpp
void GodMode(Ctx& ctx, void* self, float amount) {
    ctx.SkipOriginal(0.0f); // skip original and return 0.0f to caller
    ctx.StopPropagation();  // do not call lower-priority subscribers
}

auto godHandle = Sx::Hook::HookHub::Attach<DamageSig>(targetAddr, -10, &GodMode);
```

### 3. Capture a pointer once with `AttachOneShot`

```cpp
void CaptureFirstPlayer(Ctx& ctx, void* self, float amount) {
    *ctx.UserDataAs<void**>() = self;
}

void* firstPlayer = nullptr;
auto once = Sx::Hook::HookHub::AttachOneShot<DamageSig>(
    targetAddr, 0, &CaptureFirstPlayer, &firstPlayer);
// Auto-detaches (and unhooks target if it was the only subscriber) after first call
```

## Key APIs

| API | What it does |
| --- | --- |
| `HookHub::Attach<Sig>(target, priority, cb, userData, opts)` | Subscribes a callback to `target` (lower `priority` runs first) and returns a `ChainHandle`. |
| `HookHub::AttachOneShot<Sig>(target, priority, cb, userData, opts)` | Subscribes a callback that fires once and removes itself right after. |
| `HookContext::Original(args...)` | Calls the underlying original function safely using token-based `OriginalCallGuard` (Titanox) and `arm64e` PAC signing. |
| `HookContext::SkipOriginal()` / `SkipOriginal(val)` | Prevents automatic original invocation at the end of the chain (and sets return value). |
| `HookContext::SetReturnValue(val)` / `ReturnValue()` | Overrides the return value — works both with `SkipOriginal()` and without it (letting the original run for side effects first, then returning `val`). |
| `HookContext::StopPropagation()` | Prevents remaining lower-priority subscribers from running on this call. |
| `HookContext::UserData()` / `UserDataAs<T>()` / `Target()` | Reads per-subscriber `userData` or the hooked target address (populated for `VTable`, `ICall`, and `Native` hooks). |
| `ChainHandle::Reset()` / `IsActive()` / `SharedExistingSlot()` | Detaches the subscription (also runs in `~ChainHandle()`) or checks slot reuse. |
| `HookHub::ActiveTargetCount()` / `ActiveSubscriberCount()` / `SlotsSaved()` | Reports active targets, subscribers, and native slots saved by sharing. |
| `HookHub::Shutdown()` | Detaches and unhooks every `HookHub`-managed target (called by `Sx::Shutdown()`). |

## Good to Know

- Subscribers #2 through #N on an already-hooked address spend **0 extra hardware or inline slots**; the target is unhooked automatically after quiescence when the last subscriber detaches.
- `HookContext::Target()` is populated across **`VTable`**, **`ICall`**, and **`Native`** hooks, and `HookContext::Original(...)` uses token-based `OriginalCallGuard` plus `SX_SIGN_PAC_FN` so nested same-target calls, C++ exceptions, and `arm64e` PAC pointers are handled safely.
- Supports up to `kHookHubSlotsPerSignature` (`32`) distinct targets per unique C++ function signature with zero runtime code generation (100% W^X and `arm64e` PAC safe).
- Keep the returned `ChainHandle` alive; destroying it immediately detaches your callback.

## See Also

- [SmartRouter](SmartRouter.md) — Automatic tier selection built directly on top of `HookHub`
- [Hook](Hook.md) — Underlying native backends (`MinHook`, `Dobby`, `Titanox`, `Substrate`)
- [Quiescence](Quiescence.md) — In-flight call draining run automatically on every `HookHub` detour
- [Back to All Features](../../APIReference.md)
