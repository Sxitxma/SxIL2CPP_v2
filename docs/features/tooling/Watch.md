# Field Diffing & Write Watchpoints (`Sx::Watch`)

`Sx::Watch` helps you track down obfuscated fields and the code that modifies them using two tiers: **Tier 1** (`FieldWatcher` and `WatchManager::WatchField`) snapshots and compares field values on a live C# object, and **Tier 2** (`WatchManager::InstallDataWatch`) sets a memory write trap to report the exact instruction address that wrote to a field.

- **Include:** `#include "./SxIL2CPP_v2/diagnostics.h"` (or `#include "./SxIL2CPP_v2/include.h"`)
- **Opt-In Macro:** `#define SX_ENABLE_WATCH 1` in `config.h` (default `0`; compiles to zero-cost no-op stubs when off)
- **Header:** `include/SxIL2CPP/Diagnostics/Watch.hpp`

## Quick Examples

### 1. Tier 1: Diff all fields on an object before and after an action

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_WATCH
void FindHealthField(Sx::Object player) {
    Sx::Watch::FieldWatcher watcher(player, /*includeInherited=*/true);
    watcher.Capture("before_damage");

    // ... let the player take damage in game ...
    for (const Sx::Watch::FieldDiff& d : watcher.Diff("before_damage")) {
        SX_LOG_INFO("Watch", "+0x%zx %.*s: %s -> %s | %s",
                    d.offset, (int)d.field.Name().size(), d.field.Name().data(),
                    d.before.c_str(), d.after.c_str(), d.suggestedQuery.c_str());
    }
}
#endif
```

### 2. Tier 1: Continuously poll one field each frame

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_WATCH
uint64_t StartFieldWatch(Sx::Object player, Sx::Field hpField) {
    return Sx::Watch::WatchManager::WatchField(
        player, hpField,
        [](const Sx::Watch::FieldDiff& diff, void*) {
            SX_LOG_INFO("HP", "Changed: %s -> %s", diff.before.c_str(), diff.after.c_str());
        });
}
// Call Sx::Watch::WatchManager::PollAll() from your per-frame hook, then UnwatchField(id).
#endif
```

### 3. Tier 2: Catch the exact instruction writing to a field address

```cpp
#include "./SxIL2CPP_v2/include.h"

#if SX_ENABLE_WATCH
uint64_t TrapHealthWrites(Sx::Object player, Sx::Field hpField) {
    float* addr = hpField.Ptr<float>(player);
    if (!addr) return 0;

    return Sx::Watch::WatchManager::InstallDataWatch(
        addr, sizeof(float),
        [](const Sx::Watch::WriteHit& hit, void*) {
            SX_LOG_INFO("Trap", "Write to 0x%llx from PC=0x%llx (tid=%u)",
                        (unsigned long long)hit.watchAddr, (unsigned long long)hit.faultingPc, hit.threadId);
        });
}
#endif
```

## Key APIs

| API | What it does |
| --- | --- |
| `FieldWatcher(obj, includeInherited = true)` | Weak-GC-ref snapshot engine; never dangles if the object is collected |
| `FieldWatcher::Capture(tag)` / `Diff(tag)` / `Reset(obj)` / `IsAlive()` | Saves a named snapshot, diffs live values into `std::vector<FieldDiff>`, retargets, or checks liveness |
| `FieldDiff` / `FieldRef` | Holds changed `field` (`Name`, `Offset`, `Flags`, `IsStatic`), `offset`, `before`, `after`, and ready-to-copy `suggestedQuery` |
| `WatchManager::WatchField(obj, field, cb, ud)` / `UnwatchField(id)` / `PollAll()` | Tier 1 single-field polling watch; returns non-zero watch ID and dispatches callbacks inside `PollAll()` |
| `WatchManager::InstallDataWatch(addr, size, cb, ud)` / `RemoveDataWatch(id)` | Tier 2 exact-writer watchpoint delivering `WriteHit` (`watchAddr`, `faultingPc`, `framePointer`, `threadId`, `timestampNs`) |
| `WatchManager::ClearAll()` / `ActiveFieldWatchCount()` / `ActiveDataWatchCount()` | Removes all Tier 1 and Tier 2 watches (auto-called on `Sx::Shutdown()`) and queries counts |

## Good to Know

- Tier 1 works on all 4 platforms with no root or jailbreak, uses weak GC handles, and reads fields safely through `SafeMem::ReadNoFault` with zero managed allocations.
- Tier 2 uses `DR0–DR3` hardware watchpoints (4 slots) on Windows, non-root `mprotect(PROT_READ)` page traps on Linux/Android, and `arm_debug_state64_t` hardware watchpoints on iOS.
- Pass `hit.faultingPc` into `Sx::Binary::FunctionIndex::FindMethodContaining()` to map the writing instruction back to its C# method.

## See Also

- [ObjectInspector](ObjectInspector.md) — dump all fields of a live object at once
- [ImageView](ImageView.md) — map `WriteHit::faultingPc` back to a C# `Sx::Method`
- [Query](../api/Query.md) — use `FieldDiff::suggestedQuery` in permanent bindings
- [SafeMem](../platform/SafeMem.md) — fault-safe memory reads used under the hood
- [Back to All Features](../../APIReference.md)
