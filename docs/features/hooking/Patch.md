# Patch (Memory & Code Patching)

`Sx::Memory::Patch` safely modifies machine instructions or writable memory bytes, automatically saves the original bytes, flushes the CPU instruction cache, and restores the exact original bytes on disable or destruction. Use it for quick constant returns (`ReturnBool`, `ReturnInt`, `ReturnVoid`), NOPing instructions, or writing custom byte patches across x64, x86, ARM64, and ARM32.

```cpp
#include <SxIL2CPP/Memory/Patch.hpp> // or #include "core.h"
```

Header: `include/SxIL2CPP/Memory/Patch.hpp`

## Quick Examples

### 1. Force a function to return a constant value and toggle it

```cpp
#include <SxIL2CPP/Memory/Patch.hpp>

using namespace Sx::Memory;

// Immediately patches targetAddr to return `true` (auto-detects x64/x86/ARM64/ARM32):
Patch unlockPatch = Patch::ReturnBool(isUnlockedAddr, true);
if (unlockPatch.IsActive()) {
    (void)unlockPatch.Disable(); // restores exact original bytes
    (void)unlockPatch.Enable();  // re-applies the patch
}
// Restored automatically when unlockPatch goes out of scope
```

### 2. Write custom bytes or NOP out an instruction range

```cpp
using namespace Sx::Memory;

// NOP 4 bytes (0x90 on x86/x64, ARM64/ARM32 NOP encoding on ARM):
Patch nopCheck = Patch::Nop(branchAddr, 4);

// Or write raw bytes without enabling right away:
const uint8_t bytes[] = { 0xB8, 0x64, 0x00, 0x00, 0x00, 0xC3 };
Patch custom = Patch::Create(fnAddr, bytes, /*autoEnable=*/false);
PatchStatus st = custom.Enable();
```

### 3. Handle codesign restrictions cleanly on non-jailbroken iOS

```cpp
using namespace Sx::Memory;

Patch p = Patch::ReturnInt(getMaxAmmoAddr, 999);
if (p.LastStatus() == PatchStatus::CodesignForbidden) {
    // Non-jailbroken iOS blocks code-page writes; fall back to SmartRouter / Hook
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `Patch::Create(addr, bytes, autoEnable)` | Creates a patch from a `std::span<const uint8_t>` and optionally applies it right away. |
| `Patch::Nop(addr, byteCount, autoEnable)` | Replaces `byteCount` bytes with architecture-appropriate NOP instructions. |
| `Patch::ReturnVoid(addr, autoEnable)` | Patches a function entry to return immediately (`ret`). |
| `Patch::ReturnBool(addr, val, autoEnable)` | Patches a function entry to return `true` (`1`) or `false` (`0`). |
| `Patch::ReturnInt(addr, val, autoEnable)` | Patches a function entry to return a 32-bit integer constant. |
| `Patch::Enable()` / `Disable()` | Applies or restores the patch and returns a `PatchStatus`. |
| `Patch::IsActive()` / `Valid()` / `operator bool()` | Checks whether the patch is valid and currently applied. |
| `Patch::LastStatus()` / `PatchStatusName(st)` | Returns the last status (`Ok`, `InvalidArgument`, `ProtectFailed`, `CodesignForbidden`, `AlreadyActive`, `NotActive`). |
| `Patch::Address()` / `OriginalBytes()` / `PatchedBytes()` | Inspects the target address and saved/patched byte spans. |

## Good to Know

- `Patch` is move-only RAII: destroying an active `Patch` restores the exact original bytes and memory protections automatically.
- On non-jailbroken iOS, executable code pages cannot be made writable due to codesigning, so `Patch` checks both current and maximum page protections (`VM_PROT_EXECUTE` / non-writable `maxProt`) and returns `PatchStatus::CodesignForbidden` safely—even if a `TITANOX_ENGINE_PAGE` hook temporarily stripped execute (writable data pages still work).
- Aligned patches up to 8 bytes use atomic exchanges (`std::atomic_ref` when available, with Clang/GCC `__atomic_*` fallback for Clang 14–18) followed by a platform instruction-cache flush so other threads never see half-written instructions.

## See Also

- [Hook](Hook.md) — Full function detours when you need to inspect or modify arguments
- [SmartRouter](SmartRouter.md) — Works even on non-jailbroken iOS where code patching is blocked
- [SafeMem](../platform/SafeMem.md) — Safe memory reads without crashing on bad addresses
- [Back to All Features](../../APIReference.md)
