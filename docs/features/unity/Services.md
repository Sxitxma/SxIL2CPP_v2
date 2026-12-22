# Unity Services

`Services.hpp` wraps common Unity utility classes: `Application`, `Input`, `Cursor`, `PlayerPrefs`, `Resources`, `AssetBundle`, and `Json`. Use it to check game versions, read input or unlock the mouse cursor, edit saved preferences, load asset bundles, and serialize managed objects to or from JSON.

```cpp
#include <SxIL2CPP/Unity/Services.hpp> // or #include "unity.h"
```

Header: `include/SxIL2CPP/Unity/Services.hpp`

## Quick Examples

### 1. Read app info, check input, and unlock the cursor for a menu

```cpp
#include <SxIL2CPP/Unity/Services.hpp>

using namespace Sx::Unity;

std::string ver = Application::UnityVersion();
Application::SetTargetFrameRate(120);

if (!Input::UsesNewInputSystem() && Input::GetKeyDown(282)) { // KeyCode.F1
    bool showMenu = !Cursor::Visible();
    Cursor::SetVisible(showMenu);
    Cursor::SetLockState(showMenu ? CursorLockMode::None : CursorLockMode::Locked);
}
```

### 2. Edit `PlayerPrefs` and serialize a managed object with `Json`

```cpp
using namespace Sx::Unity;

if (!PlayerPrefs::HasKey("volume")) {
    PlayerPrefs::SetFloat("volume", 0.5f);
    PlayerPrefs::Save();
}

std::string json = Json::ToJson(playerStatsObj, /*pretty=*/true);
Sx::Object parsed = Json::FromJson(json, statsClass);
```

### 3. Load an `AssetBundle` or scan loaded assets with `Resources`

```cpp
using namespace Sx::Unity;

if (AssetBundle bundle = AssetBundle::LoadFromFile("mods/ui.bundle")) {
    UnityObject prefab = bundle.LoadAsset("OverlayPanel");
    bundle.Unload(/*unloadAllLoadedObjects=*/false);
}

auto allTextures = Resources::FindObjectsOfTypeAll(texture2DClass);
```

## Key APIs

| API | What it does |
| --- | --- |
| `Application::Version()` / `UnityVersion()` / `ProductName()` / `Identifier()` | Reads app metadata and Unity engine version string. |
| `Application::PersistentDataPath()` / `TargetFrameRate()` / `SetTargetFrameRate(fps)` / `IsFocused()` | Gets writable save path, FPS cap, and window focus state. |
| `Input::GetKey(code)` / `GetKeyDown` / `GetKeyUp` / `GetMouseButton*` | Polls legacy `UnityEngine.Input` keys and mouse buttons. |
| `Input::MousePosition()` / `TouchCount()` / `UsesNewInputSystem()` | Reads pointer/touch info or detects Unity's new `InputSystem`. |
| `Cursor::Visible()` / `SetVisible(bool)` / `LockState()` / `SetLockState(mode)` | Shows/hides the mouse cursor and sets `CursorLockMode` (`None`, `Locked`, `Confined`). |
| `PlayerPrefs::GetInt` / `SetInt` / `GetFloat` / `SetFloat` / `GetString` / `SetString`, `HasKey`, `DeleteKey`, `Save()` | Reads, writes, deletes, and flushes `int`, `float`, and `string` prefs. |
| `Resources::FindObjectsOfTypeAll(cls)` / `Load(path, cls)` | Finds all loaded assets of a type or loads from a `Resources/` folder. |
| `AssetBundle::LoadFromFile(path)` / `LoadAsset(name, cls)` / `Unload(all)` | Loads a Unity `.bundle` file from disk, extracts assets, and unloads it. |
| `Json::ToJson(obj, pretty)` / `FromJson(json, cls)` | Uses `UnityEngine.JsonUtility` (automatically falls back to `Newtonsoft.Json` if present). |

## Good to Know

- If a game uses Unity's newer `UnityEngine.InputSystem` instead of legacy `UnityEngine.Input`, `Input::UsesNewInputSystem()` returns `true` and `Input::GetKey*` returns `false` without crashing.
- Call `PlayerPrefs::Save()` after writing keys so changes are flushed to disk immediately.
- Run `Resources`, `AssetBundle`, `Cursor`, `Input`, and `Application` calls on the Unity main thread; unload bundles with `Unload(false)` to keep already-loaded assets intact.

## See Also

- [UnityObject](UnityObject.md) — Working with `UnityObject` handles returned by `Resources` and `AssetBundle`
- [Engine](Engine.md) — `GameObject`, `SceneManager`, and `Time`
- [Class](../api/Class.md) — Resolving `Sx::Class` arguments for `Resources` and `Json::FromJson`
- [Back to All Features](../../APIReference.md)
