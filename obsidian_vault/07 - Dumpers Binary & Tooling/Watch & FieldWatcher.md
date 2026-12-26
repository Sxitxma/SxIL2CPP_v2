---
title: Watch & FieldWatcher (Sx::Watch)
tags:
  - diagnostics
  - watch
  - field-watcher
  - watchpoints
  - reverse-engineering
  - opt-in
aliases:
  - Sx::Watch
  - FieldWatcher
  - WatchManager
  - FieldDiff
  - WriteHit
  - FieldRef
layer: tooling
header: include/SxIL2CPP/Diagnostics/Watch.hpp
namespace: Sx::Watch
toggle: SX_ENABLE_WATCH (default 0)
platforms:
  - windows
  - linux
  - android
  - ios
---

# Watch & FieldWatcher (`Sx::Watch`)

## Plain-English Overview

`Sx::Watch` solves the two classic reverse-engineering questions on live Unity IL2CPP games — **"Which obfuscated field changed when I took damage?"** and **"Which function wrote to that field?"** — using a two-tier architecture:

1. **Tier 1 — Universal GC-Safe `FieldWatcher` & Polling (`WatchManager::WatchField`):**
   - Snapshots every instance field of a live managed object under named tags (`Capture("before")`), diffs them after an in-game action (`Diff("before")`), and emits human-readable `before` → `after` deltas **plus a ready-to-copy `Sx::FieldQuery` snippet** (`FieldDiff::suggestedQuery`).
   - Holds a [`GcWeakRef<Il2CppObject>`](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) (so collected or destroyed objects never dangle) and reads all bytes exclusively via [SafeMem::ReadNoFault](../02%20-%20Platform%20&%20Core/SafeMem.md) with **zero managed allocations** and **zero `.cctor` side effects**. Works identically on all 4 platforms with zero root/JB requirements.
2. **Tier 2 — 4-Platform Exact-Writer Attribution (`WatchManager::InstallDataWatch`):**
   - Places a hardware or page write watchpoint on a live field address and reports the exact writing instruction (`WriteHit::faultingPc`), frame pointer (`framePointer`), `threadId`, and `timestampNs` — which feeds straight into [Sx::Binary::FunctionIndex::FindMethodContaining(hit.faultingPc)](Binary%20ImageView%20&%20FunctionIndex.md) to name the exact C# method that modified the field!

> [!NOTE]
> **Opt-In Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Diagnostics/Watch.hpp` (included by `diagnostics.h` and `include.h`)
> - **CMake Target:** `SxIL2CPP_Watch` (enabled when `-DSX_ENABLE_WATCH=ON`)
> - **Toggle:** `SX_ENABLE_WATCH` — defaults to **`0`** (`OFF`). When disabled, every class and method compiles to zero-overhead inline no-op stubs.
> - **Shutdown Safety:** Registers `WatchManager::ClearAll()` with [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) so `Sx::Shutdown()` removes all hardware debug registers, page traps, and polling watches cleanly.
> - **Tier 1 (All 4 Platforms):** 100% universal, zero root, zero jailbreak, zero HW hook slots (up to `4096` B struct snapshot capture).
> - **Tier 2 — Windows (`x64`/`x86`):** Uses CPU hardware data watchpoints **`DR0–DR3`** programmed across all process threads (`Toolhelp32` + helper-thread self-suspension) + first-chance VEH (`STATUS_SINGLE_STEP`). Supports up to 4 concurrent watches, safe removal inside callbacks, and preserves foreign debug registers.
> - **Tier 2 — Linux / Android (Non-Root):** Validates writable non-executable (`rw-`) VMAs via `/proc/self/maps`, uses a **non-root one-shot `mprotect(PROT_READ)` page trap** restoring `origProt` across all unwatched sub-pages (`RestoreUnwatchedPagesAsyncSafe`) while recording recently disarmed ranges in a lock-free tombstone ring (`g_posixTombstones`) and keeping `SIGSEGV` active until `Sx::Shutdown()`, and enqueues hits into an async-signal-safe lock-free ring drained on a leak-on-exit background worker thread / `PollAll()`.
> - **Tier 2 — iOS (`arm64`/`arm64e`):** Runs a full `<mach/mach.h>` Mach `EXC_MASK_BREAKPOINT` (`EXC_ARM_DA_DEBUG` routine `2407`) server with FPAC-safe `ptrauth_strip` (`XPACI`/`XPACD`, never faulting `arm_thread_state64_get_pc`/`get_fp` `AUTIA`/`AUTDA`), lock-free disarmed tombstones (`g_iosTombstones`), 6-behavior saved-port chaining (`ForwardIosSavedException` applying `thread_set_state` when `outFlavor != ARM_THREAD_STATE64`, plus `task_get_exception_ports` verification in `RestoreIosSavedBkptPortsLocked()` so front-chained Titanox handlers are never clobbered), one-shot disarm on hit, and lock-free deferred worker-thread callback delivery — **never** invoking callbacks or touching IL2CPP TLS on the Mach server thread.

---

## Complete Type, Class & Method Reference

### `class FieldRef`

Ultra-thin, `<functional>`-free wrapper around `FieldInfo*` implicitly convertible to and from [Sx::Field](../03%20-%20API%20&%20Reflection/Field.md).

| Member | Signature | Description |
|---|---|---|
| Constructors | `constexpr FieldRef() noexcept = default;`<br>`constexpr explicit FieldRef(FieldInfo* raw) noexcept;`<br>`constexpr FieldRef(const Sx::Field& field) noexcept;` | Default, raw `FieldInfo*`, or implicit conversion from `Sx::Field`. |
| Conversion | `constexpr operator Sx::Field() const noexcept;` | Implicit conversion back to `Sx::Field`. |
| `Raw` / `Valid` / `operator bool` | `constexpr FieldInfo* Raw() const noexcept;`<br>`constexpr bool Valid() const noexcept;`<br>`constexpr explicit operator bool() const noexcept;` | Pointer inspection and validity check. |
| `operator==` | `constexpr bool operator==(const FieldRef&) const noexcept = default;`<br>`constexpr bool operator==(const Sx::Field& rhs) const noexcept;` | Pointer equality comparison. |
| `Name` | `[[nodiscard]] std::string_view Name() const noexcept;` | Field name (`{}` when `SX_ENABLE_WATCH == 0`). |
| `Offset` | `[[nodiscard]] size_t Offset() const noexcept;` | Field byte offset (`0` when disabled). |
| `Flags` | `[[nodiscard]] uint32_t Flags() const noexcept;` | ECMA-335 `FieldAttributes` bitmask. |
| `IsStatic` | `[[nodiscard]] bool IsStatic() const noexcept;` | `true` if the field is static. |

### `struct FieldDiff` (Tier 1)

| Field | Type | Description |
|---|---|---|
| `field` | `FieldRef` | Changed field metadata handle (convertible to `Sx::Field`). |
| `offset` | `size_t` | Byte offset of the field inside the object. |
| `before` | `std::string` | Formatted field value at `Capture(tag)` time. |
| `after` | `std::string` | Current formatted live field value. |
| `suggestedQuery` | `std::string` | Ready-to-copy `Sx::FieldQuery` snippet (e.g., `Sx::FieldQuery{}.Type("Single").Offset(0x28)`). |

### `struct WriteHit` (Tier 2)

| Field | Type | Description |
|---|---|---|
| `watchAddr` | `uintptr_t` | Watched memory address that was written. |
| `faultingPc` | `uintptr_t` | Exact program counter (instruction VA) that performed the write. |
| `framePointer` | `uintptr_t` | Frame pointer (`RBP`/`EBP`/`x29`) at the write site. |
| `threadId` | `uint32_t` | OS thread ID of the writer thread. |
| `timestampNs` | `uint64_t` | Monotonic timestamp in nanoseconds. |

### Callback Aliases

```cpp
using FieldChangeCallback = void (*)(const FieldDiff& diff, void* userData);
using WriteHitCallback    = void (*)(const WriteHit& hit, void* userData);
```

### `class FieldWatcher` (Tier 1 — Move-Only)

GC-safe snapshot and diff engine bound to a single managed object via `GcWeakRef<Il2CppObject>`.

| Method | Signature | Description |
|---|---|---|
| Constructors | `FieldWatcher() noexcept = default;`<br>`explicit FieldWatcher(const Sx::Object& obj, bool includeInherited = true);`<br>`explicit FieldWatcher(Il2CppObject* obj, bool includeInherited = true);` | Binds the watcher weakly to `obj`. Non-copyable, move-constructible & move-assignable. |
| `Reset` | `void Reset(const Sx::Object& obj, bool includeInherited = true) noexcept;`<br>`void Reset(Il2CppObject* obj = nullptr, bool includeInherited = true) noexcept;` | Retargets the watcher to a new object and clears previously captured tags. |
| `Capture` | `bool Capture(std::string_view tag = "default");` | Snapshots every readable instance field under `tag` via `SafeMem::ReadNoFault`. Returns `false` if target is dead/null. |
| `Diff` | `[[nodiscard]] std::vector<FieldDiff> Diff(std::string_view tag = "default") const;` | Compares current live instance fields against the snapshot saved under `tag` and returns all changed fields with `suggestedQuery`. |
| `IsAlive` | `[[nodiscard]] bool IsAlive() const noexcept;` | Returns `true` if the weak target has not been garbage-collected. |
| `HasTag` | `[[nodiscard]] bool HasTag(std::string_view tag) const noexcept;` | Returns `true` if a snapshot exists under `tag`. |
| `ClearSnapshots` | `void ClearSnapshots() noexcept;` | Clears all saved tag snapshots while keeping the bound target. |
| `TargetRaw` | `[[nodiscard]] Il2CppObject* TargetRaw() const noexcept;` | Resolves the current live `Il2CppObject*` (or `nullptr` if collected). |

### `class WatchManager` (Static Tier 1 Polling & Tier 2 Write Traps)

| Method | Signature | Description |
|---|---|---|
| `WatchField` | `[[nodiscard]] static uint64_t WatchField(const Sx::Object& obj, const Sx::Field& field, FieldChangeCallback cb, void* userData = nullptr);`<br>`[[nodiscard]] static uint64_t WatchField(Il2CppObject* obj, FieldInfo* field, FieldChangeCallback cb, void* userData = nullptr);` | Registers a Tier 1 poll-based watch on a single field. Returns non-zero watch ID, or `0` on invalid arguments. |
| `UnwatchField` | `static bool UnwatchField(uint64_t watchId) noexcept;` | Removes a Tier 1 field watch. |
| `PollAll` | `static size_t PollAll() noexcept;` | Polls every active Tier 1 field watch and invokes changed callbacks. Call manually or from [Lifecycle::OnFrame](../05%20-%20Unity%20Engine/Lifecycle.md). Returns number of callbacks dispatched. |
| `InstallDataWatch` | `[[nodiscard]] static uint64_t InstallDataWatch(void* addr, size_t size, WriteHitCallback cb, void* userData = nullptr);` | Installs a Tier 2 exact-writer trap covering `[addr, addr + size)`. Returns non-zero watch ID, or `0` on failure / hardware slots exhausted. |
| `RemoveDataWatch` | `static bool RemoveDataWatch(uint64_t watchId) noexcept;` | Removes an active Tier 2 data watchpoint and restores debug registers / page protections. |
| `ClearAll` | `static void ClearAll() noexcept;` | Removes all Tier 1 and Tier 2 watches (auto-called on `Sx::Shutdown()`). |
| `ActiveFieldWatchCount` | `[[nodiscard]] static size_t ActiveFieldWatchCount() noexcept;` | Returns count of active Tier 1 polling watches. |
| `ActiveDataWatchCount` | `[[nodiscard]] static size_t ActiveDataWatchCount() noexcept;` | Returns count of active Tier 2 hardware/page data watches. |

---

## Real-World C++20 Examples

### 1. Discovering an Obfuscated Health Field via `FieldWatcher`

```cpp
#include "./SxIL2CPP_v2/include.h"

static Sx::Watch::FieldWatcher g_playerWatcher;

void OnPressCaptureHotkey(Sx::Object player) {
#if SX_ENABLE_WATCH
    g_playerWatcher.Reset(player, /*includeInherited=*/true);
    if (g_playerWatcher.Capture("pre_damage")) {
        SX_LOG_INFO("Watch", "Captured baseline snapshot. Now take damage in-game!");
    }
#endif
}

void OnPressDiffHotkey() {
#if SX_ENABLE_WATCH
    if (!g_playerWatcher.IsAlive()) {
        SX_LOG_WARN("Watch", "Player object was GC'd or destroyed.");
        return;
    }
    for (const Sx::Watch::FieldDiff& d : g_playerWatcher.Diff("pre_damage")) {
        SX_LOG_INFO("Watch", "CHANGED +0x%zx (%s): %s -> %s | Query: %s",
                    d.offset,
                    std::string(d.field.Name()).c_str(),
                    d.before.c_str(),
                    d.after.c_str(),
                    d.suggestedQuery.c_str());
    }
#endif
}
```

### 2. Tier 2 Writer Attribution Combined with `FunctionIndex`

```cpp
#include "./SxIL2CPP_v2/include.h"

void FindWhoWritesHealth(Sx::Object player, Sx::Field hpField,
                         const Sx::Binary::FunctionIndex* fnIdx) {
#if SX_ENABLE_WATCH
    void* hpAddr = hpField.Ptr<float>(player);
    if (!hpAddr) return;

    uint64_t id = Sx::Watch::WatchManager::InstallDataWatch(
        hpAddr,
        sizeof(float),
        [](const Sx::Watch::WriteHit& hit, void* ud) {
            const auto* idx = static_cast<const Sx::Binary::FunctionIndex*>(ud);
#if SX_ENABLE_BINARY_ANALYSIS
            if (idx) {
                Sx::Method writer = idx->FindMethodContaining(hit.faultingPc);
                if (writer.Valid()) {
                    SX_LOG_INFO("Watch", "HP written by %s::%s (PC=0x%llx, tid=%u)",
                                writer.DeclaringClass().FullName().c_str(),
                                std::string(writer.Name()).c_str(),
                                static_cast<unsigned long long>(hit.faultingPc),
                                hit.threadId);
                    return;
                }
            }
#endif
            SX_LOG_INFO("Watch", "HP written at PC=0x%llx (RVA=0x%llx, tid=%u)",
                        static_cast<unsigned long long>(hit.faultingPc),
                        static_cast<unsigned long long>(hit.faultingPc - Sx::ModuleBase()),
                        hit.threadId);
        },
        const_cast<Sx::Binary::FunctionIndex*>(fnIdx));

    SX_LOG_INFO("Watch", "Installed data watch id=%llu", static_cast<unsigned long long>(id));
#endif
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Tier 2 Callbacks Must Be Fast and Signal/Exception-Safe**
> On Windows (VEH), Linux/Android (`SIGSEGV` page trap), and iOS (Mach exception thread), `WriteHitCallback` runs in a restricted trap context:
> - **Never** call managed IL2CPP methods, allocate Unity objects, or invoke `FastStackWalk` inside a Tier 2 callback (especially on iOS Mach threads where IL2CPP TLS is unattached).
> - Copy `WriteHit` into a lock-free queue or log raw `faultingPc` / lookup against a pre-built `const FunctionIndex*` (which only performs read-only binary search!).

> [!WARNING]
> **Non-Root Android Tier 2 Traps Are One-Shot Per Hit**
> On non-root Linux/Android, `InstallDataWatch` uses `mprotect(PROT_READ)` and immediately restores `PROT_READ|PROT_WRITE` on fault with a 1 ms hot-page rate throttle so heavily written heap pages never spin-livelock. Use Tier 1 `WatchManager::WatchField` + `Lifecycle::OnFrame` polling whenever you need continuous value-change streaming on Android.

> [!TIP]
> **Combine Tier 1 + Tier 2 for Complete Reverse Engineering**
> Start with `FieldWatcher::Capture()` / `Diff()` to narrow 80 fields down to 1 offset (`0x28`), then attach `InstallDataWatch` for 2 seconds to discover the exact `ApplyDamage` method writing `0x28`. See [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md).

---

## Cross-References (XRefs)

- **PC → Method Attribution:** [Binary ImageView & FunctionIndex](Binary%20ImageView%20&%20FunctionIndex.md) (`FunctionIndex::FindMethodContaining`)
- **Related Live Debugging:** [DevBridge](DevBridge.md) · [ObjectInspector](ObjectInspector.md) · [Tracer & Perfetto](Tracer%20&%20Perfetto.md) · [CrashGuard](CrashGuard.md)
- **Core Foundations:** [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [Field](../03%20-%20API%20&%20Reflection/Field.md) · [Query v2](../03%20-%20API%20&%20Reflection/Query%20v2.md) · [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)
- **Concepts:** [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
- **Recipes:** [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
