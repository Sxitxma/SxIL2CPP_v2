# Runtime Debug & ABI Checks (`DebugChecks`)

`DebugChecks.hpp` catches common IL2CPP bugs early: unattached threads, wrong-thread Unity calls, null handle dereferences, and C++/C# calling-convention (ABI) mismatches. Use `SX_CHECK_*` macros during development and `VerifyDirectCallAbi<Sig>` before binding or hooking direct native calls.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/DebugChecks.hpp` (`SX_CHECK_*` controlled by `SX_DEBUG_CHECKS`)

## Quick Examples

### 1. Verify a direct-call signature against real IL2CPP metadata

```cpp
#include "./SxIL2CPP_v2/api.h"

bool CheckTakeDamageAbi(Sx::Method takeDamage) {
    // CallMode::Instance checks managed params only (matching BoundMethod::CallDirect)
    Sx::Result<void> res = Sx::Debug::VerifyDirectCallAbi<void(float, bool)>(
        takeDamage, Sx::Debug::CallMode::Instance);

    if (!res) {
        SX_LOG_ERROR("ABI", "Signature mismatch: %s", res.Err().What());
        return false;
    }
    return true;
}
```

### 2. Verify a raw native hook signature including `this` (`CallMode::Direct`)

```cpp
#include "./SxIL2CPP_v2/system.h"

void CheckHookSignature(Sx::Method setPos) {
    // Default CallMode::Direct expects leading `this` for instance methods
    auto res = Sx::Debug::VerifyDirectCallAbi<void(Il2CppObject*, Sx::System::Vector3)>(setPos);
    if (!res) {
        SX_LOG_ERROR("ABI", "Hook ABI error: %s", res.Err().What());
    }
}
```

### 3. Guard helper functions with one-shot `SX_CHECK_*` macros

```cpp
#include "./SxIL2CPP_v2/api.h"

void MovePlayerOnMainThread(Sx::Object player) {
    SX_CHECK_THREAD_ATTACHED();
    SX_CHECK_MAIN_THREAD();
    SX_CHECK_NON_NULL(player, "player");
    if (!player) return;
    // Safe to touch Unity APIs now
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Debug::VerifyDirectCallAbi<Ret(Args...)>(method, mode)` | Validates return type, param count, staticness, value-struct sizes, and `ByRef` rules against `Method` metadata. Returns `Result<void, Error>`. |
| `Sx::Debug::CallMode` | `Direct` (leading `this` on instance methods), `Instance` (managed params only, asserts instance), or `Static` (managed params only, asserts static). |
| `SX_CHECK_THREAD_ATTACHED()` | Logs once if the calling thread is not attached to IL2CPP (`Sx::IsThreadAttached()`). |
| `SX_CHECK_MAIN_THREAD()` | Logs once if a Unity main thread is registered and the caller is on another thread. |
| `SX_CHECK_NON_NULL(ptr, what)` | Logs once if a raw pointer or `Sx::ManagedHandle` is null. |

## Good to Know

- `SX_CHECK_*` macros default to enabled in Debug (`!NDEBUG`) and compile out to `((void)0)` in Release (`SX_DEBUG_CHECKS == 0`); each call site logs at most once to avoid log spam.
- `VerifyDirectCallAbi` is **always** available in both Debug and Release builds — run it once at bind/hook setup time (cold path), not inside a per-frame loop.
- For C# `ref`/`out`/`in` (`ByRef`) parameters, pass `T*` or `T&` (`CallMode::Instance` and `CallMode::Static` also accept staged `ManagedHandle&` and `std::string&` for `BoundMethod` / `MirrorMethod`), while `VerifyDirectCallAbi` rejects binding a C++ reference to a non-`ByRef` managed parameter and catches Linux/Android `x86_64` 16-byte float `Nullable<T>` (`Nullable<double>`, `Nullable<Vector2>`) SSE register mismatches.

## See Also

- [Result & Error](../core/Result.md)
- [Thread Guard](../core/ThreadGuard.md)
- [Unity Dispatcher](../core/UnityDispatcher.md)
- [Back to All Features](../../APIReference.md)
