---
title: List
tags:
  - system
  - list
  - collections
  - gc
  - pinning
aliases:
  - List<T>
  - PinnedListView
  - Sx::List
  - Sx::System::List
  - Sx::System::PinnedListView
layer: system
header: include/SxIL2CPP/System/List.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `List<T>` & `PinnedListView<T>`

> [!NOTE]
> **Plain-English Overview**
> `Sx::System::List<T>` (aliased as `Sx::List<T>` in `include.h`) is a pointer-sized, trivially copyable `ManagedHandle` wrapping ``System.Collections.Generic.List`1<T>``. It combines **fast direct reads** through dynamically probed `RuntimeLayout::list` offsets (`_items`, `_size`, `_version`), **non-torn snapshot iteration** (`AsSpan()`, `begin()`/`end()`), **RAII GC-pinned snapshots** via `Pin()` → `PinnedListView<T>`, C#-style `{...}` initialization, and **lock-free per-class cached managed mutators** (`Add`, `push_back`, `Clear`, `RemoveAt`, `Contains`).

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **ABI**: `static_assert` verified: `sizeof(List<T>) == sizeof(void*)`, `std::is_trivially_copyable_v<List<T>>`, satisfies `Sx::ManagedHandle`.
> - **Zero hardcoded offsets**: Reads `_items`, `_size`, and `_version` using 3-tier probed `Layout().list` (survives BeeByte/obfuscated corlib field names — see [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md)).
> - **Non-torn range-for**: `begin()` captures a single consistent `std::span<T>` (`min(Count(), Items().Length())`) and `end()` returns an `EndSentinel`, so iterating `for (auto& x : list)` never dereferences mismatched `_items`/`_size` pairs if another thread resizes the list.
> - **RAII GC Pinning (`Pin()`)**: `List<T>::Pin()` allocates a `Sx::GcPinned<Il2CppArray>` handle on the backing `_items` array and returns a move-only `PinnedListView<T>`, keeping the buffer pinned and immune to GC collection/relocation across heavy native work.
> - **Write Barrier & `_version` Bump (`Set` & `ElementProxy`)**: Both `Set(index, value)` and `operator[]` (`ElementProxy` for managed reference slots) delegate to `Array<T>::Set()` (routing VM object pointers and `ManagedHandle`s through `Sx::GcWriteField`) AND increment `_version` so managed enumerators observe the mutation cleanly, while `AsSpan()`/`begin()` expose `const T` for reference elements and `Iterator` retains `Il2CppArray* holdArray_` on the stack (`GC_all_interior_pointers = 0`).
> - **Lock-Free Method Cache**: `Detail::ListMethodCache` (128-slot seqlock-protected open-addressed table keyed by `Il2CppClass*`) caches `Add`, `Clear`, `RemoveAt`, `Contains`, `.ctor()`, and `.ctor(Int32)`, and clears automatically on `Sx::Shutdown()` via `RegisterShutdownHook` (see [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md)).

---

## Complete Class, Constructor, Operator & Method Reference

### `Sx::System::PinnedListView<T>` (alias `List<T>::PinnedView`)

Move-only RAII view holding a `Sx::GcPinned<Il2CppArray>` + `std::span<T>`. Copy constructor and copy assignment are deleted.

| Member | Signature | Description |
|---|---|---|
| Type alias | `using value_type = T;` | Element type |
| Constructors | `constexpr PinnedListView() noexcept = default`<br>`PinnedListView(Sx::GcPinned<Il2CppArray> root, std::span<T> slice) noexcept`<br>`PinnedListView(PinnedListView&&) noexcept` | Move-only RAII owner; releases pin on destruction |
| `begin()` / `end()` | `[[nodiscard]] T* begin() const noexcept` / `end()` | Range-for iteration over pinned slice |
| `Data()` / `Span()` | `[[nodiscard]] T* Data() const noexcept`<br>`[[nodiscard]] std::span<T> Span() const noexcept` | Direct access to pinned buffer |
| `Size()` / `size()` | `[[nodiscard]] size_t Size() const noexcept` / `size()` | Active element count captured at `Pin()` time |
| `Empty()` | `[[nodiscard]] bool Empty() const noexcept` | `span_.empty()` |
| `Valid()` / `operator bool()` | `[[nodiscard]] bool Valid() const noexcept` | Returns `root_.Valid()` |
| `operator[](size_t)` | `[[nodiscard]] decltype(auto) operator[](size_t index) const noexcept` | Returns write-barrier `ElementProxy` for managed refs, or unchecked `T&` for value types |
| `At(size_t)` / `Set(size_t, const T&)` | `[[nodiscard]] T At(size_t index) const noexcept`<br>`void Set(size_t index, const T& value) const noexcept` | Bounds-checked copy (`T{}` if OOB) / GC-barrier-safe write |
| `Release()` | `void Release() noexcept` | Early-unpins the backing array and empties the span |

---

### `Sx::System::List<T>` (aliased as `Sx::List<T>`)

#### Type Aliases & Nested Types

- `using value_type = T;`
- `using PinnedView = PinnedListView<T>;`
- `struct EndSentinel {};`
- `class Iterator` (`std::forward_iterator_tag`; provides `operator*`, `operator->`, pre/post `operator++`, `operator==(const Iterator&)`, `operator==(EndSentinel)`).

#### Constructors

| Constructor | Signature | Behavior |
|---|---|---|
| Default / Null | `constexpr List() noexcept = default`<br>`constexpr List(std::nullptr_t) noexcept` | Null handle |
| Raw VM pointer | `constexpr explicit List(Il2CppObject* raw) noexcept` | Non-owning wrap of managed `List<T>` instance |
| From `Sx::Object` | `constexpr explicit List(Sx::Object obj) noexcept` | Wraps `obj.Raw()` |
| C#-style braced list | `List(std::initializer_list<ManagedArg<T>> values)` | Defined in [ManagedArg.hpp](ManagedArg.md); allocates with exact capacity and invokes `Add()` for each element |

#### Handle Access, Storage Inspection & Pinning

| Method / Operator | Signature | Description |
|---|---|---|
| `Raw()` | `[[nodiscard]] constexpr Il2CppObject* Raw() const noexcept` | Extracts underlying `Il2CppObject*` |
| `AsObject()` | `[[nodiscard]] Sx::Object AsObject() const noexcept` | Upcasts to `Sx::Object` |
| `Valid()` / `operator bool()` | `[[nodiscard]] constexpr bool Valid() const noexcept` | `raw_ != nullptr` |
| `operator==` | `[[nodiscard]] constexpr bool operator==(const List& other) const noexcept` | Pointer identity (`raw_ == other.raw_`) |
| `Items()` | `[[nodiscard]] Array<T> Items() const noexcept` | Reads internal `_items` backing `Array<T>` via `Layout().list.items` |
| `Count()` | `[[nodiscard]] int32_t Count() const noexcept` | Reads internal `_size` clamped to `>= 0` via `Layout().list.size` |
| `Capacity()` | `[[nodiscard]] int32_t Capacity() const noexcept` | Backing array length (`Items().Length()`, or `0` if invalid) |
| `Empty()` | `[[nodiscard]] bool Empty() const noexcept` | `Count() == 0` |
| `AsSpan()` | `[[nodiscard]] std::span<T> AsSpan() const noexcept` | Consistent snapshot span (`min(Count(), Items().Length())`) |
| `Pin()` | `[[nodiscard]] PinnedListView<T> Pin() const noexcept` | Pins backing `_items` array in a `Sx::GcPinned<Il2CppArray>` and returns move-only `PinnedListView<T>` |

#### Element Access, Iteration & Managed Mutators

| Method / Operator | Signature | Notes |
|---|---|---|
| `At(int32_t index)` | `[[nodiscard]] T At(int32_t index) const noexcept` | Bounds-checked read via `AsSpan()` (`T{}` if out of range) |
| `operator[](int32_t index)` | `[[nodiscard]] decltype(auto) operator[](int32_t index) const noexcept` | Returns write-barrier + `_version`-bumping `ElementProxy` for managed reference slots, or `T&` for value types |
| `Set(int32_t index, const T& value)` | `void Set(int32_t index, const T& value) const noexcept` | Bounds-checked write via `Array::Set` (GC write barrier) + increments `_version` |
| `Add(const T& value)` | `void Add(const T& value) const` | Calls cached managed `List<T>.Add(T)` |
| `push_back(const T& value)` | `void push_back(const T& value) const` | STL-style alias for `Add(value)` |
| `Add(U&& value)` / `push_back(U&& value)` | Constrained to `T == Sx::Object` (`U != Sx::Object`) | Auto-converts via `ManagedArg<Sx::Object>` (strings, `u8"..."`, structs, boxed primitives, handles) |
| `Clear()` | `void Clear() const` | Calls cached managed `List<T>.Clear()` |
| `RemoveAt(int32_t index)` | `void RemoveAt(int32_t index) const` | Bounds-checked; calls cached managed `List<T>.RemoveAt(int)` |
| `Contains(const T& value)` | `[[nodiscard]] bool Contains(const T& value) const` | Calls cached managed `List<T>.Contains(T)` |
| `begin()` / `end()` | `[[nodiscard]] Iterator begin() const noexcept`<br>`[[nodiscard]] constexpr EndSentinel end() const noexcept` | Single-snapshot range-for iteration |
| `ToVector()` | `[[nodiscard]] std::vector<T> ToVector() const` | Copies live slice into `std::vector<T>` |

#### Static Factory

| Factory | Signature | Behavior |
|---|---|---|
| `New` | `[[nodiscard]] static List<T> New(int32_t capacity = 0)` | Inflates ``List`1<T>`` via `ToIl2CppClass<List<T>>()`, allocates via `il2cpp_object_new`, and invokes cached `.ctor(Int32)` (when `capacity > 0`) or `.ctor()` |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Pinning a Live Entity List During ESP Snapshot Collection

```cpp
#include "./SxIL2CPP_v2/include.h"

void CollectEnemiesSafely(Il2CppObject* rawEnemyList) {
    Sx::List<Sx::Object> enemies(rawEnemyList);
    if (!enemies.Valid() || enemies.Empty()) return;

    // Pin backing array so Boehm/incremental GC cannot collect or relocate _items mid-scan
    if (auto pinned = enemies.Pin()) {
        for (Sx::Object enemy : pinned) {
            if (!enemy.Valid()) continue;
            // Perform heavy reflection/transform reads safely while pinned
            Sx::String name = getNameMethod.Invoke<Sx::String>(enemy);
            SX_LOG_INFO("ESP", "Enemy: %s", name.ToSmallUtf8().c_str());
        }
    } // PinnedListView releases GcPinned<Il2CppArray> automatically here
}
```

### Example 2: C#-Style `List<T>` Creation, Boxing & `ManagedCallback` Interop

```cpp
// 1. C#-style initialization
Sx::List<Sx::String>  tags    = { "Boss", "Elite", "MiniBoss" };
Sx::List<Sx::Object>  mixed   = { "Wave1", 42, true, u8"\x01\x02" };
mixed.push_back(Sx::System::Vector3{ 10.0f, 0.0f, 5.0f }); // auto-boxed via ManagedArg<Sx::Object>!

// 2. Extracting raw pointers or rooting across frames
Sx::GcRoot<Il2CppObject> persistentTags(tags.Raw());

// 3. Receiving List<T> inside a zero-JIT Action<List<String>> callback
auto onTagsUpdated = Sx::ManagedCallback::CreateAction<Sx::List<Sx::String>>(
    [](Sx::List<Sx::String> updated) {
        for (Sx::String t : updated) {
            if (t == "Boss") {
                SX_LOG_INFO("Tags", "Boss tag detected!");
            }
        }
    });
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **`Pin()` pins the backing array, not future resizes**: If managed code calls `Add()` and triggers a capacity resize while you hold `PinnedListView<T>`, your pinned view safely continues iterating the **pre-resize** array snapshot without UAF, while the `List<T>` moves to a new backing array.
> - **Don't hold `PinnedListView<T>` indefinitely**: Pinning blocks GC relocation of the backing buffer. Release it (or let it go out of scope) as soon as the scan completes.
> - **GC-safe subscripting (`ElementProxy`)**: For managed handles and VM object pointers, `list[i] = str` returns an `ElementProxy` that calls `list.Set(i, str)` so both `Sx::GcWriteField` and `_version` bump execute automatically.

> [!TIP]
> **Performance Tip**
> `Count()`, `Capacity()`, `Items()`, `AsSpan()`, `At()`, and `begin()`/`end()` read directly from `RuntimeLayout::list` offsets without invoking IL2CPP methods — ideal for high-frequency loops. Only mutators (`Add`, `RemoveAt`, `Clear`) and `Contains` cross into `il2cpp_runtime_invoke`, and their `MethodInfo*` pointers are cached lock-free per `Il2CppClass*`.

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Related System Types**: [Array & ByteArray](Array%20&%20ByteArray.md), [Dictionary](Dictionary.md), [HashSet Queue Stack](HashSet%20Queue%20Stack.md), [TypeMap](TypeMap.md), [ManagedArg](ManagedArg.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md)
- **Core & GC**: [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md), [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md)
- **API & Unity**: [Class](../03%20-%20API%20&%20Reflection/Class.md), [Method](../03%20-%20API%20&%20Reflection/Method.md), [Object](../03%20-%20API%20&%20Reflection/Object.md), [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md)
- **Concepts & Recipes**: [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md), [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md), [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)
