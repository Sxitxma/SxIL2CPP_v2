---
title: "UnityObject & UnityObjectPtr"
tags:
  - sxil2cpp
  - unity-engine
  - gc-safety
  - handles
aliases:
  - UnityObject
  - UnityObjectPtr
  - LockedUnityObject
  - UnityObject.hpp
layer: "05 - Unity Engine"
header: "include/SxIL2CPP/Unity/UnityObject.hpp"
namespace: "Sx::Unity"
toggle: "Always On (SxIL2CPP_Core)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# `UnityObject` & `UnityObjectPtr<T>`

> [!NOTE]
> **Plain-English Overview**
> Every Unity engine object (`GameObject`, `Transform`, `Component`, `Camera`, `Shader`, `Material`, `Texture2D`, `AssetBundle`) inherits from `UnityEngine.Object`, which has a **dual lifetime**: a managed C# shell living on the Boehm/IL2CPP GC heap and a native C++ engine object pointed to by `UnityEngine.Object.m_CachedPtr`. When Unity destroys an object (or unloads a scene), the native C++ object is freed and `m_CachedPtr` is zeroed **even though the managed `Il2CppObject*` pointer is still non-null** (Unity's infamous "fake null").
>
> `UnityObject` provides a zero-overhead, trivially copyable handle whose `IsAlive()` and `operator bool()` verify **both** the managed pointer and the dynamically probed native `m_CachedPtr`. For storing handles across frames or scene transitions, `UnityObjectPtr<T>` combines a weak GC handle (`Sx::GcWeakRef<Il2CppObject>`) with `m_CachedPtr` validation, and `LockAlive()` atomically promotes it to a move-only strong RAII root (`LockedUnityObject<T>`).

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Unity 2018 – Unity 6 (6000+):** `m_CachedPtr` offset is never hardcoded; `CachedPtr()` reads `Sx::Layout().unityObject.cachedPtr` probed once at `Sx::Init()` via [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) (handling 32-bit vs. 64-bit object header sizes and Unity 2018–6000+ layout changes). `DestroyImmediate()` automatically selects the 2-arg `DestroyImmediate(Object, bool)` overload and falls back to 1-arg `DestroyImmediate(Object)` if stripped.
> - **Non-JB iOS (Titanox 6-Hook Budget):** Pure metadata/memory access and standard IL2CPP bindings—consumes **0 hardware breakpoint slots** and works identically on jailed and jailbroken iOS (`arm64` / `arm64e`).
> - **Android Non-Root & BlueStacks:** Zero root or external process syscalls required. `CachedPtr()` reads directly from the in-process managed object header via `std::memcpy`, safe across ARM64, ARM32, x86, and x86_64 BlueStacks runtimes.
> - **Compile-Time Toggle:** Always available in `SxIL2CPP_Core` (`unity.h` or `include/SxIL2CPP/Unity/UnityObject.hpp`).

---

## Complete API Reference

### `Sx::Unity::UnityObject`

Inherits `Sx::ManagedHandleTag`. Guaranteed by `static_assert`:
- `std::is_trivially_copyable_v<UnityObject>`
- `sizeof(UnityObject) == sizeof(void*)`
- `Sx::ManagedHandle<UnityObject>`

#### Constructors & Handle Operations

| Signature | Description |
| --- | --- |
| `constexpr UnityObject() noexcept = default` | Constructs a null handle. |
| `constexpr UnityObject(std::nullptr_t) noexcept` | Constructs a null handle from `nullptr`. |
| `constexpr explicit UnityObject(Il2CppObject* raw) noexcept` | Wraps a raw `Il2CppObject*`. |
| `constexpr explicit UnityObject(Sx::Object obj) noexcept` | Wraps an existing [Sx::Object](../03%20-%20API%20&%20Reflection/Object.md) handle. |
| `Il2CppObject* Raw() const noexcept` | Returns the underlying raw `Il2CppObject*`. |
| `bool Valid() const noexcept` | Returns `raw_ != nullptr` (managed pointer non-null only; does **not** check `m_CachedPtr`). |
| `explicit operator bool() const noexcept` | Returns `IsAlive()` (both managed non-null **and** native `m_CachedPtr != nullptr`). |
| `bool operator==(const UnityObject& other) const noexcept` | Pointer identity comparison (`raw_ == other.raw_`). |
| `Sx::Object AsObject() const noexcept` | Converts to a generic [Sx::Object](../03%20-%20API%20&%20Reflection/Object.md) handle. |

#### Native Liveness & UnityEngine.Object Operations

| Signature | Description |
| --- | --- |
| `void* CachedPtr() const noexcept` | Validates pointer alignment/bounds and reads `Il2CppObject::klass` + `UnityEngine.Object.m_CachedPtr` at `Layout().unityObject.cachedPtr` via non-signaling `Platform::SafeMem::ReadNoFault`. Returns `nullptr` if null, unmapped, or offset unavailable. |
| `bool IsAlive() const noexcept` | Returns `raw_ != nullptr && CachedPtr() != nullptr`. Prevents Unity "fake null" dereferences. |
| `bool IsAliveSafe() const noexcept` | Fault-safe (`SafeMem::ReadNoFault`) liveness check for unverified or potentially stale `Il2CppObject*` addresses. |
| `std::string Name() const` | Calls `UnityEngine.Object.get_name()` and returns UTF-8 `std::string` (empty if `!IsAlive()`). |
| `void SetName(std::string_view newName) const` | Calls `UnityEngine.Object.set_name(string)` using `System::String::NewTemp`. |
| `int32_t InstanceId() const noexcept` | Calls `UnityEngine.Object.GetInstanceID()` (returns `0` if `!IsAlive()`). |
| `void Destroy(float delay = 0.0f) const noexcept` | Calls `UnityEngine.Object.Destroy(Object, float)`. |
| `void DestroyImmediate(bool allowDestroyingAssets = false) const noexcept` | Calls `UnityEngine.Object.DestroyImmediate(Object, bool)` (falls back to 1-arg overload if stripped). |
| `void DontDestroyOnLoad() const noexcept` | Calls `UnityEngine.Object.DontDestroyOnLoad(Object)` so the object survives scene loads. |

---

### `Sx::Unity::LockedUnityObject<T = UnityObject>`

Move-only RAII strong GC root returned by `UnityObjectPtr<T>::LockAlive()`. Keeps the managed object pinned from garbage collection for the scope of the lock while holding a typed Unity facade `T`.

| Signature | Description |
| --- | --- |
| `LockedUnityObject() noexcept = default` | Constructs an empty (invalid) locked handle. |
| `explicit LockedUnityObject(Sx::GcRoot<Il2CppObject> root) noexcept` | Adopts an existing strong [Sx::GcRoot](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md). |
| `bool Valid() const noexcept` | Returns `root_.Get() != nullptr && UnityObject(root_.Get()).IsAlive()`. |
| `explicit operator bool() const noexcept` | Returns `Valid()`. |
| `Il2CppObject* Raw() const noexcept` | Returns the strongly rooted `Il2CppObject*`. |
| `T Get() const noexcept` | Constructs and returns the typed lightweight handle `T(root_.Get())`. |

---

### `Sx::Unity::UnityObjectPtr<T = UnityObject>`

Weak GC reference + Unity native `m_CachedPtr` liveness check. Stores `Sx::GcWeakRef<Il2CppObject>` internally so cached scene objects **never prevent GC collection across scene unloads**, while guaranteeing zero use-after-destroy when promoted.

| Signature | Description |
| --- | --- |
| `UnityObjectPtr() noexcept = default` | Constructs an empty weak pointer. |
| `explicit UnityObjectPtr(Il2CppObject* raw) noexcept` | Tracks `raw` via a weak GC handle. |
| `explicit UnityObjectPtr(const T& handle) noexcept` | Tracks `handle.Raw()` via a weak GC handle. |
| `void Reset(Il2CppObject* raw = nullptr) noexcept` | Rebinds or clears the weak GC handle. |
| `void Reset(const T& handle) noexcept` | Rebinds the weak GC handle to `handle.Raw()`. |
| `bool IsAlive() const noexcept` | Checks weak target non-null **and** `UnityObject(p).IsAlive()`. |
| `explicit operator bool() const noexcept` | Returns `IsAlive()`. |
| `LockedUnityObject<T> LockAlive() const noexcept` | Atomically promotes the weak reference to a strong `Sx::GcRoot<Il2CppObject>` via `weak_.Lock()`, verifies `IsAlive()`, and returns a `LockedUnityObject<T>` (or empty handle if GC'd or Unity-destroyed). |

---

## Real-World C++20 Examples

### 1. Safely Tracking the Local Player Across Scene Unloads

```cpp
#include "./SxIL2CPP_v2/unity.h"

static Sx::Unity::UnityObjectPtr<Sx::Unity::GameObject> g_localPlayer;

void CacheLocalPlayer() {
    auto go = Sx::Unity::GameObject::Find("LocalPlayer");
    if (go) { // operator bool() calls IsAlive()
        g_localPlayer.Reset(go);
    }
}

void TeleportLocalPlayer(const Sx::Unity::Vector3& dest) {
    // Promotes weak GC ref -> strong GcRoot + verifies native m_CachedPtr != nullptr
    auto locked = g_localPlayer.LockAlive();
    if (!locked) {
        return; // Scene unloaded, player destroyed, or GC'd — zero crash!
    }
    Sx::Unity::GameObject player = locked.Get();
    player.GetTransform().SetPosition(dest);
}
```

### 2. Inspecting Native `m_CachedPtr` vs. Managed Shell

```cpp
void InspectObjectLifetime(Sx::Object rawObj) {
    Sx::Unity::UnityObject uo(rawObj);
    if (uo.Valid() && !uo.IsAlive()) {
        // Classic Unity "fake null": managed wrapper still on GC heap,
        // but C++ native engine object was already Destroy()'d.
        SX_LOG_INFO("Inspect", "Object %p is destroyed (m_CachedPtr == nullptr)", uo.Raw());
        return;
    }
    if (uo) {
        SX_LOG_INFO("Inspect", "Alive object '%s' (InstanceID=%d, native=%p)",
                    uo.Name().c_str(), uo.InstanceId(), uo.CachedPtr());
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **Understand `Valid()` vs. `IsAlive()` / `operator bool()`**
> - `Valid()` only checks `raw_ != nullptr` (pure pointer check, safe even before layout probing).
> - `IsAlive()` and `if (obj)` check **both** `raw_ != nullptr` and `m_CachedPtr != nullptr`.
> Never call native Unity methods (`Name()`, `Transform::Position()`, etc.) on an object where only `Valid()` is true; always check `if (obj)` or `obj.IsAlive()`.

> [!CAUTION]
> **Do Not Store `UnityObject` Directly Across Frames**
> `UnityObject` is a non-owning raw pointer handle (just like `GameObject`, `Transform`, `Camera`). Storing it in a `std::vector` across frames risks both GC collection and dangling native pointers. Store `UnityObjectPtr<T>` (for a single object) or [`UnityObjectCache<T>`](TripleSnapshot%20&%20ObjectCache.md) (for collections), and call `LockAlive()` before touching it.

> [!TIP]
> **Main-Thread Requirement for Mutations**
> `Name()`, `SetName()`, `Destroy()`, `DestroyImmediate()`, and `DontDestroyOnLoad()` call into Unity's native engine and MUST be invoked on the Unity main thread (e.g., inside [Lifecycle::OnFrame](Lifecycle.md) or via [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md)).

---

## Cross-References (XRefs)

- **Layer MOC:** [_Unity Engine MOC](_Unity%20Engine%20MOC.md)
- **Core Foundations:** [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)
- **Built Directly On `UnityObject`:** [Engine Facades](Engine%20Facades.md) · [TripleSnapshot & ObjectCache](TripleSnapshot%20&%20ObjectCache.md) · [Coroutines](Coroutines.md) (`BoundTo`) · [Physics](Physics.md) · [Rendering & Shaders](Rendering%20&%20Shaders.md) · [Unity Services](Unity%20Services.md)
- **API Interop:** [Object](../03%20-%20API%20&%20Reflection/Object.md) · [String & SmallCStr](../04%20-%20System%20Types/String%20&%20SmallCStr.md)
