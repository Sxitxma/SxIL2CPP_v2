---
title: ObjectInspector (Sx::Inspector)
tags:
  - inspector
  - tooling
  - debugging
  - gc-safe
  - reflection
aliases:
  - Sx::Inspector::DumpObject
  - Sx::Inspector::DumpStaticFields
  - InspectOptions
layer: tooling
header: include/SxIL2CPP/Inspector/ObjectInspector.hpp
namespace: Sx::Inspector
toggle: Always enabled (modular inspector.h / SxIL2CPP::Inspector)
platforms:
  - windows
  - linux
  - android
  - ios
---

# ObjectInspector (`Sx::Inspector`)

## Plain-English Overview

`ObjectInspector` renders any live IL2CPP managed object graph or class static-field table into a clean, human-readable text tree complete with class names, memory addresses, hexadecimal field offsets, UTF-16→UTF-8 escaped strings, enums, nested structs, and arrays.

Crucially, `ObjectInspector` is engineered to be **completely side-effect-free and fault-tolerant for live render-thread / ImGui inspection**:
- **`SafeMem`-hardened live reads:** Guards object headers, field slots, inline structs, arrays, static data, and bounded UTF-16 string copies through [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) (`SafeMem::ReadNoFault` / `SafeMem::IsReadable`) so concurrent game-thread mutation or unmapped pointers produce `<unreadable>` instead of crashing.
- **Cycle-safe & DAG-aware (objects + parent chains):** Tracks active recursion stack (`visiting` → `<cycle>`) separately from previously visited shared references (`visited` → `<ref 0x...>`), and guards class inheritance walks with a depth cap (`64`) and self-cycle check (`next == cur`).
- **Zero managed allocations:** Calls IL2CPP metadata exports directly without allocating managed strings, boxed values, or reflection objects.
- **Zero `.cctor` side effects & static bounds safety:** `DumpStaticFields()` reads static storage via `il2cpp_class_get_static_field_data` directly (never calling `il2cpp_runtime_class_init`), skips `FieldAttr::HasFieldRVA` fields (`<rva>`), and bounds-checks `offset + elemSize <= il2cpp_class_get_data_size(klass)` (`<out-of-bounds>`).

> [!NOTE]
> **Umbrella, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Inspector/ObjectInspector.hpp`
> - **Umbrellas:** `#include "./SxIL2CPP_v2/inspector.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **CMake Target:** `SxIL2CPP::Inspector` (linked automatically by `SxIL2CPP::SxIL2CPP_v2`)
> - **Toggle:** Always enabled (no opt-in macro needed; requires `Sx::Init()` before calling)
> - **4-Platform Support:** 100% portable C++20 across **Windows** (`x64`/`x86`), **Linux** (`x64`/`arm64`), **Android** (Root/Non-Root), and **iOS** (JB/Non-JB). Uses `RuntimeLayout` (`objectHeaderSize`, `arrayHeaderSize`) so boxed struct relative offsets and array element pointers are exact on 32-bit and 64-bit Unity 2018–6000+.

---

## Complete Type & Function Reference

### `struct InspectOptions`

```cpp
namespace Sx::Inspector {

struct InspectOptions {
    int    maxDepth            = 3;
    size_t maxArrayElements    = 16;
    size_t maxStringLength     = 256;
    bool   includeInherited    = true;
    bool   includeStatic       = false;
    bool   includeAddresses    = true;
    bool   includeFieldOffsets = true;
};

} // namespace Sx::Inspector
```

| Field | Type | Default | Description |
|---|---|---|---|
| `maxDepth` | `int` | `3` | Maximum recursion depth into nested objects, structs, and arrays before truncating with `{ ... }`. |
| `maxArrayElements` | `size_t` | `16` | Maximum number of elements printed per array (remaining count summarized as `... (N more elements)`). |
| `maxStringLength` | `size_t` | `256` | Maximum UTF-16 code units decoded per `System.String` before appending `...`. |
| `includeInherited` | `bool` | `true` | Walks derived → base class hierarchy (`il2cpp_class_get_parent`) when `true`; only the concrete class when `false`. |
| `includeStatic` | `bool` | `false` | When `true`, `DumpObject` also prints each class's static fields alongside instance fields. |
| `includeAddresses` | `bool` | `true` | Prints `@ 0x...` pointer addresses next to objects, arrays, and classes. |
| `includeFieldOffsets` | `bool` | `true` | Prints `(+0x...)` hexadecimal field offsets (relative offset for inline structs, object offset for classes). |

### Functions

#### `DumpObject`

```cpp
[[nodiscard]] std::string DumpObject(Il2CppObject* obj, const InspectOptions& options = {});
```

- **Parameters:** `obj` — raw `Il2CppObject*` (e.g., `player.Raw()`, `go.Raw()`); `options` — formatting and depth limits.
- **Returns:** Formatted multi-line string dump, `"null"` if `obj == nullptr`, or `"<SxIL2CPP not initialized>"` if exports are missing.
- **Behavior:**
  - Verifies `Sx::IsInitialized()` and required exports before touching runtime metadata.
  - Directly handles top-level `System.String` (bounded `SafeMem::ReadNoFault` UTF-16 copy + surrogate pair decoding to valid 4-byte UTF-8) and `SzArray` / `Array`.
  - Reads unaligned primitive values cleanly via `SafeMem::ReadNoFault`, handles `il2cpp_type_is_byref` values safely, formats enums as `Namespace.EnumName(underlyingValue)`, subtracts `Layout().objectHeaderSize` for inline value-type struct fields, and skips `[ThreadStatic]` (`offset == -1`) and `const` literal fields safely.
  - Also powers [DevBridge](DevBridge.md)'s `object.inspect` RPC `dumpText` field.

#### `DumpStaticFields`

```cpp
[[nodiscard]] std::string DumpStaticFields(Il2CppClass* klass, const InspectOptions& options = {});
```

- **Parameters:** `klass` — raw `Il2CppClass*` (e.g., `cls.Raw()`); `options` — controls `includeInherited`, `includeAddresses`, `includeFieldOffsets`, `maxDepth`, etc.
- **Returns:** Formatted static-field block (`static Namespace.Class @ 0x... { ... }`), `"<null-class>"` if `klass == nullptr`.
- **Behavior:** Uses `il2cpp_class_get_static_field_data(klass)` without invoking `.cctor`. Marks literal constants as `<const>`, RVA-backed fields (`FieldAttr::HasFieldRVA`) as `<rva>`, thread-static slots as `<thread-static>`, out-of-bounds offsets (`offset + elemSize > il2cpp_class_get_data_size(klass)`) as `<out-of-bounds>`, and unallocated static blocks as `<uninitialized>`. Parent-chain walks are capped at depth `64` with `next == cur` cycle protection.

---

## Real-World C++20 Examples

### 1. Inspecting a Live `GameObject` / `MonoBehaviour` Snapshot

```cpp
#include "./SxIL2CPP_v2/include.h"

void LogPlayerState(Sx::Object player) {
    if (!player.Valid()) return;

    Sx::Inspector::InspectOptions opts{};
    opts.maxDepth            = 2;
    opts.maxArrayElements    = 8;
    opts.includeInherited    = true;
    opts.includeStatic       = false;
    opts.includeFieldOffsets = true;

    const std::string dump = Sx::Inspector::DumpObject(player.Raw(), opts);
    SX_LOG_INFO("Inspect", "\n%s", dump.c_str());
}
```

### 2. Inspecting Singleton Static Fields Without Triggering `.cctor`

```cpp
#include "./SxIL2CPP_v2/include.h"

void InspectGameManagerStatics() {
    Sx::Class gm = Sx::Domain::Current().FindClass("Game.GameManager");
    if (!gm.Valid()) return;

    Sx::Inspector::InspectOptions opts{};
    opts.maxDepth       = 2;
    opts.includeInherited = false;

    std::string text = Sx::Inspector::DumpStaticFields(gm.Raw(), opts);
    SX_LOG_INFO("Statics", "\n%s", text.c_str());
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Keep Target Alive & Call From an Attached Thread**
> `DumpObject` takes a raw `Il2CppObject*` and reads managed memory directly. Either call it on the Unity main thread (e.g., inside [Lifecycle::OnFrame](../05%20-%20Unity%20Engine/Lifecycle.md) or [Dispatcher::RunSync](../02%20-%20Platform%20&%20Core/UnityDispatcher.md)) or hold a [`GcRoot<Il2CppObject>`](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) while inspecting on a background thread wrapped in [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md).

> [!WARNING]
> **Be Careful With Deep `maxDepth` on Unity Objects**
> Unity components reference `GameObject` → `Transform` → `Scene` → sibling components. Setting `maxDepth` above `3`–`4` can generate multi-megabyte dumps even with cycle detection because of wide fan-out DAG references. Keep `maxDepth = 2` or `3` for logs.

> [!TIP]
> **Prefer `FieldWatcher` When Looking for Changing Fields**
> `DumpObject` is ideal for one-shot structural inspection. If you want to diff an object before and after taking damage to pinpoint an obfuscated field offset, use [Sx::Watch::FieldWatcher](Watch%20&%20FieldWatcher.md) instead.

---

## Cross-References (XRefs)

- **Companion Heap Scanner:** [ObjectScanner](ObjectScanner.md)
- **Used By:** [DevBridge](DevBridge.md) (`object.inspect` RPC)
- **Related Diagnostics:** [Watch & FieldWatcher](Watch%20&%20FieldWatcher.md) · [Log](../02%20-%20Platform%20&%20Core/Log.md)
- **Core Foundations:** [SafeMem](../02%20-%20Platform%20&%20Core/SafeMem.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md) · [Object](../03%20-%20API%20&%20Reflection/Object.md) · [Class](../03%20-%20API%20&%20Reflection/Class.md)
- **Recipes:** [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
- **Layer MOC:** [_Dumpers & Tooling MOC](_Dumpers%20&%20Tooling%20MOC.md)
