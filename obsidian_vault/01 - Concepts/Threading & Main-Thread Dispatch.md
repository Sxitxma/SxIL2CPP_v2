---
title: Threading & Main-Thread Dispatch
tags:
  - concept
  - threading
  - main-thread
  - concurrency
  - snapshots
aliases:
  - Threading Model
  - Main-Thread Dispatch
  - Render Thread Handoff
layer: Concepts
header: include/SxIL2CPP/Core/UnityDispatcher.hpp
namespace: Sx::Dispatcher
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# Threading & Main-Thread Dispatch

Unity IL2CPP games run across **at least three distinct thread classes** at all times, and calling the wrong API on the wrong thread is the #1 cause of random crashes, deadlocks, and Unity `UnityException: get_transform can only be called from the main thread` errors.

`SxIL2CPP_v2` provides a clean, deadlock-safe, wait-free concurrency architecture spanning every thread class.

---

## 1. The Three Thread Classes in a Unity Mod

| Thread Class | Examples | Safe Operations | Forbidden Operations |
|---|---|---|---|
| **1. Unattached Native Thread** | `DllMain` worker, `pthread_create`, `DevBridge` HTTP thread, `InitAsync` thread | `Sx::Platform::*`, `Sx::Log`, `Sx::Dispatcher::Post` / `RunSync`, `TripleSnapshot::Read()` | **Any** IL2CPP API (`il2cpp_*`, `Sx::String`, `Class`, `Field`, `Method`) before attaching with [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md)! |
| **2. Attached Background Thread** | Worker thread holding `Sx::ThreadGuard` | Metadata inspection (`Domain`, `Class`, `Query v2`), managed object reads/writes (synchronized), `Sx::Dispatcher::Post`/`RunSync` | Unity native-engine APIs (`Camera::Main`, `Transform::Position`, `GameObject::Find`, `Physics::Raycast`, `Instantiate`) |
| **3. Unity Main Thread** | `Unity::Lifecycle::OnFrame`, `Dispatcher::Tick()`, hooked `MonoBehaviour::Update` | **Everything** — full IL2CPP + all Unity engine APIs (`Transform`, `Camera`, `Physics`, `Rendering`, `Coro<T>`) | Blocking I/O, long sleeps, or calling `RunSync` waiting on another thread that waits on main thread |
| **4. Render / Present Thread** | DX11/DX12 `Present`, Vulkan `vkQueuePresentKHR`, GLES `eglSwapBuffers`, Metal `presentDrawable` | **`TripleSnapshot<T>::Read()`** + `CameraProjection::WorldToScreen(...)` + ImGui drawing | **NEVER** call IL2CPP or Unity APIs here! (Causes deadlocks during GC Stop-The-World and crashes on Unity single-threaded APIs.) |

---

## 2. End-to-End Concurrency Dataflow

```mermaid
flowchart LR
    BG["Background / DevBridge / Input Thread\n(Optional ThreadGuard)"] -->|"Post() / RunSync() / RunSyncResult()"| Queue["Sx::Dispatcher Queue"]
    Life["Unity::Lifecycle (ExecuteTasks VTable)\n0 HW Slots"] -->|"Auto-drains Tick(budget)"| Main["Unity Main Thread\n(Engine / Transform / Camera / Physics)"]
    Queue --> Main
    Main -->|"WriteSlot() + Publish()\nO(1) wait-free"| Snap["TripleSnapshot<FrameOverlay>\n(3 slots, 0 locks, 0 allocs)"]
    Snap -->|"Read()\nO(1) wait-free"| Render["DX11/DX12/Vulkan/GLES/Metal\nRender / ImGui Thread"]
```

---

## 3. Attaching Background Threads with `Sx::ThreadGuard`

Before a native worker thread touches *any* IL2CPP metadata or managed object, instantiate **`Sx::ThreadGuard`** ([ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md)) on its stack:

```cpp
void BackgroundScanThread() {
    Sx::ThreadGuard guard; // Calls il2cpp_thread_attach ONLY if not already attached
    if (!guard) return;

    // Safe: IL2CPP metadata queries & MetadataIndex build on background thread
    Sx::MetadataIndex::EnsureBuilt();
    auto players = Sx::ClassQuery{}.Inherits("UnityEngine.MonoBehaviour").FindAll(
        Sx::Domain::Current().FindImage("Assembly-CSharp.dll"));

    // Hand off UnityEngine calls to the Unity main thread safely:
    auto mainCamFov = Sx::Dispatcher::RunSyncResult([]() -> float {
        if (auto cam = Sx::Unity::Camera::Main()) {
            return cam.FieldOfView();
        }
        return 0.0f;
    });

    // ~ThreadGuard() detaches ONLY if this guard performed the attach!
}
```

> [!WARNING]
> **Never Detach a Thread You Didn't Attach**
> Detaching Unity's own main thread or a Unity Job Worker crashes the runtime immediately. `Sx::ThreadGuard` tracks `attached_` and calls `il2cpp_thread_detach` **only** when `il2cpp_thread_current()` was `nullptr` on entry — and verifies `Sx::IsInitialized()` before detaching.

---

## 4. Main-Thread Dispatch (`Sx::Dispatcher` + `Unity::Lifecycle`)

- **Automatic Pumping:** Calling `Sx::Unity::Lifecycle::Start()` ([Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md)) installs a zero-HW-slot `VTableHook` on `UnitySynchronizationContext.ExecuteTasks()`, which automatically calls `Sx::Dispatcher::Tick(dispatchBudgetPerFrame)` every frame on the Unity main thread and records the main thread ID (`AttachMainThread()`).
- **Fire-and-Forget (`Post`):** Enqueues a task to execute on the next Unity frame without blocking the caller.
- **Deadlock-Safe Synchronous (`RunSync`):** If the caller is *already* on the Unity main thread (`IsMainThread() == true`), `RunSync` executes inline immediately — eliminating self-deadlock.
- **Timeout-UAF-Proof Return Values (`RunSyncResult<Fn>`):** Allocates both the `ResultBox<Ret>` and the callable inside `std::shared_ptr`s so even if the caller times out while the main thread is mid-execution (`TaskState::Running`), writing the return value can **never** corrupt the caller's unwound stack! See [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md).

---

## 5. Wait-Free Render Thread Snapshots (`TripleSnapshot<T>`)

On PC and mobile, ImGui / overlay rendering executes on the **graphics/present thread**, completely decoupled from Unity's `Update()` loop. Calling IL2CPP from `Present` causes:
- Random freezes when BDWGC triggers `il2cpp_stop_gc_world()`.
- Unity engine thread assertions when reading `Camera` or `Transform`.
- Frame pacing drops from mutex contention.

Instead, bridge Main Thread → Render Thread with **`Sx::Unity::TripleSnapshot<T>`** ([TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md)) + **`Sx::Unity::CameraProjection`** ([Screen & CameraProjection](../05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md)):
- **3 fixed slots** (`writeIdx_`, `readyIdx` inside `std::atomic<uint8_t> state_`, `readIdx_`).
- **0 mutexes, 0 CAS spin loops, 0 heap allocations** on `Publish()` or `Read()`.
- Render thread calls `snap.camera.WorldToScreen(pos, screen)` using pure C++ float math — **0 IL2CPP calls at 1000+ FPS**.

---

## 6. Catching Thread Bugs Instantly (`SX_DEBUG_CHECKS`)

In Debug builds (`SX_DEBUG_CHECKS == 1`, [DebugChecks](../02%20-%20Platform%20&%20Core/DebugChecks.md)):
- `SX_CHECK_THREAD_ATTACHED()` logs a one-shot error with `file:line` if IL2CPP is called from an unattached thread.
- `SX_CHECK_MAIN_THREAD()` logs a one-shot warning if a Unity main-thread API is called off the registered main thread.
- Both compile out to `((void)0)` in Release builds.

---

## 7. Safe Non-Blocking Startup (`InitAsync` & `ModuleWatcher`)

Never block `DllMain`, `JNI_OnLoad`, or an iOS `__attribute__((constructor))` waiting for `GameAssembly.dll` / `libil2cpp.so` / `UnityFramework` — doing so deadlocks the OS loader lock!
- Use **`Sx::InitAsync(options, callback, userData)`** ([Initializer](../02%20-%20Platform%20&%20Core/Initializer.md)), which uses [ModuleWatcher](../02%20-%20Platform%20&%20Core/ModuleWatcher.md) (`LdrRegisterDllNotification` / dyld add-image / adaptive backoff) and always runs initialization and your callback **strictly outside OS loader locks**.

---

## Cross-References (XRefs)

- **Core Threading Primitives:** [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md) · [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) · [DebugChecks](../02%20-%20Platform%20&%20Core/DebugChecks.md) · [ModuleWatcher](../02%20-%20Platform%20&%20Core/ModuleWatcher.md) · [Initializer](../02%20-%20Platform%20&%20Core/Initializer.md)
- **Engine Loop & Snapshots:** [Lifecycle](../05%20-%20Unity%20Engine/Lifecycle.md) · [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md) · [Screen & CameraProjection](../05%20-%20Unity%20Engine/Screen%20&%20CameraProjection.md) · [Coroutines](../05%20-%20Unity%20Engine/Coroutines.md)
- **Hooking Concurrency:** [Quiescence](../06%20-%20Hooking%20&%20Memory/Quiescence.md) · [HookHub](../06%20-%20Hooking%20&%20Memory/HookHub.md)
- **Recipe:** [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)
