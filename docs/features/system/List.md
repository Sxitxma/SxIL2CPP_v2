# Sx::List & PinnedListView

`Sx::List<T>` wraps C#'s `System.Collections.Generic.List<T>`, and `Sx::System::PinnedListView<T>` is an RAII pinned snapshot of its backing array. They are mainly used to read, iterate, and modify dynamic Unity lists safely without hardcoded internal offsets.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/List.hpp`

## Quick Examples

### 1. Create a list C#-style and modify elements

```cpp
Sx::List<Sx::String> names = { "Alpha", "Beta" };        // Allocates C# List<string>
names.Add("Gamma");                                      // Calls cached List<T>.Add
names.push_back("Delta");                                // Alias for Add

names[1] = "Bravo";                                      // ElementProxy: GC write barrier + _version bump
names.Set(0, "Alpha2");                                  // Explicit bounds-checked write + _version bump
if (names.Contains("Gamma")) {
    names.RemoveAt(0);
}
```

### 2. Iterate safely with range-for or `Pin()` for heavy work

```cpp
Sx::List<Sx::Object> players = manager.GetField<Sx::List<Sx::Object>>("players");

// Quick range-for: begin() takes one consistent snapshot of _items and _size
for (Sx::Object p : players) {
    if (p) SX_LOG_DEBUG("P", "%s", p.Prop<Sx::String>("name").ToSmallUtf8().c_str());
}

// Pin() returns PinnedListView<T> so GC cannot move or collect the backing array mid-loop
if (auto pinned = players.Pin()) {
    for (Sx::Object p : pinned) {
        if (p) ProcessPlayer(p);
    }
}
```

### 3. Build a mixed `List<Sx::Object>` with auto-boxing

```cpp
Sx::List<Sx::Object> args = Sx::List<Sx::Object>::New(4);
args.Add(100);                                           // Auto-boxed System.Int32
args.Add("spawn");                                       // Auto-converted System.String
args.Add(u8"data");                                      // Auto-converted System.Byte[]
args.Add(Sx::System::Vector3{ 0.0f, 5.0f, 0.0f });       // Auto-boxed Vector3
```

### 4. Extract raw pointers and pass to C# methods

```cpp
Sx::List<int32_t> ids = { 10, 20, 30 };
Il2CppObject* rawList = ids.Raw();                       // Raw pointer for hooks or C-API
Sx::GcRoot<Il2CppObject> root(ids.Raw());                // Keep alive across frames
Sx::List<int32_t> fromRoot(root.Get());                  // Re-wrap raw Il2CppObject*

syncMethod.Invoke<void>(networkObj, ids);                // Auto-unwraps Sx::List<T>
syncMethod.Invoke<void>(networkObj, root);               // Auto-unwraps GcRoot too
```

## Key APIs

| API | What it does |
|---|---|
| `List<T>::New(capacity = 0)` / `{ ... }` | Allocates and constructs a managed `List<T>`. |
| `Raw()` / `Valid()` / `AsObject()` | Extracts `Il2CppObject*`, checks non-null, or returns `Sx::Object`. |
| `Count()` / `Capacity()` / `Empty()` / `Items()` | Reads `_size`, backing capacity, empty state, or backing `Array<T>`. |
| `At(index)` / `operator[](index)` / `Set(index, value)` | Element read/write; `Set()` and `operator[]` (`ElementProxy` for managed refs, `T&` for values) enforce GC write barriers and `_version` bumps. |
| `Add(val)` / `push_back(val)` / `RemoveAt(i)` / `Clear()` / `Contains(val)` | Calls cached managed `List<T>` methods (`Add` auto-boxes when `T == Sx::Object`). |
| `AsSpan()` / `begin()` / `end()` / `ToVector()` | Snapshot `std::span<T>`, non-torn range-for iteration, or copy to `std::vector<T>`. |
| `Pin()` → `PinnedListView<T>` | Move-only RAII `GcPinned<Il2CppArray>` view (`Data()`, `Span()`, `Size()`, `At()`, `Set()`, `operator[]`, `Release()`, range-for). |

## Good to Know

- For managed handle elements, `list[i] = val` returns a write-barrier `ElementProxy` that calls `Set(i, val)` and bumps `_version` automatically (and `AsSpan()` / `begin()` expose `const T` so raw spans cannot bypass the GC write barrier).
- Keep `PinnedListView<T>` scopes short — it pins the backing array in the GC heap until it leaves scope or `Release()` is called.
- `Sx::List<T>` is a non-owning handle (`sizeof == void*`); wrap `list.Raw()` in `Sx::GcRoot<Il2CppObject>` to store it across frames.

## See Also

- [`Sx::Array<T>`](Array.md)
- [`Sx::Dictionary<K, V>`](Dictionary.md)
- [`Sx::GcPinned`](../core/GcHandle.md)
- [`ManagedArg<T>`](ManagedArg.md)
- [Back to All Features](../../APIReference.md)
