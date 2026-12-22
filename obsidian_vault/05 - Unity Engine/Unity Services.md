---
title: "Unity Services"
tags:
  - sxil2cpp
  - unity-engine
  - services
  - input
  - playerprefs
  - assetbundle
  - json
aliases:
  - Application
  - Input
  - Cursor
  - CursorLockMode
  - PlayerPrefs
  - Resources
  - AssetBundle
  - Json
  - Services.hpp
layer: "05 - Unity Engine"
header: "include/SxIL2CPP/Unity/Services.hpp"
namespace: "Sx::Unity"
toggle: "Always On (SxIL2CPP_Core)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# Unity Services (`Application`, `Input`, `Cursor`, `PlayerPrefs`, `Resources`, `AssetBundle`, `Json`)

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Unity/Services.hpp` provides clean, safe, version-resilient facades for Unity's everyday application and asset services: app metadata & FPS cap (`Application`), legacy input & New Input System detection (`Input`), mouse visibility/locking (`Cursor`), persistent key-value storage (`PlayerPrefs`), loaded/embedded asset queries (`Resources`), runtime bundle loading (`AssetBundle`), and managed object serialization (`Json` via `JsonUtility` with automatic `Newtonsoft.Json.JsonConvert` fallback).

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Unity 2018 – Unity 6 (6000+):**
>   - **New Input System Safety:** On Unity 2020–6000+ projects configured to *"Input System Package (New) Only"*, calling `UnityEngine.Input.*` throws a managed `InvalidOperationException`. All `Sx::Unity::Input` methods use `BoundMethod::InvokeStatic` (via `il2cpp_runtime_invoke`, catching managed exceptions cleanly and returning `false`/`0`) instead of `CallDirect`, and `Input::UsesNewInputSystem()` probes `UnityEngine.InputSystem.InputSystem` so you can adapt cleanly!
>   - **Json Fallback:** `Json::ToJson()` and `Json::FromJson()` prefer `UnityEngine.JsonUtility`, and automatically fall back to `Newtonsoft.Json.JsonConvert` (`SerializeObject` / `DeserializeObject`) if `JsonUtility` is stripped or absent.
>   - **Overload Cascades:** `PlayerPrefs::GetInt/GetFloat/GetString` cascade from 2-arg `(key, default)` → 1-arg `(key)` guarded by `HasKey`; `AssetBundle::LoadFromFile` cascades from 1-arg `(path)` → 3-arg `(path, crc=0, offset=0)`; `AssetBundle::LoadAsset` cascades across `(name, Type)` → `(name)` → `(name, typeof(UnityEngine.Object))`.
> - **Non-JB iOS (Titanox 6-Hook Budget):** Zero hardware breakpoint slots consumed. `Application::PersistentDataPath()` returns the jailed app's writable `Documents` sandbox directory (paired with [Paths](../02%20-%20Platform%20&%20Core/Paths.md)).
> - **Android Non-Root & BlueStacks:** `Application::PersistentDataPath()` returns the app's sandboxed `/storage/emulated/0/Android/data/<pkg>/files` or internal files directory without needing root. `AssetBundle::LoadFromFile()` can load custom shaders/models directly from the app sandbox.
> - **`TypeMapTraits` Integration:** Specializes `Sx::System::TypeMapTraits<Sx::Unity::AssetBundle>`.

---

## Complete API Reference

### `Sx::Unity::CursorLockMode` (`int32_t`)

```cpp
enum class CursorLockMode : int32_t {
    None     = 0,
    Locked   = 1,
    Confined = 2,
};
```

### `Sx::Unity::Application` (Static Facade)

| Method | Unity Property |
| --- | --- |
| `static std::string Version()` | `Application.version` (game build version — great for [Profile](../02%20-%20Platform%20&%20Core/Profile.md) keys!) |
| `static std::string UnityVersion()` | `Application.unityVersion` (e.g., `"2022.3.40f1"`, `"6000.0.23f1"`) |
| `static std::string ProductName()` | `Application.productName` |
| `static std::string Identifier()` | `Application.identifier` (Bundle ID / Android package name) |
| `static std::string PersistentDataPath()` | `Application.persistentDataPath` (sandbox-writable on iOS & Android) |
| `static int32_t TargetFrameRate() noexcept` | `Application.targetFrameRate` |
| `static void SetTargetFrameRate(int32_t fps) noexcept` | `Application.targetFrameRate = fps` (e.g., `120` FPS unlocker!) |
| `static bool IsFocused() noexcept` | `Application.isFocused` |

### `Sx::Unity::Input` (Static Facade — Safe Under New Input System)

| Method | Unity API |
| --- | --- |
| `static bool GetKey(int32_t keyCode) noexcept` | `Input.GetKey(KeyCode)` |
| `static bool GetKeyDown(int32_t keyCode) noexcept` | `Input.GetKeyDown(KeyCode)` |
| `static bool GetKeyUp(int32_t keyCode) noexcept` | `Input.GetKeyUp(KeyCode)` |
| `static bool GetMouseButton(int32_t button) noexcept` | `Input.GetMouseButton(int)` |
| `static bool GetMouseButtonDown(int32_t button) noexcept` | `Input.GetMouseButtonDown(int)` |
| `static Vector3 MousePosition() noexcept` | `Input.mousePosition` |
| `static int32_t TouchCount() noexcept` | `Input.touchCount` |
| `static bool UsesNewInputSystem() noexcept` | Returns `true` if `UnityEngine.InputSystem.InputSystem` class is present in the runtime. |

### `Sx::Unity::Cursor` (Static Facade)

| Method | Unity API |
| --- | --- |
| `static bool Visible() noexcept` / `static void SetVisible(bool visible) noexcept` | `Cursor.visible` (show mouse while ImGui menu is open) |
| `static CursorLockMode LockState() noexcept` | `Cursor.lockState` |
| `static void SetLockState(CursorLockMode mode) noexcept` / `static void SetLockState(int32_t mode) noexcept` | `Cursor.lockState = mode` |

### `Sx::Unity::PlayerPrefs` (Static Facade)

| Method | Unity API |
| --- | --- |
| `static int32_t GetInt(std::string_view key, int32_t defaultValue = 0) noexcept` | `PlayerPrefs.GetInt` |
| `static void SetInt(std::string_view key, int32_t value) noexcept` | `PlayerPrefs.SetInt` |
| `static float GetFloat(std::string_view key, float defaultValue = 0.0f) noexcept` | `PlayerPrefs.GetFloat` |
| `static void SetFloat(std::string_view key, float value) noexcept` | `PlayerPrefs.SetFloat` |
| `static std::string GetString(std::string_view key, std::string_view defaultValue = {})` | `PlayerPrefs.GetString` |
| `static void SetString(std::string_view key, std::string_view value) noexcept` | `PlayerPrefs.SetString` |
| `static bool HasKey(std::string_view key) noexcept` | `PlayerPrefs.HasKey` |
| `static void DeleteKey(std::string_view key) noexcept` | `PlayerPrefs.DeleteKey` |
| `static void Save() noexcept` | `PlayerPrefs.Save()` (flushes to disk/NSUserDefaults/SharedPreferences/Registry) |

### `Sx::Unity::Resources` (Static Facade)

| Method | Description |
| --- | --- |
| `static std::vector<UnityObject> FindObjectsOfTypeAll(Sx::Class typeClass)` | Finds **all** loaded Unity objects of `typeClass` including assets, prefabs, inactive objects, and hidden `DontDestroyOnLoad` singletons—filtered to alive `m_CachedPtr` objects! |
| `static UnityObject Load(std::string_view path, Sx::Class typeClass = {}) noexcept` | Loads an asset from Unity's `Resources/` bundle (2-arg typed or 1-arg fallback). |

### `Sx::Unity::AssetBundle` (`ManagedHandle`)

Pointer-sized, trivially copyable `Sx::ManagedHandle` wrapping `UnityEngine.AssetBundle` (with `TypeMapTraits<AssetBundle>`).

| Method | Description |
| --- | --- |
| Standard `ManagedHandle` constructors, `Raw()`, `Valid()`, `IsAlive()`, `operator bool()`, `operator==`, `AsObject()`, `AsUnityObject()`, `Name()` | Handle interface. |
| `static AssetBundle LoadFromFile(std::string_view path) noexcept` | Loads a Unity `.bundle` / AssetBundle file from disk. |
| `UnityObject LoadAsset(std::string_view name, Sx::Class typeClass = {}) const noexcept` | Loads a named asset (e.g., custom `Shader`, `Material`, `Texture2D`, prefab `GameObject`) from the bundle. |
| `void Unload(bool unloadAllLoadedObjects = false) const noexcept` | Releases compressed bundle file handle (`false` keeps already-loaded assets alive; `true` destroys them too). |

### `Sx::Unity::Json` (Static Facade)

| Method | Description |
| --- | --- |
| `static std::string ToJson(Sx::Object obj, bool pretty = false)` | Serializes a managed C# object to JSON via `UnityEngine.JsonUtility.ToJson` (auto-falls back to `Newtonsoft.Json.JsonConvert.SerializeObject`). |
| `static Sx::Object FromJson(std::string_view json, Sx::Class typeClass)` | Deserializes JSON into a managed instance of `typeClass` via `JsonUtility.FromJson` (auto-falls back to `JsonConvert.DeserializeObject`). |

---

## Real-World C++20 Examples

### 1. Unlocking 120 FPS & Inspecting Game Metadata / Hidden Singletons

```cpp
#include "./SxIL2CPP_v2/unity.h"

void InitGameTweaks() {
    using namespace Sx::Unity;

    SX_LOG_INFO("App", "%s v%s (%s) on Unity %s | Data: %s",
                Application::ProductName().c_str(),
                Application::Version().c_str(),
                Application::Identifier().c_str(),
                Application::UnityVersion().c_str(),
                Application::PersistentDataPath().c_str());

    // Unlock frame rate on 120Hz mobile/desktop displays
    if (Application::TargetFrameRate() > 0 && Application::TargetFrameRate() < 120) {
        Application::SetTargetFrameRate(120);
    }

    // Dump all loaded Material assets (including prefabs & hidden assets!)
    auto matCls = Sx::Image::UnityCore().GetClass("UnityEngine", "Material");
    auto mats   = Resources::FindObjectsOfTypeAll(matCls);
    SX_LOG_INFO("App", "Found %zu loaded Unity Materials", mats.size());
}
```

### 2. Unlocking the Cursor When Toggling an In-Game Mod Menu & Dumping a Managed Save Struct

```cpp
void SetMenuOpen(bool open) {
    using namespace Sx::Unity;
    Cursor::SetVisible(open);
    Cursor::SetLockState(open ? CursorLockMode::None : CursorLockMode::Locked);
}

void DumpManagedSaveObject(Sx::Object saveData) {
    // Works with JsonUtility OR Newtonsoft.Json automatically!
    std::string json = Sx::Unity::Json::ToJson(saveData, /*pretty=*/true);
    SX_LOG_INFO("SaveDump", "%s", json.c_str());
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **`Resources::FindObjectsOfTypeAll()` Includes Uninstantiated Prefabs & Assets**
> Unlike `GameObject::FindObjectsByType()`, `Resources::FindObjectsOfTypeAll()` returns **prefab templates and asset objects** in addition to live scene instances! Filter `GameObject` results by checking `go.ActiveInHierarchy()` or checking whether the object belongs to a valid loaded `Scene` if you only want live scene actors.

> [!TIP]
> **`JsonUtility` Limitations vs. `Newtonsoft.Json`**
> Unity's `JsonUtility` only serializes `[Serializable]` classes/structs with public or `[SerializeField]` fields and ignores `Dictionary<K,V>` and properties. If `Json::ToJson()` returns `"{}"` on a game object containing dictionaries or auto-properties, inspect fields directly via [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md) or invoke `Newtonsoft.Json` explicitly if present.

> [!NOTE]
> **Check `Input::UsesNewInputSystem()` on Modern Unity Games**
> If `Input::UsesNewInputSystem()` returns `true` and `Input::GetKey()` always returns `false`, the game disabled the Legacy Input Manager. Read OS input directly (e.g., Win32 `WndProc`/`GetAsyncKeyState`, Android `AInputEvent`, or iOS `UIEvent`/touches) or reflect `UnityEngine.InputSystem.Keyboard.current`.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Unity Engine MOC](_Unity%20Engine%20MOC.md)
- **Related Unity Modules:** [UnityObject & UnityObjectPtr](UnityObject%20&%20UnityObjectPtr.md) · [Engine Facades](Engine%20Facades.md) · [Rendering & Shaders](Rendering%20&%20Shaders.md) · [Lifecycle](Lifecycle.md)
- **Platform & Persistence:** [Paths](../02%20-%20Platform%20&%20Core/Paths.md) · [Profile](../02%20-%20Platform%20&%20Core/Profile.md) · [TypeMap](../04%20-%20System%20Types/TypeMap.md) · [Object](../03%20-%20API%20&%20Reflection/Object.md)
- **Live Debugging:** [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md) · [Recipe - Mobile Live Debugging with DevBridge & Watch](../08%20-%20Real-World%20Recipes/Recipe%20-%20Mobile%20Live%20Debugging%20with%20DevBridge%20&%20Watch.md)
