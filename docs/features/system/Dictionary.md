# Sx::Dictionary

`Sx::Dictionary<K, V>` is a pointer-sized handle wrapping C#'s `System.Collections.Generic.Dictionary<K, V>`. It is mainly used to read game lookup tables, iterate live entries cleanly, and build key-value payloads using C#-style initialization and `dict[key]` access.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/Dictionary.hpp`

## Quick Examples

### 1. Create dictionaries C#-style (including nested byte arrays and `Object`)

```cpp
Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> d = {
    { "key", u8"byte arr" },
    { "sig", u8"ok" }
};

// Dictionary<string, object> auto-boxes primitives, structs, strings, bytes, and nested dicts
Sx::Dictionary<Sx::String, Sx::Object> rpc = {
    { "id", 7 },
    { "tag", "join" },
    { "meta", { { "ver", 2 }, { "region", "us" } } }
};
```

### 2. Read and modify entries with `operator[]`, `TryGet`, `Set`, and `Remove`

```cpp
Sx::Dictionary<Sx::String, int32_t> scores = { { "Alice", 10 }, { "Bob", 20 } };

scores["Alice"] = 25;                                    // ValueProxy write (calls Set)
scores["Cara"]  = scores["Bob"];                         // Proxy-to-proxy copy

int32_t bobScore = 0;
if (scores.TryGet("Bob", bobScore)) {                    // Safe lookup via TryGetValue
    SX_LOG_INFO("Score", "Bob=%d", bobScore);
}

if (scores.ContainsKey("Alice")) {
    scores.Remove("Alice");
}
```

### 3. Iterate live entries with `ForEach`

```cpp
// Skips deleted/free slots automatically; return false to stop early
scores.ForEach([](Sx::String key, int32_t value) {
    SX_LOG_DEBUG("Entry", "%s = %d", key.ToSmallUtf8().c_str(), value);
    return value < 100;                                  // Optional bool stops iteration early
});
```

### 4. Get the raw pointer, root it, and pass to C# methods

```cpp
Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> headers = { { "cmd", u8"go" } };
Il2CppObject* rawDict = headers.Raw();                   // Raw pointer for hooks or C-API
Sx::Object    asObj   = headers.AsObject();              // Il2CppObject* view

Sx::GcRoot<Il2CppObject> root(headers.Raw());            // Keep alive across frames
Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> wrapped(root.Get());

sendMethod.Invoke<void>(client, headers);                // Auto-unwraps Sx::Dictionary<K, V>
sendMethod.Invoke<void>(client, root);                   // Auto-unwraps GcRoot too
```

## Key APIs

| API | What it does |
|---|---|
| `Dictionary<K, V>::New(capacity = 0)` / `{ {k, v}, ... }` | Allocates and initializes a managed `Dictionary<K, V>`. |
| `Raw()` / `Valid()` / `AsObject()` | Returns `Il2CppObject*`, checks non-null, or views as `Sx::Object`. |
| `operator[](key)` → `ValueProxy` | Subscript read/write proxy (`=`, `Get()`, `TryGet(out)`, `Exists()`, `operator V`, `==`). |
| `TryGet(key, outVal)` / `ContainsKey(key)` | Safe managed lookup (`TryGetValue` / `ContainsKey`) without throwing. |
| `Set(key, val)` / `Remove(key)` / `Clear()` | Calls cached managed `set_Item`, `Remove`, and `Clear` (`Set` auto-boxes when `V == Sx::Object`). |
| `Count()` / `Empty()` | Returns the true live count (`_count - _freeCount`). |
| `ForEach(callback)` | Iterates live `(K, V)` entries safely; returning `false` stops early. |

## Good to Know

- `Count()` subtracts `_freeCount` from `_count`, so it stays accurate even after entries have been removed.
- `ForEach()` pins `_entries` with `GcPinned` and handles both Mono (`hashCode < 0`) and Unity 2021.2+/CoreFX (`next < -1`) free slots automatically — do not add or remove entries from inside the `ForEach` callback.
- `Sx::Dictionary<K, V>` is non-owning (`sizeof == void*`); store `dict.Raw()` in `Sx::GcRoot<Il2CppObject>` to keep it alive across frames.

## See Also

- [`ManagedArg<T>`](ManagedArg.md)
- [`Sx::List<T>`](List.md)
- [`HashSet / Queue / Stack`](Collections.md)
- [`Sx::GcRoot`](../core/GcHandle.md)
- [Back to All Features](../../APIReference.md)
