# Rendering, Bones & Textures

`Rendering.hpp` wraps Unity's rendering and animation types: `Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator` (with `HumanBodyBones`), and `Texture2D`. Use it to tint materials across URP/HDRP/Built-in pipelines, read character skeleton bones, and export GPU textures to PNG.

```cpp
#include <SxIL2CPP/Unity/Rendering.hpp> // or #include "unity.h"
```

Header: `include/SxIL2CPP/Unity/Rendering.hpp`

## Quick Examples

### 1. Tint a Renderer's material across any Unity render pipeline

```cpp
#include <SxIL2CPP/Unity/Rendering.hpp>

using namespace Sx::Unity;

if (Component comp = enemy.GetComponentByName("Renderer")) {
    Renderer rend(comp);
    if (Material mat = rend.Material()) {
        mat.SetColorAny(Color::Red()); // sets both "_BaseColor" (URP/HDRP) and "_Color"
        if (Shader sh = Shader::Find("Hidden/Internal-Colored")) {
            mat.SetShader(sh);
        }
    }
}
```

### 2. Read humanoid skeleton bones from `Animator` or `SkinnedMeshRenderer`

```cpp
using namespace Sx::Unity;

if (Component comp = enemy.GetComponentByName("Animator")) {
    Animator anim(comp);
    if (anim.IsHuman()) {
        Transform head = anim.GetBoneTransform(HumanBodyBones::Head);
        if (head) {
            Vector3 headPos = head.Position();
        }
    }
}
```

### 3. Export any `Texture2D` to PNG bytes (even non-readable textures)

```cpp
using namespace Sx::Unity;

if (texture.IsAlive()) {
    // ReadBackPNG() works even when texture.IsReadable() is false:
    Sx::System::ByteArray png = texture.ReadBackPNG();
    std::span<uint8_t> bytes = png.AsSpan();
}
```

## Key APIs

| API | What it does |
| --- | --- |
| `Shader::Find(name)` | Finds a loaded `UnityEngine.Shader` by name. |
| `Material::GetShader()` / `SetShader(shader)` | Gets or replaces the shader used by a material. |
| `Material::SetColorAny(color)` | Writes both `_BaseColor` (URP/HDRP) and `_Color` (Built-in) properties. |
| `Material::SetColor/GetColor`, `SetFloat/GetFloat`, `SetInt/GetInt`, `HasProperty` | Reads or edits shader properties by name or property ID. |
| `Renderer::Enabled()` / `SetEnabled(bool)` / `Bounds()` / `IsVisible()` | Checks or toggles rendering and reads world-space bounds. |
| `Renderer::Material()` / `SharedMaterial()` / `SetMaterial(m)` | Accesses or replaces the object's instanced or shared `Material`. |
| `SkinnedMeshRenderer::Bones()` / `RootBone()` | Returns the `Array<Transform>` bone array or root bone `Transform`. |
| `Animator::GetBoneTransform(HumanBodyBones)` / `IsHuman()` | Gets a standard humanoid bone `Transform` (`Hips`, `Spine`, `Head`, etc.). |
| `Texture2D::Width()` / `Height()` / `IsReadable()` | Inspects texture dimensions and CPU readability. |
| `Texture2D::EncodeToPNG()` / `ReadBackPNG()` | Encodes a readable texture—or copies any GPU/compressed texture via `RenderTexture`—to PNG. |

## Good to Know

- `Renderer::Material()` creates a cloned material instance in Unity; use `Renderer::SharedMaterial()` when you only need to inspect properties without allocating.
- `Texture2D::ReadBackPNG()` uses `RenderTexture.GetTemporary`, `Graphics.Blit`, and `ReadPixels`, then restores `RenderTexture.active`; always call it on the Unity main thread.
- All handles (`Shader`, `Material`, `Renderer`, `SkinnedMeshRenderer`, `Animator`, `Texture2D`) check `IsAlive()` in `operator bool()`.

## See Also

- [Engine](Engine.md) — `Transform`, `Component`, `Behaviour`, and `GameObject`
- [Screen](Screen.md) — Projecting `Renderer::Bounds()` and bone positions onto the screen
- [Math](../system/Math.md) — `Color`, `Bounds`, and `Vector3`
- [Back to All Features](../../APIReference.md)
