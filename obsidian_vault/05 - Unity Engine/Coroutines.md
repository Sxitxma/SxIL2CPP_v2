---
title: "Coroutines"
tags:
  - sxil2cpp
  - unity-engine
  - coroutines
  - cpp20
  - opt-in
aliases:
  - Coro
  - CoroHandle
  - CoroStatus
  - StartCoroutine
  - Coroutine.hpp
layer: "05 - Unity Engine"
header: "include/SxIL2CPP/Unity/Coroutine.hpp"
namespace: "Sx::Unity"
toggle: "SX_ENABLE_COROUTINES (Default: 0 — Opt-In)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# C++20 Frame-Paced Unity Coroutines (`Sx::Unity::Coro<T>`)

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Unity/Coroutine.hpp` brings Unity's `IEnumerator` coroutine ergonomics directly to C++20 via **`co_await`**: write sequential multi-frame logic (`NextFrame()`, `WaitFrames(n)`, `WaitSeconds(dt)`, `WaitUntil(pred)`, `WaitWhile(pred)`, nested child `Coro<T>`, `System::AsyncOperation`, `System::Task<T>`) stepped automatically on the Unity main thread by [Sx::Unity::Lifecycle::OnFrame](Lifecycle.md).
>
> Unlike naive C++ coroutines, `Coro<T>` supports **object-lifetime binding** (`co_await BoundTo(enemy)`), which attaches a weak [UnityObjectPtr](UnityObject%20&%20UnityObjectPtr.md) and **automatically cancels and destroys the coroutine frame** if the bound Unity object is destroyed or the scene unloads—and every running coroutine is automatically canceled on `Sx::Shutdown()`.

> [!NOTE]
> **Opt-In Toggle, 4-Platform & Unity 2018–6000+ Compatibility**
> - **Compile-Time Opt-In (`SX_ENABLE_COROUTINES`, Default `0`):** When `SX_ENABLE_COROUTINES == 0` (the default in `config.h` and `CMakeLists.txt`), `Coroutine.hpp` **does NOT include `<coroutine>`**, adds zero compile-time overhead, and exposes minimal `constexpr` no-op stubs for `CoroHandle`, `CancelAllCoroutines()`, `ActiveCoroutineCount()`, and `StartManagedCoroutine()`. When `SX_ENABLE_COROUTINES == 1`, `Coroutine.hpp` automatically falls back to `<experimental/coroutine>` on older Android NDK / Clang `libc++` toolchains and guards `std::exception_ptr` capture/rethrow under `#if SX_HAS_EXCEPTIONS` for `-fno-exceptions` builds. Enable via `-DSX_ENABLE_COROUTINES=1` (CMake `-DSX_ENABLE_COROUTINES=ON`; see [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)).
> - **Zero `<mutex>` / `<functional>` in Public Header:** `Coroutine.hpp` keeps `<mutex>` completely out of the public header (confined to `src/Unity/Coroutine.cpp`) and stores lambda predicates directly inside the coroutine frame (`WaitPredicateLambdaAwaiter`) for **zero heap allocation on `WaitUntil`/`WaitWhile`**.
> - **Non-JB iOS (Titanox 6-Hook Budget):** Stepped entirely by [Sx::Unity::Lifecycle::OnFrame](Lifecycle.md) (0 hardware breakpoint slots!). Works identically across iOS (`arm64`/`arm64e`), Android Non-Root/BlueStacks (ARM64/ARM32/x86/x86_64), Windows, and Linux.
> - **Unity 2018 – Unity 6 (6000+):** Runs natively on top of `Lifecycle::OnFrame` (`deltaTime` driven by `Time.deltaTime` or `NotifyManualFrame`). `StartManagedCoroutine(owner, ienumerator)` probes `MonoBehaviour.StartCoroutine(IEnumerator)` dynamically by rejecting the `string` overload.

---

## Complete API Reference

### `CoroStatus` Enum (Active when `SX_ENABLE_COROUTINES == 1`)

```cpp
enum class CoroStatus : uint8_t {
    Created   = 0,
    Running   = 1,
    Completed = 2,
    Canceled  = 3,
    Faulted   = 4,
};
```

### `CoroHandle` (Available in Both Enabled and Stub Modes)

Move-only RAII cancellation handle returned by `StartCoroutine(Coro<T>&&)` or `Coro<T>::TakeHandle()`. **Destroying an active `CoroHandle` automatically cancels the coroutine** unless `Detach()` was called.

| Method | Description |
| --- | --- |
| `CoroHandle() noexcept = default` | Constructs an empty handle. |
| `~CoroHandle() noexcept` | Cancels the coroutine if still owned (`!Detach()`ed). |
| `CoroHandle(CoroHandle&&)` / `operator=(CoroHandle&&)` | Move-only transfer of cancellation ownership. |
| `void Cancel() noexcept` | Requests cancellation immediately (also cascades to any awaited child `Coro`). Safe to call from inside the coroutine or from another thread. |
| `void Detach() noexcept` | Releases RAII cancellation ownership so the coroutine runs to completion (still auto-cancels on bound `UnityObjectPtr` death or `Sx::Shutdown()`). |
| `bool Valid() const noexcept` | Returns `true` if associated with a coroutine state. |
| `CoroStatus Status() const noexcept` | Returns current atomic status (`CoroStatus::Canceled` if empty; only when enabled). |
| `bool IsRunning() const noexcept` | Returns `Status() == CoroStatus::Running`. |
| `bool IsDone() const noexcept` | Returns `true` if `Completed`, `Canceled`, or `Faulted`. |
| `bool IsCanceled() const noexcept` | Returns `Status() == CoroStatus::Canceled`. |
| `bool IsFaulted() const noexcept` | Returns `Status() == CoroStatus::Faulted`. |
| `explicit operator bool() const noexcept` | Returns `Valid() && !IsDone()`. |

---

### `Coro<T = void>` & `Coro<void>` Specialization

Move-only C++20 coroutine return type (lazy `initial_suspend` = `std::suspend_always`; starts synchronously up to the first suspension point when `Start()` or `StartCoroutine()` is called, matching Unity `MonoBehaviour.StartCoroutine` semantics).

| Member / Method | Description |
| --- | --- |
| `using value_type = T` | Result type (`void` for `Coro<void>`). |
| `struct promise_type : Detail::CoroPromiseBase` | C++20 promise supporting `return_value(U&&)` (for `Coro<T>`) or `return_void()` (for `Coro<void>`), `unhandled_exception()`, and `SuspendUntilPoll(...)` hook used by [System::AsyncOperation](../04%20-%20System%20Types/ModernTypes.md) and [`System::Task<T>`](../04%20-%20System%20Types/ModernTypes.md). |
| `void Start()` | Registers on `Lifecycle::OnFrame` (lazily attaching a single shared scheduler listener) and steps synchronously up to the first `co_await` suspension point. |
| `void Cancel() noexcept` | Cancels and destroys the coroutine frame (if not currently inside `StepOne`). |
| `void Detach() noexcept` | Releases RAII cancellation on `~Coro()`. |
| `CoroHandle TakeHandle() noexcept` | Transfers RAII cancellation ownership into a `CoroHandle` while keeping `Result()` readable on `Coro<T>`. |
| `Valid()`, `Status()`, `IsRunning()`, `IsDone()`, `IsCanceled()`, `IsFaulted()` | Lifecycle inspection methods. |
| `std::exception_ptr Exception() const noexcept` | Returns captured exception if `IsFaulted()`. |
| `bool HasResult() const noexcept` (`T != void`) | `true` iff `Completed` and a value was returned. |
| `bool TryGetResult(T& outValue) const` (`T != void`) | Copies result into `outValue` if `HasResult()`. |
| `T Result() const` (`T != void`) | Returns stored result or `T{}` if not completed. |
| `ChildAwaiter operator co_await() && noexcept` | Enables `T val = co_await ChildCoro();` or `co_await ChildVoidCoro();`. Starts child if still `Created`, suspends parent, resumes parent on the **same frame** the child finishes (up to 16 chained follow-up passes per frame!), and rethrows child exceptions into the parent. |

---

### Frame-Paced Awaitable Factories & Launcher Functions

| Signature | Description |
| --- | --- |
| `WaitFramesAwaiter NextFrame() noexcept` | Suspends until the next `Lifecycle::OnFrame` tick (`WaitFrames(1)`). |
| `WaitFramesAwaiter WaitFrames(uint32_t frameCount) noexcept` | Suspends for `frameCount` frames (`frameCount == 0` does not suspend). |
| `WaitSecondsAwaiter WaitSeconds(float seconds) noexcept` | Suspends until accumulated `deltaTime` reaches `seconds` (`<= 0` or non-finite does not suspend). |
| `WaitPredicateFnAwaiter WaitUntil(bool (*pred)(void*), void* userData = nullptr) noexcept` | Polls `pred(userData)` each frame; resumes when it returns `true` (does not suspend if already `true`). |
| `template <typename Pred> WaitPredicateLambdaAwaiter<...> WaitUntil(Pred&& pred)` | Zero-heap-allocation lambda predicate polled each frame until `true`. |
| `WaitPredicateFnAwaiter WaitWhile(bool (*pred)(void*), void* userData = nullptr) noexcept` | Polls `pred(userData)` each frame; resumes when it returns `false`. |
| `template <typename Pred> WaitPredicateLambdaAwaiter<...> WaitWhile(Pred&& pred)` | Zero-heap-allocation lambda predicate polled each frame while `true`. |
| `BoundToAwaiter BoundTo(UnityObject obj) noexcept` | Binds the coroutine to `obj` via `UnityObjectPtr`. If `obj` is alive, binds and continues **without wasting a frame**; if already dead, cancels the coroutine immediately. On every subsequent frame, if `obj` dies, the coroutine auto-cancels before resuming! |
| `template <typename HandleT> BoundToAwaiter BoundTo(const HandleT& handle) noexcept` | Convenience overload accepting any Unity facade exposing `AsUnityObject()` (`GameObject`, `Transform`, `Component`, `Behaviour`, `Camera`, `Collider`, `Rigidbody`, `Renderer`, `Animator`, `Material`, `Shader`, `Texture2D`, `AssetBundle`). |
| `template <typename T> CoroHandle StartCoroutine(Coro<T>&& coro)` | Starts `coro` and returns its RAII `CoroHandle`. |
| `void CancelAllCoroutines() noexcept` | Cancels all active scheduled coroutines immediately. |
| `size_t ActiveCoroutineCount() noexcept` | Returns count of active scheduled coroutines. |
| `Sx::Object StartManagedCoroutine(Behaviour owner, Sx::Object ienumerator) noexcept` | Thin managed interop helper invoking `MonoBehaviour.StartCoroutine(IEnumerator)` and returning the managed `UnityEngine.Coroutine` object. |

---

## Real-World C++20 Examples

### 1. Object-Bound Multi-Stage Boss Encounter Sequence

```cpp
// Requires -DSX_ENABLE_COROUTINES=1
#include "./SxIL2CPP_v2/unity.h"

Sx::Unity::Coro<int> WaitForBossPhaseTwo(Sx::Unity::GameObject boss) {
    // Auto-cancels immediately if boss dies or scene unloads!
    co_await Sx::Unity::BoundTo(boss);

    // Wait 1.5s of game time
    co_await Sx::Unity::WaitSeconds(1.5f);

    // Poll until boss GameObject becomes active in hierarchy
    co_await Sx::Unity::WaitUntil([boss]() {
        return boss.IsAlive() && boss.ActiveInHierarchy();
    });

    co_await Sx::Unity::WaitFrames(3);
    co_return 2;
}

Sx::Unity::Coro<void> RunRaidHelper(Sx::Unity::GameObject boss) {
    co_await Sx::Unity::BoundTo(boss);

    // Nested child coroutine with return value & exception propagation
    const int phase = co_await WaitForBossPhaseTwo(boss);
    SX_LOG_INFO("Raid", "Boss entered phase %d!", phase);

    // Also supports co_await on Sx::System::AsyncOperation / Sx::System::Task<T>!
    co_await Sx::Unity::NextFrame();
}

static Sx::Unity::CoroHandle g_raidCoro;

void BeginRaidHelper(Sx::Unity::GameObject boss) {
    Sx::Unity::Lifecycle::Start(); // Must be running to pump OnFrame
    g_raidCoro = Sx::Unity::StartCoroutine(RunRaidHelper(boss));
}
```

### 2. Fire-and-Forget Detached Coroutine Safely Bound to a Scene Object

```cpp
void FlashMaterialBriefly(Sx::Unity::Renderer rend) {
    auto task = [](Sx::Unity::Renderer r) -> Sx::Unity::Coro<void> {
        co_await Sx::Unity::BoundTo(r);
        auto mat = r.Material();
        if (!mat) co_return;

        mat.SetColorAny(Sx::Unity::Color::Red());
        co_await Sx::Unity::WaitSeconds(0.5f);
        if (mat.IsAlive()) {
            mat.SetColorAny(Sx::Unity::Color::White());
        }
    }(rend);

    auto handle = Sx::Unity::StartCoroutine(std::move(task));
    handle.Detach(); // Runs to completion, still auto-cancels if `r` is destroyed or on Shutdown()
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **`Lifecycle::Start()` Must Be Active to Step Coroutines**
> `StartCoroutine()` runs the coroutine synchronously up to its **first** suspension point, then subscribes to `Sx::Unity::Lifecycle::OnFrame`. If `Lifecycle::Start()` has not been called (and no one pumps `NotifyManualFrame()`), the coroutine will stay suspended indefinitely.

> [!CAUTION]
> **Avoid Capturing Dangling References in `Coro<T>` Parameters or Lambdas**
> Just like all C++20 coroutines, never pass `const T&` or `std::string_view` parameters referencing temporary stack variables into a `Coro<T>` function, and never capture local stack variables by reference in a coroutine lambda! Pass Unity handles (`GameObject`, `Transform`) by value (they are 8-byte trivially copyable handles) and pair them with `co_await BoundTo(handle)` (or store `UnityObjectPtr<T>` if checking across frames manually).

> [!TIP]
> **Keep `SX_ENABLE_COROUTINES=0` If You Only Need Simple Frame Callbacks**
> Leaving `SX_ENABLE_COROUTINES` at its default `0` avoids parsing `<coroutine>` in every translation unit and keeps binary size minimal. Turn it on only in projects that actively use `co_await`.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Unity Engine MOC](_Unity%20Engine%20MOC.md)
- **Scheduler Foundation:** [Lifecycle](Lifecycle.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Compile-Time & Opt-In Policy](../01%20-%20Concepts/Compile-Time%20&%20Opt-In%20Policy.md)
- **Lifetime Binding:** [UnityObject & UnityObjectPtr](UnityObject%20&%20UnityObjectPtr.md) · [Engine Facades](Engine%20Facades.md)
- **Interop Awaitables:** [ModernTypes](../04%20-%20System%20Types/ModernTypes.md) (`System::AsyncOperation`, `System::Task<T>`)
