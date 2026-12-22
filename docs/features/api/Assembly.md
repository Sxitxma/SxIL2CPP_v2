# Sx::Assembly

`Sx::Assembly` is a lightweight handle wrapping `const Il2CppAssembly*`, representing one loaded managed `.NET` assembly inside the game's domain. It is mainly used to read assembly names when walking `Sx::Domain::Assemblies()` and to unwrap the underlying `Sx::Image`.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Assembly.hpp"`) · Header: `include/SxIL2CPP/API/Assembly.hpp`

## Quick Examples

### 1. Open an assembly and read classes from its image

```cpp
Sx::Assembly gameAsm = Sx::Domain::Current().OpenAssembly("Assembly-CSharp");
if (!gameAsm) return;

Sx::Image img = gameAsm.GetImage();
Sx::Class player = img.GetClass("Game", "Player");
if (player) {
    SX_LOG_INFO("Assembly", "Loaded %s from %.*s",
                player.FullName().c_str(),
                (int)gameAsm.Name().size(), gameAsm.Name().data());
}
```

### 2. Scan all loaded assemblies for a matching prefix

```cpp
Sx::Domain dom = Sx::Domain::Current();
for (const Sx::Assembly& asmHandle : dom.Assemblies()) {
    std::string_view name = asmHandle.Name();
    if (!name.starts_with("UnityEngine.")) continue;

    Sx::Image img = asmHandle.GetImage();
    SX_LOG_INFO("Assembly", "%.*s -> %zu classes",
                (int)name.size(), name.data(), img.ClassCount());
}
```

### 3. Navigate back from an image to its parent assembly

```cpp
Sx::Image img = Sx::Image::AssemblyCSharp();
Sx::Assembly owner = img.GetAssembly();
if (owner) {
    SX_LOG_INFO("Assembly", "Raw=%p Name=%.*s",
                (const void*)owner.Raw(),
                (int)owner.Name().size(), owner.Name().data());
}
```

## Key APIs

| API | What it does |
|---|---|
| `Valid()` / `operator bool()` | Returns `true` if the underlying `const Il2CppAssembly*` is non-null |
| `Raw()` | Returns the raw `const Il2CppAssembly*` pointer |
| `GetImage()` | Returns the `Sx::Image` metadata table owned by this assembly |
| `Name()` | Returns the assembly's image name as a `std::string_view` |
| `operator==` | Compares two `Sx::Assembly` handles by their raw pointer |

## Good to Know

- `Sx::Assembly` is a pointer-sized value handle valid until `Sx::Shutdown()`; passing and storing it by value has zero overhead.
- `Name()` reads from `GetImage().Name()` and safely returns an empty `std::string_view` if the handle is invalid.
- When you already know the assembly name (such as `"Assembly-CSharp.dll"`), calling `Sx::Image::Find()` or `Sx::Image::AssemblyCSharp()` directly is shorter and cached.

## See Also

- [Sx::Domain](Domain.md) — Enumerate or open loaded assemblies
- [Sx::Image](Image.md) — Look up and iterate classes inside an assembly
- [Sx::Class](Class.md) — Inspect types loaded from an assembly image
- [Back to All Features](../../APIReference.md)
