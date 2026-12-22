---
title: "Rendering & Shaders"
tags:
  - sxil2cpp
  - unity-engine
  - rendering
  - shaders
  - chams
  - bones
  - texture
aliases:
  - Shader
  - Material
  - Renderer
  - SkinnedMeshRenderer
  - Animator
  - Texture2D
  - HumanBodyBones
  - Rendering.hpp
layer: "05 - Unity Engine"
header: "include/SxIL2CPP/Unity/Rendering.hpp"
namespace: "Sx::Unity"
toggle: "Always On (SxIL2CPP_Core)"
platforms:
  - Windows
  - Linux
  - Android
  - iOS (Jailbroken)
  - iOS (Non-JB / Titanox)
---

# Rendering, Shaders, Skeletons & Texture Readback (`Rendering.hpp`)

> [!NOTE]
> **Plain-English Overview**
> `include/SxIL2CPP/Unity/Rendering.hpp` wraps Unity's rendering, material, skeletal animation, and texture subsystems: `HumanBodyBones`, `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, and `Texture2D`. It powers four classic game-modding and RE workflows out of the box:
> 1. **Chams & Material Highlighting** (`Shader::Find`, `Renderer::SetMaterial` / `SetSharedMaterial`, URP/HDRP + Built-in `Material::SetColorAny()`).
> 2. **Skeleton & Bone ESP** (`Animator::GetBoneTransform(HumanBodyBones::Head)` and `SkinnedMeshRenderer::Bones()`).
> 3. **Tight 3D Bounding Boxes & Frustum Visibility** (`Renderer::Bounds()` and `Renderer::IsVisible()`).
> 4. **GPU-Safe Texture / Icon / Minimap Extraction** (`Texture2D::ReadBackPNG()`, which works even on non-readable GPU-compressed textures by blitting through a temporary `RenderTexture` and automatically restoring `RenderTexture.active`!).

> [!NOTE]
> **4-Platform & Unity 2018–6000+ Compatibility**
> - **Built-in RP, URP, and HDRP (Unity 2018 – Unity 6 / 6000+):**
>   - `Material::SetColorAny()` writes **both** `"_BaseColor"` (URP/HDRP Lit/Unlit) and `"_Color"` (Built-in Standard/Legacy), falling back to `Material.set_color` if `SetColor(string, Color)` is stripped.
>   - `Material::SetInt` / `GetInt` auto-fallback to Unity 2021+ `SetInteger` / `GetInteger` when `SetInt`/`GetInt` are absent.
>   - `Texture2D::EncodeToPNG()` probes `UnityEngine.ImageConversion.EncodeToPNG(Texture2D)` (Unity 2018–6000+) first and falls back to legacy instance `Texture2D.EncodeToPNG()`.
>   - `Texture2D::ReadBackPNG()` handles both 5-arg and 3-arg `RenderTexture.GetTemporary`, 4-arg (`RGBA32`, `mipChain=false`) and 2-arg `Texture2D` constructors, 3-arg/4-arg `ReadPixels`, and 0-arg/1-arg `Apply()`, with an RAII `RtScopeGuard` that guarantees `RenderTexture.active` restoration, `ReleaseTemporary`, and staging `DestroyImmediate` on every exit path!
> - **Non-JB iOS (Titanox 6-Hook Budget):** Zero hardware breakpoints consumed. Works identically on Metal (iOS), Vulkan/GLES (Android Non-Root & BlueStacks), and DX11/DX12/OpenGL (Windows/Linux).
> - **`TypeMapTraits` Integration:** Specializes `Sx::System::TypeMapTraits<T>` for `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, and `Texture2D`.

---

## Complete API Reference

### `Sx::Unity::HumanBodyBones` (`int32_t`)

Exact `UnityEngine.HumanBodyBones` indices (stable across Unity 2018–6000+):

| Enumerator | Value | Enumerator | Value | Enumerator | Value |
| --- | --- | --- | --- | --- | --- |
| `Hips` | `0` | `Neck` | `9` | `RightHand` | `18` |
| `LeftUpperLeg` | `1` | `Head` | `10` | `LeftToes` | `19` |
| `RightUpperLeg` | `2` | `LeftShoulder` | `11` | `RightToes` | `20` |
| `LeftLowerLeg` | `3` | `RightShoulder` | `12` | `LeftEye` | `21` |
| `RightLowerLeg` | `4` | `LeftUpperArm` | `13` | `RightEye` | `22` |
| `LeftFoot` | `5` | `RightUpperArm` | `14` | `Jaw` | `23` |
| `RightFoot` | `6` | `LeftLowerArm` | `15` | `UpperChest` | `54` |
| `Spine` | `7` | `RightLowerArm` | `16` | `LastBone` | `55` |
| `Chest` | `8` | `LeftHand` | `17` | — | — |

---

### `Sx::Unity::Shader` (`ManagedHandle`)

| Method | Description |
| --- | --- |
| Standard `ManagedHandle` constructors, `Raw()`, `Valid()`, `IsAlive()`, `operator bool()`, `operator==`, `AsObject()`, `AsUnityObject()`, `Name()` | Handle interface. |
| `static Shader Find(std::string_view name) noexcept` | Calls `UnityEngine.Shader.Find(string)` (e.g., `"Hidden/Internal-Colored"`, `"GUI/Text Shader"`). |

---

### `Sx::Unity::Material` (`ManagedHandle`)

| Method | Description |
| --- | --- |
| Standard `ManagedHandle` constructors, `Raw()`, `Valid()`, `IsAlive()`, `operator bool()`, `operator==`, `AsObject()`, `AsUnityObject()`, `Name()` | Handle interface. |
| `Shader GetShader() const noexcept` / `void SetShader(Shader shader) const noexcept` | Gets/replaces the material's shader. |
| `void SetColor(std::string_view propName, const Color& color) const noexcept` | Sets shader color property by name. |
| `void SetColor(int32_t propId, const Color& color) const noexcept` | Sets shader color property by integer shader property ID (direct fast call). |
| `void SetColorAny(const Color& color) const noexcept` | Sets **both** URP/HDRP `"_BaseColor"` and Built-in `"_Color"` (falls back to `set_color`). |
| `Color GetColor(std::string_view propName) const noexcept` / `Color GetColor(int32_t propId) const noexcept` | Reads color property (`Color::Clear()` if dead). |
| `void SetFloat(std::string_view propName, float value) const noexcept` / `void SetFloat(int32_t propId, float value) const noexcept` | Sets float property (e.g., `"_ZWrite"`, `"_Cull"`). |
| `float GetFloat(std::string_view propName) const noexcept` | Reads float property. |
| `void SetInt(std::string_view propName, int32_t value) const noexcept` / `void SetInt(int32_t propId, int32_t value) const noexcept` | Sets int property (e.g., `"_ZTest"` = `8` for `Always` wallhack chams; auto-falls back to `SetInteger`). |
| `int32_t GetInt(std::string_view propName) const noexcept` | Reads int property (auto-falls back to `GetInteger`). |
| `bool HasProperty(std::string_view propName) const noexcept` | Checks whether the material's shader declares `propName`. |

---

### `Sx::Unity::Renderer` (Inherits `Component`, `ManagedHandle`)

| Method | Description |
| --- | --- |
| Constructors (`default`, `nullptr_t`, `Il2CppObject*`, `Sx::Object`, `UnityObject`, `Component`), `operator==`, `AsComponent()` | Handle interface. |
| `bool Enabled() const noexcept` / `void SetEnabled(bool enabled) const noexcept` | Toggle mesh visibility. |
| `System::Bounds Bounds() const noexcept` | World-space rendered bounding box. |
| `Sx::Unity::Material SharedMaterial() const noexcept` | Returns shared material asset **without** instancing (modifying affects all objects sharing this material!). |
| `Sx::Unity::Material Material() const noexcept` | Returns per-renderer material instance (Unity clones the material on first access). |
| `void SetMaterial(Sx::Unity::Material mat) const noexcept` | Assigns per-renderer material. |
| `void SetSharedMaterial(Sx::Unity::Material mat) const noexcept` | Assigns shared material. |
| `bool IsVisible() const noexcept` | Returns `Renderer.isVisible` (true if visible to any camera). |

---

### `Sx::Unity::SkinnedMeshRenderer` (Inherits `Renderer`, `ManagedHandle`)

| Method | Description |
| --- | --- |
| Constructors (including from `Renderer`), `operator==`, `AsRenderer()` | Handle interface. |
| `System::Array<Transform> Bones() const noexcept` | Returns managed array of skeleton bone `Transform`s (`SkinnedMeshRenderer.bones`). |
| `Transform RootBone() const noexcept` | Returns root skeleton bone `Transform`. |

---

### `Sx::Unity::Animator` (Inherits `Behaviour`, `ManagedHandle`)

| Method | Description |
| --- | --- |
| Constructors (including from `Component` and `Behaviour`), `operator==`, `AsBehaviour()` | Handle interface. |
| `Transform GetBoneTransform(int32_t humanBodyBone) const noexcept` | Returns the bone `Transform` for a raw `HumanBodyBones` index. |
| `Transform GetBoneTransform(HumanBodyBones bone) const noexcept` | Strongly typed overload forwarding to `GetBoneTransform(static_cast<int32_t>(bone))`. |
| `bool IsHuman() const noexcept` | Returns `true` if the animator's Avatar is humanoid (required for `GetBoneTransform`). |

---

### `Sx::Unity::Texture2D` (`ManagedHandle`)

| Method | Description |
| --- | --- |
| Standard `ManagedHandle` constructors, `Raw()`, `Valid()`, `IsAlive()`, `operator bool()`, `operator==`, `AsObject()`, `AsUnityObject()`, `Name()` | Handle interface. |
| `int32_t Width() const noexcept` / `int32_t Height() const noexcept` | Texture pixel dimensions. |
| `bool IsReadable() const noexcept` | Returns `Texture.isReadable` (whether CPU pixel readback is enabled on the asset). |
| `System::ByteArray EncodeToPNG() const noexcept` | Encodes a **readable** `Texture2D` directly to PNG bytes (uses `ImageConversion.EncodeToPNG` → legacy `Texture2D.EncodeToPNG`). |
| `System::ByteArray ReadBackPNG() const noexcept` | **GPU-safe universal PNG dumper:** allocates a temporary `RenderTexture`, `Graphics.Blit`s the GPU texture into it, reads pixels into an `RGBA32` staging `Texture2D`, encodes to PNG, and deterministically restores `RenderTexture.active` and frees all temporary GPU/Unity objects! Works even on non-readable ASTC/ETC2/DXT/BC7 textures. |

---

### `Sx::System::TypeMapTraits` Specializations

`Rendering.hpp` specializes `Sx::System::TypeMapTraits` for `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, and `Texture2D`.

---

## Real-World C++20 Examples

### 1. Extracting Humanoid Bone Skeleton Positions for ESP

```cpp
#include "./SxIL2CPP_v2/unity.h"
#include <array>

struct SkeletonSnap {
    std::array<Sx::Unity::Vector3, 6> pts{};
    bool valid = false;
};

SkeletonSnap ExtractBasicSkeleton(Sx::Unity::GameObject character) {
    using namespace Sx::Unity;
    SkeletonSnap out{};

    auto animCls = Sx::Image::Find("UnityEngine.AnimationModule").GetClass("UnityEngine", "Animator");
    Animator anim(character.GetComponent(animCls));
    if (!anim || !anim.IsHuman()) {
        return out;
    }

    static constexpr std::array<HumanBodyBones, 6> kBones = {
        HumanBodyBones::Head,
        HumanBodyBones::Neck,
        HumanBodyBones::Chest,
        HumanBodyBones::Hips,
        HumanBodyBones::LeftHand,
        HumanBodyBones::RightHand,
    };

    for (size_t i = 0; i < kBones.size(); ++i) {
        Transform bone = anim.GetBoneTransform(kBones[i]);
        if (!bone) return {};
        out.pts[i] = bone.Position();
    }
    out.valid = true;
    return out;
}
```

### 2. Built-in / URP Wallhack Chams + Non-Readable Asset Texture Rip

```cpp
void ApplyChams(Sx::Unity::GameObject enemy) {
    using namespace Sx::Unity;
    auto shader = Shader::Find("Hidden/Internal-Colored");
    if (!shader) return;

    auto rendCls = Sx::Image::UnityCore().GetClass("UnityEngine", "Renderer");
    for (auto comp : enemy.GetComponentsInChildren(rendCls)) {
        Renderer rend(comp);
        Material mat = rend.Material(); // Clones per-instance material so environment isn't tinted
        if (!mat) continue;

        mat.SetShader(shader);
        mat.SetInt("_ZTest", 8);   // CompareFunction.Always (visible through walls)
        mat.SetInt("_ZWrite", 0);
        mat.SetColorAny(Color{1.0f, 0.15f, 0.15f, 0.85f}); // Works on URP, HDRP, and Built-in
    }
}

void DumpTextureToDisk(Sx::Unity::Texture2D tex, const char* outPath) {
    // Works even if tex.IsReadable() == false (e.g., ASTC on iOS/Android or BC7 on PC)!
    Sx::System::ByteArray png = tex.ReadBackPNG();
    if (png.Valid() && png.Length() > 0) {
        auto span = png.AsSpan();
        // Write span.data(), span.size() to outPath
        (void)outPath;
        (void)span;
    }
}
```

---

## Pitfalls & Best Practices

> [!WARNING]
> **`Renderer::Material()` Allocates a Material Instance; `SharedMaterial()` Mutates Globally**
> Calling `rend.Material()` causes Unity to instantiate a new copy of the material (leaking memory if you never destroy it when creating custom replacements, though fine for per-character chams). Conversely, mutating `rend.SharedMaterial()` changes the color/shader of **every** mesh sharing that material asset (including walls or teammates).

> [!TIP]
> **`Texture2D::ReadBackPNG()` Must Run on the Unity Main Thread**
> `RenderTexture.GetTemporary`, `Graphics.Blit`, and `ReadPixels` execute GPU commands through Unity's main-thread graphics API. Dispatch texture dumps onto the main thread via [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) (or run inside `Lifecycle::OnFrame`), and copy the resulting `ByteArray` bytes to C++ before writing files asynchronously on a background thread.

---

## Cross-References (XRefs)

- **Layer MOC:** [_Unity Engine MOC](_Unity%20Engine%20MOC.md)
- **Base Handles & Types:** [UnityObject & UnityObjectPtr](UnityObject%20&%20UnityObjectPtr.md) · [Engine Facades](Engine%20Facades.md) · [Array & ByteArray](../04%20-%20System%20Types/Array%20&%20ByteArray.md) · [Math Suite](../04%20-%20System%20Types/Math%20Suite.md) · [TypeMap](../04%20-%20System%20Types/TypeMap.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md)
- **ESP Pipeline:** [Screen & CameraProjection](Screen%20&%20CameraProjection.md) · [TripleSnapshot & ObjectCache](TripleSnapshot%20&%20ObjectCache.md) · [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md)
- **Tooling & Live Inspection:** [ObjectInspector](../07%20-%20Dumpers%20Binary%20&%20Tooling/ObjectInspector.md) · [DevBridge](../07%20-%20Dumpers%20Binary%20&%20Tooling/DevBridge.md)
