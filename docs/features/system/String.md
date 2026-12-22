# Sx::String & SmallCStr

`Sx::String` is a pointer-sized handle around IL2CPP's `Il2CppString*` with safe UTF-16/UTF-8 conversion and zero-allocation comparisons. `Sx::System::SmallCStr<N>` is a stack-buffered UTF-8 string mainly used in hooks and frame loops where you want to avoid heap allocations.

**Include:** `#include "./SxIL2CPP_v2/include.h"` (or `#include "./SxIL2CPP_v2/system.h"`) · **Header:** `include/SxIL2CPP/System/String.hpp`

## Quick Examples

### 1. Create strings C#-style and read their text

```cpp
Sx::String greeting = "Hello";             // Allocates a GC-collectible System.String
std::string heapUtf8 = greeting.ToUtf8();  // Full std::string copy

// Zero-allocation stack UTF-8 conversion (128 bytes by default, NUL-terminated)
auto small = greeting.ToSmallUtf8();       // Sx::System::SmallCStr<128>
auto big   = greeting.ToSmallUtf8<256>();
SX_LOG_INFO("Str", "%s (truncated=%d)", small.c_str(), small.Truncated());
```

### 2. Compare and check strings without heap allocations

```cpp
void CheckName(Sx::String name) {
    if (!name.Valid() || name.Empty()) return;

    int32_t utf16Len = name.Length();
    if (name == "MainCamera" || name.Equals("PlayerRig")) { // Inline UTF-16 compare (0 allocs)
        SX_LOG_DEBUG("Cam", "Matched exact name, len=%d", utf16Len);
    }

    // Substring check with zero heap allocations using SmallCStr::View()
    auto utf8 = name.ToSmallUtf8<128>();
    if (utf8.View().find("Enemy") != std::string_view::npos) {
        SX_LOG_DEBUG("Unit", "Found enemy: %s", utf8.c_str());
    }
}
```

### 3. Pass to C# methods and get raw pointers

```cpp
Sx::String msg = "Ready";
Il2CppString* rawStr = msg.Raw();          // Raw pointer for hooks or il2cpp_* C-API
Sx::Object    asObj  = msg.AsObject();     // View as Sx::Object (Il2CppObject*)

// Method::Invoke auto-unwraps Sx::String and even plain C++ string literals
setTitleMethod.Invoke<void>(uiObj, msg);
setTitleMethod.Invoke<void>(uiObj, "Direct literal");

// Wrap into ManagedArg<Sx::Object> when a C# method takes System.Object
Sx::Object boxed = Sx::ManagedArg<Sx::Object>("Hello").Get();
logObjectMethod.Invoke<void>(nullptr, boxed);
```

### 4. Keep strings alive across frames (`NewPinned`, `GcRoot`, `Intern`)

```cpp
// Option A: RAII GcRoot keeping a newly created string alive
Sx::GcRoot<Il2CppString> pinned = Sx::String::NewPinned("PersistentTitle");
setTitleMethod.Invoke<void>(uiObj, pinned);          // GcRoot auto-unwraps in Invoke!
Sx::String back(pinned.Get());                       // Re-wrap raw Il2CppString*

// Option B: Bounded thread-safe cache (auto-cleared on Sx::Shutdown())
Sx::String tag = Sx::String::Intern("Player");       // Ideal for repeated fixed labels
```

## Key APIs

| API | What it does |
|---|---|
| `String("utf8")` / `NewTemp(sv)` / `NewTempUtf16(u16)` | Allocates a normal GC-collectible `Il2CppString*`. |
| `NewPinned(sv)` | Allocates a string and returns an RAII `Sx::GcRoot<Il2CppString>`. |
| `Intern(sv)` | Returns a cached, rooted `Sx::String` (thread-safe, bounded, cleared on `Sx::Shutdown()`). |
| `Raw()` / `Valid()` / `AsObject()` | Extracts `Il2CppString*`, checks non-null, or views as `Sx::Object`. |
| `Length()` / `Empty()` / `Chars()` / `ViewUtf16()` | Null-safe UTF-16 length, empty check, raw `Il2CppChar*`, and `std::u16string_view`. |
| `ToUtf8()` / `ToUtf8(span<char>)` | Converts UTF-16 to `std::string` or into a caller-provided stack buffer. |
| `ToSmallUtf8()` / `ToSmallUtf8<N>()` | Returns a stack-buffered `SmallCStr<N>` (`c_str()`, `View()`, `Size()`, `Truncated()`). |
| `Equals(sv)` / `operator==` | Null-safe, zero-allocation equality against `String`, `string_view`, `std::string`, `const char*`, or `nullptr`. |

## Good to Know

- `Sx::String` is non-owning (`sizeof == void*`); never store a raw `Sx::String` globally across frames without `NewPinned()`, `Sx::GcRoot<Il2CppString>`, or `Intern()`.
- `String::Intern()` is meant for fixed labels like tags or keys — do not intern unbounded dynamic strings.
- `Length()` returns the number of UTF-16 code units, matching C#'s `string.Length`.

## See Also

- [`ManagedArg<T>`](ManagedArg.md)
- [`Sx::GcRoot`](../core/GcHandle.md)
- [`Sx::Method`](../api/Method.md)
- [`Marshal`](../core/Marshal.md)
- [Back to All Features](../../APIReference.md)
