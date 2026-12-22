---
title: String & SmallCStr
tags:
  - system
  - string
  - utf8
  - utf16
  - gc
aliases:
  - String
  - SmallCStr
  - Sx::String
  - Sx::System::String
  - Sx::System::SmallCStr
layer: system
header: include/SxIL2CPP/System/String.hpp
namespace: Sx::System
platforms: [windows, linux, android, ios]
---

# `String` & `SmallCStr<N>`

> [!NOTE]
> **Plain-English Overview**
> `Sx::System::String` (aliased as `Sx::String` in `include.h`) is a pointer-sized, trivially copyable `ManagedHandle` wrapping `Il2CppString*` (`System.String`). It supports **C#-style implicit creation** (`Sx::String s = "Hello, World!";`), **zero-allocation UTF-16 ↔ UTF-8 equality comparisons**, **zero-allocation stack UTF-8 extraction** via `SmallCStr<N>` (`ToSmallUtf8()`), RAII GC pinning (`NewPinned`), and a thread-safe bounded intern cache (`Intern`).
>
> `Sx::System::SmallCStr<N>` (default `N = 128`) is a trivially copyable stack-buffered null-terminated UTF-8 string designed specifically for hot loops (ESP nametags, hook filters, logging) where heap-allocating `std::string` every frame would hurt performance.

---

> [!NOTE]
> **Memory, GC & ABI Guarantees**
> - **`String` ABI**: `static_assert` verified: `sizeof(String) == sizeof(void*)`, `std::is_trivially_copyable_v<String>`, satisfies `Sx::ManagedHandle`.
> - **`SmallCStr<N>` ABI**: `static_assert(std::is_trivially_copyable_v<SmallCStr<128>>)` and `N >= 1` for guaranteed NUL termination.
> - **Zero hardcoded offsets**: `Length()` and `Chars()` call `il2cpp_string_length` / `il2cpp_string_chars` when exported, and transparently fall back to dynamically probed `Layout().stringLengthOffset` and `Layout().stringCharsOffset` (see [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md)).
> - **Full Unicode / Surrogate-Pair correctness**: `ToUtf8()`, `ToUtf8(span)`, `ToSmallUtf8<N>()`, and `Equals()` decode UTF-16 surrogate pairs (`0xD800..0xDBFF` + `0xDC00..0xDFFF`) into 4-byte UTF-8 sequences and never split a multi-byte UTF-8 sequence across a buffer boundary on truncation.
> - **GC Lifetime Tiers**:
>   - `String("lit")` / `String::NewTemp(...)` / `String::NewTempUtf16(...)` → **unpinned, GC-collectible**. Safe within the current frame or when stored immediately into a managed field/collection.
>   - `String::NewPinned(...)` → returns **`Sx::GcRoot<Il2CppString>`** (move-only RAII strong GC root).
>   - `String::Intern(...)` → returns a `String` backed by a **bounded thread-safe FIFO cache** (`kMaxInternEntries = 4096`) storing `Sx::GcRoot<Il2CppString>`, with C++20 transparent `std::string_view` lookup (zero temporary `std::string` allocation on cache hit!) and automatic cleanup via `RegisterShutdownHook` on `Sx::Shutdown()`.

---

## Complete Class, Constructor, Operator & Method Reference

### `Sx::System::SmallCStr<size_t N = 128>`

| Member | Signature | Description |
|---|---|---|
| Default ctor | `constexpr SmallCStr() noexcept = default` | Zero-initialized empty NUL-terminated buffer |
| `c_str()` / `Data()` | `[[nodiscard]] constexpr const char* c_str() const noexcept` / `Data()` | Pointer to NUL-terminated UTF-8 buffer |
| `View()` | `[[nodiscard]] constexpr std::string_view View() const noexcept` | `std::string_view(buf_, size_)` |
| `Size()` / `Length()` | `[[nodiscard]] constexpr size_t Size() const noexcept` / `Length()` | UTF-8 byte count excluding NUL |
| `Empty()` | `[[nodiscard]] constexpr bool Empty() const noexcept` | `size_ == 0u` |
| `Truncated()` | `[[nodiscard]] constexpr bool Truncated() const noexcept` | `true` if the source string exceeded `N - 1` UTF-8 bytes |
| `Capacity()` | `[[nodiscard]] static constexpr size_t Capacity() noexcept` | Maximum UTF-8 bytes excluding NUL (`N - 1u`) |
| Conversion | `[[nodiscard]] constexpr operator std::string_view() const noexcept` | Implicitly converts to `std::string_view` |
| Equality | `operator==(std::string_view)`, `operator==(const char*)`, `operator==(const SmallCStr&)` | Null-safe comparison (`nullptr` returns `false`; C++20 synthesizes `!=`) |

---

### `Sx::System::String` (aliased as `Sx::String`)

#### Constructors

| Constructor | Signature | Behavior |
|---|---|---|
| Default / Null | `constexpr String() noexcept = default`<br>`constexpr String(std::nullptr_t) noexcept` | Null handle (`raw_ == nullptr`) |
| Raw VM pointer | `constexpr explicit String(Il2CppString* raw) noexcept` | Non-owning wrap of raw `Il2CppString*` |
| From `Sx::Object` | `explicit String(Sx::Object obj) noexcept` | Reinterprets `obj.Raw()` as `Il2CppString*` |
| C#-style C-string | `String(const char* utf8) noexcept` | Implicit! Calls `NewTemp(utf8)` (or `nullptr` if `utf8 == nullptr`) |
| C#-style `string_view` | `String(std::string_view utf8) noexcept` | Implicit! Calls `NewTemp(utf8)` |
| C#-style `std::string` | `String(const std::string& utf8) noexcept` | Implicit! Calls `NewTemp(utf8)` |

#### Handle Access & Extraction

| Method | Signature | Description |
|---|---|---|
| `Raw()` | `[[nodiscard]] constexpr Il2CppString* Raw() const noexcept` | Extracts underlying `Il2CppString*` |
| `AsObject()` | `[[nodiscard]] Sx::Object AsObject() const noexcept` | Upcasts to `Sx::Object` (`Il2CppObject*`) |
| `Valid()` | `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `raw_ != nullptr` |
| `operator bool()` | `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Same as `Valid()` |

#### Inspection & UTF-8 Extraction (All Null-Safe)

| Method | Signature | Allocation | Description |
|---|---|---|---|
| `Length()` | `[[nodiscard]] int32_t Length() const noexcept` | None | UTF-16 code unit count (`0` if null) |
| `Empty()` | `[[nodiscard]] bool Empty() const noexcept` | None | `Length() == 0` |
| `Chars()` | `[[nodiscard]] const Il2CppChar* Chars() const noexcept` | None | Raw UTF-16 buffer (`nullptr` if null) |
| `ViewUtf16()` | `[[nodiscard]] std::u16string_view ViewUtf16() const noexcept` | None | Zero-copy UTF-16 view (`{}` if null/empty) |
| `ToUtf8()` | `[[nodiscard]] std::string ToUtf8() const` | Heap (`std::string`) | Full UTF-16 → UTF-8 conversion |
| `ToUtf8(span)` | `[[nodiscard]] size_t ToUtf8(std::span<char> outBuf) const noexcept` | **Zero heap alloc** | Writes UTF-8 into caller buffer with NUL terminator & code-point-safe truncation; returns bytes written (excluding NUL) |
| `ToSmallUtf8()` | `[[nodiscard]] SmallCStr<128> ToSmallUtf8() const noexcept` | **Zero heap alloc** | Stack-buffered 128-byte UTF-8 extraction with `.Truncated()` flag |
| `ToSmallUtf8<N>()` | `template <size_t N> [[nodiscard]] SmallCStr<N> ToSmallUtf8() const noexcept` | **Zero heap alloc** | Custom stack buffer size `N` (e.g., `s.ToSmallUtf8<256>()`) |

#### Zero-Allocation Equality Operators

Explicit overloads prevent the implicit `String(const char*)` / `String(std::string_view)` constructors from firing during `==` or `!=` comparisons (C++20 synthesizes `!=` and reversed comparisons like `"Player" == str` automatically!):

| Method / Operator | Signature | Behavior |
|---|---|---|
| `operator==(const String&)` | `[[nodiscard]] bool operator==(const String& other) const noexcept` | Fast pointer equality, then `Length()` + `memcmp` on UTF-16 `Chars()` |
| `Equals(std::string_view)` | `[[nodiscard]] bool Equals(std::string_view utf8) const noexcept` | Inline UTF-16 ↔ UTF-8 streaming decode & compare (**0 allocations!**); `false` if `raw_ == nullptr` |
| `operator==(std::string_view)` | `[[nodiscard]] bool operator==(std::string_view utf8) const noexcept` | Delegates to `Equals(utf8)` |
| `operator==(const std::string&)` | `[[nodiscard]] bool operator==(const std::string& utf8) const noexcept` | Delegates to `Equals(utf8)` |
| `operator==(const char*)` | `[[nodiscard]] bool operator==(const char* utf8) const noexcept` | `utf8 ? Equals(utf8) : (raw_ == nullptr)` |
| `operator==(std::nullptr_t)` | `[[nodiscard]] bool operator==(std::nullptr_t) const noexcept` | Returns `raw_ == nullptr` |

#### Static Allocation & Lifetime Factories

| Factory | Signature | Lifetime / Thread Safety |
|---|---|---|
| `NewTemp` | `[[nodiscard]] static String NewTemp(std::string_view utf8) noexcept` | Unpinned, GC-collectible (`il2cpp_string_new_len`) |
| `NewTempUtf16` | `[[nodiscard]] static String NewTempUtf16(std::u16string_view utf16) noexcept` | Unpinned, GC-collectible (`il2cpp_string_new_utf16`) |
| `NewPinned` | `[[nodiscard]] static Sx::GcRoot<Il2CppString> NewPinned(std::string_view utf8) noexcept` | Move-only RAII strong `GcRoot<Il2CppString>` |
| `Intern` | `[[nodiscard]] static String Intern(std::string_view utf8)` | Thread-safe (`std::shared_mutex`) bounded (4096 FIFO) `GcRoot`-backed cache, cleared automatically on `Sx::Shutdown()` |

---

## Real-World C++20 Game RE/Modding Examples

### Example 1: Zero-Allocation ESP Nametag Extraction & Hook Filtering

```cpp
#include "./SxIL2CPP_v2/include.h"

void OnChatMessageHook(Il2CppObject* self, Il2CppString* rawSender, Il2CppString* rawMsg, const MethodInfo* mi) {
    Sx::String sender(rawSender);
    Sx::String msg(rawMsg);

    // Zero-allocation comparison (never allocates a managed String!)
    if (sender == "System" || msg == "/ping") {
        auto smallMsg = msg.ToSmallUtf8<256>(); // Stack-only, zero heap alloc
        SX_LOG_INFO("Chat", "[%s] %s%s",
                    sender.ToSmallUtf8().c_str(),
                    smallMsg.c_str(),
                    smallMsg.Truncated() ? "..." : "");
    }
}
```

### Example 2: C#-Style Construction, Pinning & `Delegate` / `ManagedCallback` Interop

```cpp
// 1. Ephemeral C#-style literal (fine inside single-frame calls)
Sx::String title = "Hello, World!";
setTitleMethod.Invoke<void>(hudObj, title); // Marshals .Raw() directly!

// 2. Persistent GC-rooted string stored in a class/global
Sx::GcRoot<Il2CppString> g_CustomBanner = Sx::String::NewPinned("SxIL2CPP v2 Active");
setTitleMethod.Invoke<void>(hudObj, g_CustomBanner); // Core/Marshal unwraps GcRoot automatically!

// 3. Repeated tag lookups (zero-alloc transparent hit after first call)
Sx::String camTag = Sx::String::Intern("MainCamera");
Il2CppObject* cam = findWithTag.Invoke<Il2CppObject*>(nullptr, camTag.Raw());

// 4. Using Sx::String directly as parameter & return type of ManagedCallback (Action / Func)!
auto formatter = Sx::ManagedCallback::CreateFunc<Sx::String, Sx::String, int32_t>(
    [](Sx::String playerName, int32_t score) -> Sx::String {
        auto nameBuf = playerName.ToSmallUtf8();
        return Sx::String::NewTemp(std::string(nameBuf.View()) + ": " + std::to_string(score));
    });
```

---

> [!WARNING]
> **Pitfalls & Gotchas**
> - **`String::Intern` eviction**: The intern cache holds up to `4096` entries with FIFO eviction. Never use `Intern()` for unbounded dynamic strings (like timestamps or chat messages) — it is designed for finite static keys/tags (`"MainCamera"`, `"Player"`, shader property names). For long-lived single strings you own explicitly, use `String::NewPinned(...)`.
> - **Don't cache `ViewUtf16()` or `Chars()` across GC safepoints**: `Chars()` points directly into the managed `Il2CppString` heap object. Copy it via `ToSmallUtf8()` or `ToUtf8()` before leaving the hook or triggering managed allocations if the string isn't rooted.
> - **Comparing against `nullptr`**: `String{} == nullptr` is `true`, and `String{} == static_cast<const char*>(nullptr)` is `true`, whereas `String{} == std::string_view("")` is `false` (null string is distinct from empty `""`).

> [!TIP]
> **Performance Tip**
> Prefer `if (str == "Enemy")` over `if (str.ToUtf8() == "Enemy")`! `String::operator==` streams UTF-16 code units against UTF-8 inline with an early length rejection (`blen < ulen`), performing **zero heap allocations** and touching zero GC APIs.

---

## Cross-References (XRefs)

- **System MOC**: [_System Types MOC](_System%20Types%20MOC.md)
- **Related System Types**: [ManagedArg](ManagedArg.md), [TypeMap](TypeMap.md), [Array & ByteArray](Array%20&%20ByteArray.md), [Dictionary](Dictionary.md), [Action Func & ManagedCallback](Action%20Func%20&%20ManagedCallback.md), [Delegate & MulticastDelegate](Delegate%20&%20MulticastDelegate.md)
- **Core & GC**: [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md), [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md), [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md), [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md), [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md), [Exports](../02%20-%20Platform%20&%20Core/Exports.md)
- **Concepts**: [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md), [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md)
- **Recipes**: [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md), [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
