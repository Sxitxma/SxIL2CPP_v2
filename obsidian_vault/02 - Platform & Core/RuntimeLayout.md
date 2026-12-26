---
title: RuntimeLayout
tags:
  - api
  - layer/platform-core
  - core
  - abi
  - obfuscation
  - unity6
aliases:
  - RuntimeLayout.hpp
  - Sx::Layout
  - LayoutSource
  - ProbeRuntimeLayout
layer: Platform & Core
header: include/SxIL2CPP/Core/RuntimeLayout.hpp
namespace: Sx
toggle: Always-On
platforms:
  - Windows
  - Linux
  - Android
  - iOS
---

# RuntimeLayout (`Core/RuntimeLayout.hpp`)

## Plain-English Overview

IL2CPP binary layouts change substantially across Unity 2018–2020 (Mono BCL, dummy `this` on static methods, `Nullable` `value`-first, 80-byte `MethodInfo`), Unity 2021.2–2022 (CoreFX BCL, `virtualMethodPointer` in `MethodInfo`, `Nullable` `hasValue`-first), and Unity 6 / 6000+ (96-byte `MethodInfo`, `FindObjectsByType`, marshalled `IntPtr _unity_self` ICalls) — and obfuscators frequently rename private fields inside `mscorlib` and `UnityEngine.CoreModule`!

`Sx::RuntimeLayout` dynamically probes **all VM header offsets, BCL container layouts, delegate layouts, Unity object offsets, and Unity 6 ABI flags once at startup** using a **3-tier obfuscation-resilient cascade**:
- **Tier 1 (`LayoutSource::Name`)**: Multi-name field lookup across Mono, CoreFX, and Unity 6 names.
- **Tier 2 (`LayoutSource::Structural`)**: Pure **type-signature & declaration-order probing** (survives 100%-obfuscated corlib field names!).
- **Tier 3 (`LayoutSource::Fallback`)**: Architecture-verified (`32-bit`/`64-bit`) safe defaults.

> [!NOTE]
> **Header, Toggle & 4-Platform Support**
> - **Header:** `include/SxIL2CPP/Core/RuntimeLayout.hpp`
> - **Umbrella Include:** `#include "./SxIL2CPP_v2/core.h"` or `#include "./SxIL2CPP_v2/include.h"`
> - **Namespace:** `Sx`
> - **Toggle:** Always-On (populated automatically by `Sx::Init()` when `InitOptions::probeLayout == true`)
> - **4-Platform Support:** Full 32-bit (`x86`, `armeabi-v7a`) and 64-bit (`x64`, `arm64`, `arm64e`) support; uses `SafeMem::ReadNoFault` when inspecting open generic `Il2CppType` views so probing never faults.

---

## Complete Type & Function Reference

### 1. `enum class LayoutSource : uint8_t` & `LayoutSourceName`

```cpp
enum class LayoutSource : uint8_t {
    Fallback   = 0,
    Name       = 1,
    Structural = 2,
};

[[nodiscard]] constexpr const char* LayoutSourceName(LayoutSource src) noexcept;
```

Returns `"Name"`, `"Structural"`, or `"Fallback"` so you can verify whether a game's corlib was clean (`Name`) or obfuscated (`Structural`).

### 2. `struct RuntimeLayout`

`static constexpr size_t kInvalidOffset = static_cast<size_t>(-1);`

#### A. VM Header Offsets (dynamically queried from `il2cpp_*_header_size` / `il2cpp_offset_of_*` exports)

| Member | Default (Fallback) | Purpose |
|---|---|---|
| `uint32_t objectHeaderSize` | `2 * sizeof(void*)` | Size of `Il2CppObject` header (`klass` + `monitor`) |
| `uint32_t arrayHeaderSize` | `4 * sizeof(void*)` | Offset of element `[0]` inside `Il2CppArray` |
| `uint32_t arrayBoundsOffset` | `2 * sizeof(void*)` | Offset of `bounds` pointer inside `Il2CppArray` |
| `uint32_t arrayLengthOffset` | `3 * sizeof(void*)` | Offset of `max_length` inside `Il2CppArray` |
| `uint32_t stringLengthOffset` | `objectHeaderSize` | Offset of `int32_t length` in `Il2CppString` |
| `uint32_t stringCharsOffset` | `objectHeaderSize + 4` | Offset of UTF-16 `Il2CppChar chars[0]` in `Il2CppString` |

#### B. Probed BCL & Unity Sub-Layouts

| Sub-Struct Member | Probed Fields | Tier-2 Structural Strategy |
|---|---|---|
| `list` (`ListLayout`) | `items`, `size`, `version`, `source` | Sole `TypeEnum::SzArray` = `items`; 1st `I4` = `size`; 2nd `I4` = `version`. |
| `dictionary` (`DictionaryLayout`) | `buckets`, `entries`, `count`, `freeList`, `freeCount`, `version`, `comparer`, `keys`, `values`, `entryFreeUsesNext`, `source` | `SzArray` of `I4` = `buckets`; non-`I4` `SzArray` = `entries`; sequential `I4`s = `count`, `freeList`, `freeCount`, `version`; `entryFreeUsesNext` distinguishes CoreFX unsigned-hash `next < -1` free lists from Mono `hashCode < 0`. |
| `delegate` (`DelegateLayout`) | `methodPtr`, `invokeImpl`, `target`, `method`, `delegateTrampoline`, `extraArg`, `methodCode`, `interpMethod`, `interpInvokeImpl`, `methodInfo`, `originalMethodInfo`, `data`, `methodIsVirtual`, `source` | 1st/2nd/3rd/4th/5th `IntPtr` (`I`/`U`) = `methodPtr`, `invokeImpl`, `method`, `delegateTrampoline`, `extraArg`; 1st `System.Object` = `target`; `Boolean` = `methodIsVirtual`. |
| `multicastDelegate` (`MulticastDelegateLayout`) | `delegates`, `source` | Sole `SzArray` declared on `MulticastDelegate` (Tier 3 derives safely from `Delegate` vs. `MulticastDelegate` instance size). |
| `parameterInfo` (`ParameterInfoLayout`) | `defaultValueImpl`, `nameImpl`, `positionImpl`, `attrsImpl`, `classImpl`, `memberImpl` | Multi-name probe (`DefaultValueImpl`/`_defaultValue`, etc.). |
| `stackFrame` (`StackFrameLayout`) | `ilOffset`, `nativeOffset`, `methodAddress`, `methodIndex`, `methodBase`, `fileName`, `lineNumber`, `columnNumber`, `internalMethodName` | Multi-name probe across Mono/CoreFX `System.Diagnostics.StackFrame`. |
| `unityObject` (`UnityObjectLayout`) | `cachedPtr`, `source` | Sole `IntPtr` (`I`/`U`) instance field on `UnityEngine.Object` (or `IntPtr` at `objectHeaderSize`). |

#### C. ABI, BCL & Unity 6 Probe Flags

| Member | Type | How It Is Probed |
|---|---|---|
| `staticMethodHasDummyThis` | `bool` | Pointer-equality scan on `System.Object`'s `MethodInfo` words: `[3]==name && [4]==klass` → `false` (Unity ≥2021.2); `[2]==name && [3]==klass` → `true` (Unity <2021.2 where static native calls take leading dummy `nullptr`). |
| `nullableHasValueFirst` | `bool` | Checks `System.Nullable<T>` field offsets/declaration order (`true` on CoreFX/Unity ≥2021.2; `false` on legacy Mono). |
| `nullableSource` | `LayoutSource` | Resolution tier (`Name`, `Structural`, or `Fallback`) for `Nullable<T>`. |
| `methodInfoSize` | `size_t` | Base `88B`/`48B` (≥2021.2) or `80B`/`44B` (<2021.2), refined from contiguous `MethodInfo` slab stride (e.g., `96B` on Unity 6). |
| `hasFindObjectsByType` | `bool` | `true` if `UnityEngine.Object::FindObjectsByType` exists (Unity 2022.2+ / Unity 6). |
| `unity6MarshalledICalls` | `bool` | Inspects param 0 of `UnityEngine.Transform::get_position_Injected` (fallback: `Object::GetName_Injected`/`SetName_Injected`/`GetName`): `true` when param 0 is non-ByRef `IntPtr`/`UIntPtr`/`Ptr` (`_unity_self`), `false` on Unity ≤2022. |
| `probed` | `bool` | `true` once `ProbeRuntimeLayout()` has run. |

#### D. Diagnostic Method & Global Accessors

```cpp
[[nodiscard]] std::string RuntimeLayout::Summary() const;

[[nodiscard]] const RuntimeLayout& Layout() noexcept;
void ProbeRuntimeLayout() noexcept;
void ResetRuntimeLayout() noexcept;
```

---

## Real-World Game RE/Modding Examples

### Example 1: Printing a Full Startup Layout Report & Adapting to Unity 6

```cpp
#include "./SxIL2CPP_v2/core.h"

void PrintRuntimeDiagnostics() {
    const Sx::RuntimeLayout& rl = Sx::Layout();
    SX_LOG_INFO("Layout", "%s", rl.Summary().c_str());

    if (rl.unity6MarshalledICalls) {
        SX_LOG_INFO("Layout", "Unity 6 marshalled ICall ABI active (IntPtr _unity_self).");
    }
    if (rl.staticMethodHasDummyThis) {
        SX_LOG_INFO("Layout", "Legacy Unity <2021.2 ABI: static direct calls pass dummy nullptr this.");
    }
    if (rl.list.source == Sx::LayoutSource::Structural) {
        SX_LOG_WARN("Layout", "Corlib appears obfuscated — List<T> recovered via Tier-2 structural probing!");
    }
}
```

---

## Pitfalls & Best Practices

> [!TIP]
> **Never Hardcode `0x10`, `0x18`, or `m_CachedPtr` Offsets**
> Offsets differ between 32-bit ARM (`armeabi-v7a`) and 64-bit (`arm64-v8a`/`x64`), and between Unity 2019, 2022, and Unity 6. Always read `Sx::Layout().objectHeaderSize`, `Sx::Layout().unityObject.cachedPtr`, `Sx::Layout().list.items`, etc.

> [!NOTE]
> **Static Method Direct Calls Are Automatically Adapted**
> [BoundMethod::CallDirectStatic](Bindings%20&%20BindingSet.md) and [Method::Invoke](../03%20-%20API%20&%20Reflection/Method.md) consult `Sx::Layout().staticMethodHasDummyThis` automatically so your code stays identical across Unity 2018 through Unity 6.

---

## Cross-References (XRefs)

- **Built On:** [Exports](Exports.md) · [SafeMem](SafeMem.md) · [Types & Handles](Types%20&%20Handles.md) · [Log](Log.md)
- **Consumers:** [Initializer](Initializer.md) · [Bindings & BindingSet](Bindings%20&%20BindingSet.md) · [List](../04%20-%20System%20Types/List.md) · [Dictionary](../04%20-%20System%20Types/Dictionary.md) · [Delegate & MulticastDelegate](../04%20-%20System%20Types/Delegate%20&%20MulticastDelegate.md) · [Nullable & Span](../04%20-%20System%20Types/Nullable%20&%20Span.md) · [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md) · [Engine Facades](../05%20-%20Unity%20Engine/Engine%20Facades.md) · [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md)
- **Concepts:** [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Cross-Platform Architecture](../01%20-%20Concepts/Cross-Platform%20Architecture.md)
