# Call & Handle Marshaling (`Marshal`)

`Marshal.hpp` provides the conversion helpers in `Sx::Detail` that translate between C++ types (`ManagedHandle`, `GcRoot`/`GcPinned`, `const char*`/`std::string`/`std::string_view`, values) and raw IL2CPP pointers for both direct native calls and `il2cpp_runtime_invoke`. Most code uses it indirectly through `Bindings` or `Method`, but you can call it directly when writing custom low-level invocation wrappers.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/Marshal.hpp`

## Quick Examples

### 1. Convert between `Il2CppString*` and UTF-8 `std::string`

```cpp
#include "./SxIL2CPP_v2/core.h"

std::string RoundTripName(std::string_view utf8) {
    Il2CppString* managed = Sx::Detail::AllocManagedString(utf8.data(), utf8.size());
    return Sx::Detail::ManagedStringToUtf8(managed); // Handles UTF-16 surrogate pairs
}
```

### 2. Marshal arguments for `il2cpp_runtime_invoke` with `MarshalScope`

```cpp
#include "./SxIL2CPP_v2/core.h"

int CallRuntimeMethod(const MethodInfo* method, Il2CppObject* obj, std::string_view key) {
    // Keeps temporary Il2CppString* arguments rooted for the duration of the call
    Sx::Detail::MarshalScope<1> scope;
    int fallback = 42;
    void* params[2] = {
        Sx::Detail::MarshalRuntimeArg(key, scope),
        Sx::Detail::MarshalRuntimeArg(fallback, scope),
    };
    Il2CppException* exc = nullptr;
    Il2CppObject* ret = Sx::GetExports().il2cpp_runtime_invoke(method, obj, params, &exc);
    return exc ? 0 : Sx::Detail::UnwrapRuntimeReturn<int>(ret);
}
```

### 3. Unwrap any handle or pointer into a raw `Il2CppObject*`

```cpp
#include "./SxIL2CPP_v2/core.h"

template <typename Obj>
Il2CppObject* ExtractRaw(const Obj& handleOrPtr) noexcept {
    // Accepts ManagedHandle, GcRoot/GcPinned, raw pointers, or nullptr
    return Sx::Detail::UnwrapObject(handleOrPtr);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Detail::ToRawHandle(h)` / `FromRawHandle<H>(p)` | Converts between any `Sx::ManagedHandle` and raw `Il2CppObject*` / `void*`. |
| `Sx::Detail::UnwrapObject(obj)` | Unwraps a `ManagedHandle`, `GcRoot`/`GcPinned`, raw pointer, or `nullptr` into `Il2CppObject*`. |
| `Sx::Detail::ManagedStringToUtf8(str)` / `AllocManagedString(data, len)` | Converts `Il2CppString*` (UTF-16) to UTF-8 `std::string` and allocates new managed strings. |
| `Sx::Detail::MarshalScope<Capacity>` | Stack-allocated `GcRoot<Il2CppString>` array keeping temporary string args alive during a call (`Capacity = 0` is zero-overhead). |
| `Sx::Detail::MarshalRuntimeArg(arg, scope)` | Packs a C++ arg into the `void*` slot expected by `il2cpp_runtime_invoke`. |
| `Sx::Detail::MarshalDirectArg(arg, scope)` | Converts a C++ arg for a direct `MethodInfo::methodPointer` native call. |
| `Sx::Detail::DirectReturnTypeT<R>` / `UnwrapDirectReturn<R>(rawRet)` | Maps C++ return type `R` to the native ABI return type and wraps the result back into `R`. |
| `Sx::Detail::UnwrapRuntimeReturn<R>(retObj)` | Unboxes value types, converts `std::string`, or wraps `ManagedHandle` from `il2cpp_runtime_invoke`. |

## Good to Know

- Always size `MarshalScope<N>` to at least the number of C++ string arguments in the call; `MarshalScope<0>` allocates strings without rooting them.
- In everyday mod code, prefer [`BoundMethod`](../core/Bindings.md), [`Method`](../api/Method.md), or [`Sx::String`](../system/String.md) — they use `Marshal.hpp` automatically.
- `DirectReturnTypeT<R>` and `UnwrapDirectReturn<R>` automatically map 1-, 2-, 4-, and 8-byte trivially copyable structs (`Vector2`, `Color32`, `TimeSpan`) to integer return registers on Windows `x64`/`x86` so C++ structs with constructors match IL2CPP's native C return ABI.
- Raw `MarshalDirectArg` passes a `ManagedHandle` by its raw pointer value (so raw `Method::Invoke` needs `T*` for `ref`/`out`), whereas `BoundMethod` and `MirrorMethod` use `DirectCallParamStage` to stage `ManagedHandle&` and `std::string&` automatically and commit changes only on normal return.

## See Also

- [Types](../core/Types.md)
- [GC Handles](../core/GcHandle.md)
- [Bindings](../core/Bindings.md)
- [Back to All Features](../../APIReference.md)
