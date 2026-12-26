---
title: Dictionary
tags:
  - system
  - dictionary
  - collections
  - ergonomics
  - gc
aliases:
  - Dictionary<K, V>
  - ValueProxy
  - Sx::Dictionary
  - Sx::System::Dictionary
layer: system
header: include/SxIL2CPP/System/Dictionary.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `Dictionary<K, V>` & `ValueProxy`

> [!NOTE]
> **Plain-English Overview**
> `Sx::System::Dictionary<K, V>` (aliased as `Sx::Dictionary<K, V>` in `include.h`) is a pointer-sized, trivially copyable `ManagedHandle` wrapping ``System.Collections.Generic.Dictionary`2<K, V>``. It delivers full **C#-style literal construction** (`Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> d = { {"key", u8"byte arr"} };`), **ergonomic read/write subscripting** (`d["key"] = u8"new";`, `auto val = d["key"];`), accurate live entry counting (`_count - _freeCount`), safe tombstone-skipping `ForEach`, and lock-free cached `TryGet`/`Set`/`Remove`/`Clear`/`ContainsKey`.

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **ABI**: `static_assert` verified: `sizeof(Dictionary<K, V>) == sizeof(void*)`, `std::is_trivially_copyable_v<Dictionary<K, V>>`, satisfies `Sx::ManagedHandle`.
> - **Zero hardcoded offsets**: Reads `_entries`, `_count`, and `_freeCount` via 3-tier probed `Layout().dictionary` (Tier 2 structural probing discriminates `SZARRAY(I4)` `_buckets` vs `SZARRAY(ValueType)` `_entries` even under full BeeByte obfuscation — see [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md)).
> - **Accurate live `Count()`**: Computes `_count - _freeCount` clamped to `>= 0` (many naive IL2CPP wrappers erroneously report `_count`, which includes deleted free-list slots!).
> - **Tombstone-safe & GC-pinned `ForEach` (Mono vs CoreFX)**: Null-checks and pins `_entries` via `GcPinned<Il2CppArray>`, bounds by `min(_count, entries.Length())`, verifies `il2cpp_class_array_element_size == sizeof(Entry)` (falling back to managed enumerator traversal on custom struct packing), and skips deleted/free slots using `Layout().dictionary.entryFreeUsesNext` (`slot.next < -1` on Unity 2021.2+/Unity 6 CoreFX where `uint hashCode` can exceed `0x7FFFFFFF`, vs `slot.hashCode < 0` on legacy Mono).
> - **`ManagedHandle` `out` parameter safety in `TryGet`**: Properly passes `&outRaw` (`Il2CppObject*`) for any `Sx::ManagedHandle` value type `V`, unboxes the `bool` result, and wraps `outRaw` back into `V`.
> - **Lock-Free Method Cache**: `Detail::DictMethodCache` (128-slot seqlock table keyed by `Il2CppClass*`) caches `set_Item`, `Remove`, `Clear`, `ContainsKey`, `TryGetValue`, `.ctor()`, and `.ctor(Int32)`, cleared automatically on `Sx::Shutdown()` via [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md).

---

## Complete Class, Struct, Constructor, Operator & Method Reference

### `Dictionary<K, V>::Entry`

Layout-matching entry struct for direct `_entries` traversal in `ForEach`:

```cpp
struct Entry {
    int32_t hashCode = -1;
    int32_t next     = -1;
    K       key{};
    V       value{};
};
```

---

### `Dictionary<K, V>::ValueProxy`

Lightweight read/write proxy returned by `dict[key]` while keeping `Dictionary<K, V>` pointer-sized and trivially copyable.

| Member | Signature | Behavior |
|---|---|---|
| Constructor | `constexpr ValueProxy(Dictionary<K, V> dict, K key) noexcept` | Captures handle + key |
| Write exact `V` | `const ValueProxy& operator=(const V& value) const` | Calls `dict_.Set(key_, value)` |
| Write proxy-to-proxy | `const ValueProxy& operator=(const ValueProxy& other) const` | Copies `dict_.Set(key_, other.Get())` |
| Write `Sx::Object` ergonomic | `template <typename U> const ValueProxy& operator=(U&& value) const` (`V == Sx::Object`) | Auto-converts strings, `u8"..."`, primitives, structs, nested dicts via [ManagedArg](ManagedArg.md) |
| Write convertible `U` | `template <typename U> const ValueProxy& operator=(U&& value) const` (`V != Sx::Object && is_convertible_v<U, V>`) | Converts e.g. `u8"val"` → `ByteArray`, `"str"` → `String` |
| `Get()` | `[[nodiscard]] V Get() const` | Calls `TryGet`; returns `V{}` if key is absent |
| `TryGet(V& outValue)` | `[[nodiscard]] bool TryGet(V& outValue) const` | Delegates to `dict_.TryGet(key_, outValue)` |
| `Exists()` | `[[nodiscard]] bool Exists() const` | Delegates to `dict_.ContainsKey(key_)` |
| Implicit read | `[[nodiscard]] operator V() const` | Returns `Get()` |
| Equality | `operator==(const V&)`, `operator==(const ValueProxy&)`, templated `operator==(const U&)` | Returns `true` only if key exists AND value compares equal (C++20 synthesizes `!=`) |

---

### `Sx::System::Dictionary<K, V>` (aliased as `Sx::Dictionary<K, V>`)

#### Constructors

| Constructor | Signature | Behavior |
|---|---|---|
| Default / Null | `constexpr Dictionary() noexcept = default`<br>`constexpr Dictionary(std::nullptr_t) noexcept` | Null handle |
| Raw VM pointer | `constexpr explicit Dictionary(Il2CppObject* raw) noexcept` | Non-owning wrap of managed `Dictionary<K, V>` |
| From `Sx::Object` | `constexpr explicit Dictionary(Sx::Object obj) noexcept` | Wraps `obj.Raw()` |
| C#-style braced pairs | `Dictionary(std::initializer_list<std::pair<ManagedArg<K>, ManagedArg<V>>> values)` | Defined in [ManagedArg.hpp](ManagedArg.md); allocates with checked capacity and calls `Set()` for each pair |

#### Handle Access & Extraction

| Method / Operator | Signature | Description |
|---|---|---|
| `Raw()` | `[[nodiscard]] constexpr Il2CppObject* Raw() const noexcept` | Extracts underlying `Il2CppObject*` |
| `AsObject()` | `[[nodiscard]] Sx::Object AsObject() const noexcept` | Upcasts to `Sx::Object` |
| `Valid()` / `operator bool()` | `[[nodiscard]] constexpr bool Valid() const noexcept` | `raw_ != nullptr` |
| `operator==` | `[[nodiscard]] constexpr bool operator==(const Dictionary& other) const noexcept` | Pointer identity (`raw_ == other.raw_`) |

#### Subscript, Iteration, Queries & Mutators

| Method / Operator | Signature | Description |
|---|---|---|
| `operator[](const K& key)` | `[[nodiscard]] ValueProxy operator[](const K& key) const` | Returns read/write `ValueProxy` |
| `operator[](KeyU&& key)` | Constrained to `K == Sx::Object` (`KeyU != Sx::Object`) | Auto-converts key via `ManagedArg<Sx::Object>` |
| `Count()` | `[[nodiscard]] int32_t Count() const noexcept` | Live entry count (`max(0, _count - _freeCount)`) |
| `Empty()` | `[[nodiscard]] bool Empty() const noexcept` | `Count() == 0` |
| `ForEach(Fn&& callback)` | `template <typename Fn> void ForEach(Fn&& callback) const` | Pins `_entries` and invokes `callback(key, value)` on live entries (CoreFX `next >= -1` / Mono `hashCode >= 0`); return `false` from a `bool`-returning lambda to break early |
| `TryGet(const K& key, V& outValue)` | `[[nodiscard]] bool TryGet(const K& key, V& outValue) const` | Calls cached managed `TryGetValue(key, out value)` |
| `ContainsKey(const K& key)` | `[[nodiscard]] bool ContainsKey(const K& key) const` | Calls cached managed `ContainsKey(key)` |
| `Set(const K& key, const V& value)` | `void Set(const K& key, const V& value) const` | Calls cached managed `set_Item(key, value)` |
| `Set(const K& key, U&& value)` | Constrained to `V == Sx::Object` (`U != Sx::Object`) | Auto-boxes/converts `value` via `ManagedArg<Sx::Object>` |
| `Remove(const K& key)` | `bool Remove(const K& key) const` | Calls cached managed `Remove(key)` |
| `Clear()` | `void Clear() const` | Calls cached managed `Clear()` |
| `New(int32_t capacity = 0)` | `[[nodiscard]] static Dictionary<K, V> New(int32_t capacity = 0)` | Inflates ``Dictionary`2<K, V>`` via [TypeMap](TypeMap.md), allocates, and invokes `.ctor(Int32)` or `.ctor()` |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Exact C#-Style `Dictionary<String, Array<byte>>` & Nested `Dictionary<String, Object>`

```cpp
#include "./SxIL2CPP_v2/include.h"

void BuildAndMutateDictionaries() {
    // 1. C#-style Dictionary<String, Array<byte>> with u8 byte array literals
    Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> blobs = {
        { "key",     u8"byte arr" },
        { "session", u8"tok_987654" },
    };

    // Ergonomic ValueProxy writes, reads, and existence checks
    blobs["key"] = u8"updated bytes";
    if (blobs["session"].Exists()) {
        Sx::ByteArray tok = blobs["session"]; // implicit ValueProxy -> ByteArray
        SX_LOG_INFO("Dict", "Session len=%zu", tok.Length());
    }

    // 2. Heterogeneous Dictionary<String, Object> with auto-boxing & nested dicts
    Sx::Dictionary<Sx::String, Sx::Object> config = {
        { "fpsCap",   144 },
        { "godMode",  true },
        { "profile",  "Speedrun" },
        { "rawKey",   u8"\xCA\xFE\xBA\xBE" },
        { "graphics", {
            { "fov",    105.0f },
            { "vsync",  false },
        } },
    };

    // Pin if stored across frames
    Sx::GcRoot<Il2CppObject> pinnedCfg(config.Raw());
}
```

### Example 2: Iterating a Live Game `Dictionary<int32_t, Il2CppObject*>` & `Delegate` Interop

```cpp
void DumpPlayerMap(Il2CppObject* rawPlayersDict) {
    Sx::Dictionary<int32_t, Sx::Object> players(rawPlayersDict);
    SX_LOG_INFO("Players", "Live count: %d", players.Count());

    // Early-exit ForEach (return false stops iteration immediately)
    players.ForEach([](int32_t netId, Sx::Object player) -> bool {
        if (!player.Valid()) return true;
        SX_LOG_INFO("Players", "NetID=%d Ptr=%p", netId, player.Raw());
        return netId < 1000;
    });

    // Safe TryGet lookup
    Sx::Object host{};
    if (players.TryGet(1, host)) {
        SX_LOG_INFO("Players", "Host object: %p", host.Raw());
    }
}

// Pass a Dictionary<String, Object> directly through a ManagedCallback Action/Func!
auto onConfigChanged = Sx::ManagedCallback::CreateAction<Sx::Dictionary<Sx::String, Sx::Object>>(
    [](Sx::Dictionary<Sx::String, Sx::Object> cfg) {
        if (cfg["godMode"].Exists()) {
            SX_LOG_INFO("Config", "godMode key updated");
        }
    });
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **`ForEach` requires exact `Entry` field layout**: `Dictionary<K, V>::Entry` assumes standard `{ int32_t hashCode; int32_t next; K key; V value; }` layout (with C++ natural alignment matching IL2CPP for `K` and `V`). For exotic struct keys with `[StructLayout(Pack=...)]` or custom alignment, prefer managed `TryGet` / `ContainsKey` or inspect via [Field](../03%20-%20API%20&%20Reflection/Field.md) / [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md).
> - **Proxy `operator==` with missing keys**: `dict["missing"] == 0` returns **`false`** (not `true`), because `ValueProxy::operator==` checks `TryGet` first — preventing false positives against default-constructed `V{}`.
> - **Mutating inside `ForEach`**: Calling `Set()` or `Remove()` inside a `ForEach` callback may resize `_entries` and invalidate the raw `Entry*` pointer. Collect keys to mutate into a `std::vector<K>` first, then mutate after `ForEach` returns.

> [!TIP]
> **Performance Tip**
> `Count()` and `ForEach()` read directly from `RuntimeLayout::dictionary` offsets with zero managed method calls. Use `ForEach` for full-table ESP/entity scans and `TryGet` / `operator[]` for O(1) keyed lookups.

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Related System Types**: [ManagedArg](ManagedArg.md), [TypeMap](TypeMap.md), [String & SmallCStr](String%20&%20SmallCStr.md), [Array & ByteArray](Array%20&%20ByteArray.md), [List](List.md), [HashSet Queue Stack](HashSet%20Queue%20Stack.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md)
- **Core & GC**: [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md), [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)
- **API & Tooling**: [Class](../03%20-%20API%20&%20Reflection/Class.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md), [Watch & FieldWatcher](../07%20-%20Dumpers%20Binary%20&%20Tooling/Watch%20&%20FieldWatcher.md)
- **Concepts**: [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md), [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md), [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
