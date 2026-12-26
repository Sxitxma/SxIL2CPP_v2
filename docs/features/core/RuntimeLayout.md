# Runtime Layout Probing (`RuntimeLayout`)

`RuntimeLayout.hpp` stores internal IL2CPP and Unity memory offsets probed automatically at startup across Unity 2018 through Unity 6000+. Use `Sx::Layout()` when inspecting how the library detected `List`, `Dictionary`, `Delegate`, `UnityEngine.Object`, or Unity 6 ABI details, or when reading raw object/array headers safely.

```cpp
#include "./SxIL2CPP_v2/core.h"
```

Header: `include/SxIL2CPP/Core/RuntimeLayout.hpp`

## Quick Examples

### 1. Print the probed layout summary after startup

```cpp
#include "./SxIL2CPP_v2/core.h"

void LogLayoutInfo() {
    const Sx::RuntimeLayout& layout = Sx::Layout();
    SX_LOG_INFO("Layout", "Probed=%s\n%s",
                layout.probed ? "true" : "false",
                layout.Summary().c_str());
}
```

### 2. Read a raw `UnityEngine.Object` native pointer offset safely

```cpp
#include "./SxIL2CPP_v2/core.h"

void* ReadNativeCachedPtr(Il2CppObject* unityObj) {
    const auto& uo = Sx::Layout().unityObject;
    if (!unityObj || uo.cachedPtr == Sx::RuntimeLayout::kInvalidOffset) {
        return nullptr;
    }
    void* nativePtr = nullptr;
    auto* slot = reinterpret_cast<const uint8_t*>(unityObj) + uo.cachedPtr;
    return Sx::Platform::SafeMem::TryRead(slot, nativePtr) ? nativePtr : nullptr;
}
```

### 3. Check how offsets were resolved and Unity 6 ABI flags

```cpp
#include "./SxIL2CPP_v2/core.h"

void CheckAbiProbes() {
    const Sx::RuntimeLayout& layout = Sx::Layout();
    SX_LOG_INFO("Layout", "List source=%s, dummyThis=%d, unity6ICalls=%d",
                Sx::LayoutSourceName(layout.list.source),
                layout.staticMethodHasDummyThis ? 1 : 0,
                layout.unity6MarshalledICalls ? 1 : 0);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Layout()` | Returns `const RuntimeLayout&` with all probed header sizes, field offsets, and ABI flags. |
| `RuntimeLayout::Summary()` | Formats a readable multi-line report of every detected offset and probe source. |
| `RuntimeLayout::kInvalidOffset` | Sentinel (`static_cast<size_t>(-1)`) marking an offset that could not be resolved. |
| `objectHeaderSize` / `arrayHeaderSize` / `arrayBoundsOffset` / `arrayLengthOffset` | Core VM header sizes and array header offsets. |
| `stringLengthOffset` / `stringCharsOffset` | Offsets to `Il2CppString` length (`int32_t`) and UTF-16 character data. |
| `list` / `dictionary` / `delegate` / `multicastDelegate` / `parameterInfo` / `stackFrame` / `unityObject` | Sub-structs holding field byte offsets (`dictionary.entryFreeUsesNext` tracks CoreFX `next < -1` vs Mono `hashCode < 0`) and `LayoutSource` (`Name`, `Structural`, or `Fallback`). |
| `staticMethodHasDummyThis` / `nullableHasValueFirst` / `methodInfoSize` | Runtime ABI flags for older IL2CPP static methods, Mono vs CoreFX `Nullable<T>`, and `MethodInfo` size. |
| `hasFindObjectsByType` / `unity6MarshalledICalls` | Unity 6 feature probes used automatically by `Unity/*` helpers. |
| `Sx::LayoutSource` / `Sx::LayoutSourceName(src)` | Tells whether offsets came from field `Name`, `Structural` type matching (obfuscated), or `Fallback`. |
| `Sx::ProbeRuntimeLayout()` / `Sx::ResetRuntimeLayout()` | Internal lifecycle helpers called automatically by `Sx::Init()` and `Sx::Shutdown()`. |

## Good to Know

- `Sx::Init()` runs `ProbeRuntimeLayout()` automatically unless you set `InitOptions::probeLayout = false`.
- Always check an offset against `RuntimeLayout::kInvalidOffset` before using it in pointer arithmetic.
- `LayoutSource::Structural` means the game obfuscated field names, so `SxIL2CPP_v2` matched fields by type and order instead.

## See Also

- [Initializer](../core/Initializer.md)
- [Nullable & Span](../system/NullableAndSpan.md)
- [UnityObject](../unity/UnityObject.md)
- [Back to All Features](../../APIReference.md)
