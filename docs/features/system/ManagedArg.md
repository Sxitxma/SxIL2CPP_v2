# Sx::ManagedArg

`Sx::ManagedArg<T>` is a lightweight converter that lets you write C#-style brace literals and pass normal C++ values where managed handles or `System.Object` are expected. It is mainly used to initialize managed collections cleanly and auto-box values into `Sx::Object`.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/ManagedArg.hpp`

## Quick Examples

### 1. Build nested C# collections with C#-style brace literals

```cpp
Sx::Array<int32_t> nums = { 10, 20, 30 };
Sx::List<Sx::String> tags = { "boss", "elite", "flying" };

// u8"..." converts directly into Sx::Array<Sx::byte> (System.Byte[])
Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> packets = {
    { "ping", u8"hello" },
    { "auth", u8"token_123" }
};
```

### 2. Auto-box mixed values into `Dictionary<String, Object>`

```cpp
// ManagedArg<Sx::Object> converts strings, byte literals, primitives, structs, and nested dicts
Sx::Dictionary<Sx::String, Sx::Object> payload = {
    { "id", 42 },
    { "ready", true },
    { "name", "PlayerOne" },
    { "bytes", u8"raw" },
    { "pos", Sx::System::Vector3{ 1.0f, 2.0f, 3.0f } },
    { "meta", { { "ver", 2 }, { "env", "prod" } } }
};
```

### 3. Box a value directly and pass it to a C# method

```cpp
// Convert any C++ primitive, string, or math struct into a boxed Sx::Object
Sx::Object boxedInt = Sx::ManagedArg<Sx::Object>(99).Get();
Sx::Object boxedVec = Sx::ManagedArg<Sx::Object>(Sx::System::Vector2{ 4.0f, 8.0f }).Get();

Il2CppObject* rawObj = boxedInt.Raw();
sendEventMethod.Invoke<void>(dispatcher, "score", boxedInt);
```

### 4. Write helper functions that accept either C++ or managed arguments

```cpp
void LogSetting(Sx::ManagedArg<Sx::String> key, Sx::ManagedArg<Sx::Object> value) {
    Sx::String managedKey = key.Get();       // Accepts "fps", std::string, or Sx::String
    Sx::Object managedVal = value.Get();     // Accepts int, bool, "str", u8"bytes", or handles
    setConfigMethod.Invoke<void>(configObj, managedKey, managedVal);
}

// Callers can pass plain C++ literals directly
LogSetting("max_fps", 120);
LogSetting("region", "eu-west");
```

## Key APIs

| API | What it does |
|---|---|
| `ManagedArg<T>::Get()` / `operator T()` | Returns the wrapped or converted managed value `T`. |
| `ManagedArg<Sx::String>` | Accepts `"utf8"`, `std::string_view`, `std::string`, `Il2CppString*`, `Sx::String`, or `nullptr`. |
| `ManagedArg<Sx::Array<T>>` | Accepts `{ ... }`, `std::span<const T>`, `Il2CppArray*`, and `u8"..."` when `T == uint8_t`. |
| `ManagedArg<Sx::List<T>>` / `Dictionary<K, V>` | Accepts `{ ... }` initializer lists, `Il2CppObject*`, handles, or `nullptr`. |
| `ManagedArg<Sx::HashSet<T>>` / `Queue<T>` / `Stack<T>` | Defined in `Collections.hpp`; enables nested `{ ... }` literals for sets, queues, and stacks. |
| `ManagedArg<Sx::Object>` | Accepts handles, raw pointers, UTF-8 strings (→ `String`), `u8` strings / byte spans (→ `ByteArray`), nested `{k, v}` dicts, or value types (→ `Object::Box`). |

## Good to Know

- Objects created by `ManagedArg` are normal GC-collectible managed allocations — there are zero permanent GC handle leaks.
- If you need to keep a created object alive across frames, store its `.Raw()` pointer in an `Sx::GcRoot<Il2CppObject>`.
- Boxing custom C++ structs via `ManagedArg<Sx::Object>` requires specializing `Sx::System::TypeMapTraits<YourStruct>`.

## See Also

- [`TypeMap`](TypeMap.md)
- [`Sx::String`](String.md)
- [`Sx::Dictionary<K, V>`](Dictionary.md)
- [`Sx::GcRoot`](../core/GcHandle.md)
- [Back to All Features](../../APIReference.md)
