# Sx::Array & ByteArray

`Sx::Array<T>` is a pointer-sized handle wrapping IL2CPP's managed `T[]` (`Il2CppArray*`), and `Sx::ByteArray` is an alias for `Sx::Array<uint8_t>`. It is mainly used to create, inspect, and update contiguous C# arrays and raw byte buffers across all Unity versions.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/Array.hpp`

## Quick Examples

### 1. Create arrays C#-style and work with `ByteArray`

```cpp
Sx::Array<int32_t> scores = { 100, 250, 500 };           // System.Int32[]
Sx::Array<Sx::String> tags = { "Player", "Ally" };       // System.String[]

// System.Byte[] from C++20 u8 literal, string_view, or byte span
Sx::ByteArray payload = u8"hello_packet";
Sx::ByteArray fromStr = Sx::ByteArray::FromString("abc");
std::string   text    = payload.ToString();
```

### 2. Read, modify, and copy elements safely

```cpp
Sx::Array<Sx::String> names = Sx::Array<Sx::String>::New(3);
names[0] = "Alpha";                                      // ElementProxy runs GC write barrier automatically
names.Set(1, "Beta");                                    // Explicit bounds-checked write + GC write barrier

Sx::String first = names.At(0);                          // Bounds-checked read (returns {} if OOB)
Sx::Array<Sx::String> backup = names.Clone();            // Allocates a matching copy
std::vector<Sx::String> copy = names.ToVector();
```

### 3. Iterate directly with range-for or `std::span<T>`

```cpp
Sx::Array<float> weights = enemyObj.GetField<Sx::Array<float>>("weights");
float total = 0.0f;
for (float w : weights) {                                // Null-safe begin()/end()
    total += w;
}

std::span<float> view = weights.AsSpan();                // Zero-copy contiguous view
```

### 4. Get the raw pointer, pin across frames, and pass to C# methods

```cpp
Sx::ByteArray data = u8"save_v1";
Il2CppArray*  rawArr = data.Raw();                       // Raw pointer for hooks or C-API
Sx::Object    asObj  = data.AsObject();                  // Il2CppObject* view

Sx::GcRoot<Il2CppArray> root(data.Raw());                // Keep alive across frames
Sx::ByteArray restored(root.Get());                      // Re-wrap raw Il2CppArray*

uploadMethod.Invoke<void>(netClient, data);              // Auto-unwraps Sx::Array<T>
uploadMethod.Invoke<void>(netClient, root);              // Auto-unwraps GcRoot too
```

## Key APIs

| API | What it does |
|---|---|
| `Array<T>::New(count)` / `New(span)` / `{ ... }` | Allocates a new GC-collectible C# `T[]` array. |
| `Raw()` / `Valid()` / `AsObject()` | Gets `Il2CppArray*`, checks non-null, or views as `Sx::Object`. |
| `Length()` / `Empty()` | Returns element count using runtime-probed array layout offsets. |
| `Data()` / `AsSpan()` / `begin()` / `end()` | Direct pointer, `std::span` (`const T` for managed ref elements), and null-safe range-for iteration. |
| `At(index)` / `operator[](index)` | `At()` is bounds-checked; `operator[]` returns a GC-barrier `ElementProxy` for managed refs and `T&` for value types. |
| `Set(index, value)` | Bounds-checked write that automatically runs `GcWriteField` for managed handles and pointers. |
| `ToVector()` / `Clone()` / `ElementClass()` | Copies into `std::vector<T>`, clones the managed array, or returns the element `Sx::Class`. |
| `ByteArray::FromBytes` / `FromString` / `FromUtf8` / `ToString` | Byte-array helpers available when `T == uint8_t` (`Sx::ByteArray`). |

## Good to Know

- For managed references (`Sx::String`, `Sx::Object`, `Il2CppObject*`), both `arr[i] = val` (via `ElementProxy`) and `arr.Set(i, val)` run Unity's `GcWriteField` write barrier automatically, while `AsSpan()` / `begin()` expose `const T` so raw spans cannot bypass the barrier.
- `Sx::Array<T>` is a non-owning handle — store `arr.Raw()` in `Sx::GcRoot<Il2CppArray>` (or `Sx::GcPinned<Il2CppArray>` while holding raw `Data()` pointers across heavy work) if it must survive across frames.
- `Length()` and `Data()` use `Sx::Layout()` automatically, so they work across Unity 2018 through Unity 6+.

## See Also

- [`Sx::List<T>`](List.md)
- [`ManagedArg<T>`](ManagedArg.md)
- [`Sx::GcRoot` & `GcPinned`](../core/GcHandle.md)
- [`Sx::Method`](../api/Method.md)
- [Back to All Features](../../APIReference.md)
