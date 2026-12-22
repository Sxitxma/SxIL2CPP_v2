# Sx::Image

`Sx::Image` is a lightweight handle wrapping `const Il2CppImage*`, representing the class metadata table for one loaded `.dll` assembly. It is mainly used to look up classes by name, loop through every class in an assembly, and run `Sx::ClassQuery` searches scoped to a single DLL.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Image.hpp"`) · Header: `include/SxIL2CPP/API/Image.hpp`

## Quick Examples

### 1. Look up classes with built-in shortcuts and nested syntax

```cpp
Sx::Image game = Sx::Image::AssemblyCSharp();
Sx::Image core = Sx::Image::UnityCore();

Sx::Class player = game.GetClass("Game", "Player");      // Exact namespace + name
Sx::Class stats  = game.Class("Game.Player+Stats");      // Supports '.', '/', or '+'
Sx::Class mono   = core.Class("UnityEngine.MonoBehaviour");
Sx::Image combat = Sx::Image::Find("MyGame.Combat");     // ".dll" suffix is optional
```

### 2. Loop through classes in an image (with early exit)

```cpp
Sx::Image game = Sx::Image::AssemblyCSharp();
Sx::Class found{};

game.ForEachClass([&](Sx::Class cls) -> bool {
    if (cls.Name() == "InventoryManager") {
        found = cls;
        return false; // Returning false stops iteration immediately
    }
    return true;
});
```

### 3. Run a `ClassQuery` inside one assembly

```cpp
Sx::Image game = Sx::Image::AssemblyCSharp();
Sx::ClassQuery q = Sx::ClassQuery{}
    .IsEnum(true)
    .HasEnumValues({ 0, 1, 2, 4 });

std::vector<Sx::Class> matches = game.FindClasses(q);
SX_LOG_INFO("Image", "Found %zu matching enums in %.*s",
            matches.size(), (int)game.Name().size(), game.Name().data());
```

## Key APIs

| API | What it does |
|---|---|
| `Image::Find(name)` / `Image::All()` | Finds one loaded image by name (cached) or returns all loaded images |
| `Image::AssemblyCSharp()` / `UnityCore()` / `Corlib()` | Cached shortcuts for `Assembly-CSharp.dll`, `UnityEngine.CoreModule.dll`, and `mscorlib.dll` |
| `Name()` / `FileName()` / `GetAssembly()` | Gets the image name, file name, or owning `Sx::Assembly` |
| `GetClass(ns, name)` | Direct IL2CPP lookup by exact namespace and class name |
| `Class(fullName)` | Cached lookup for `"Name"`, `"Namespace.Name"`, and nested `"Outer+Inner"` / `"Outer/Inner"` / `"Outer.Inner"` |
| `ClassCount()` / `ClassAt(index)` | Gets the number of classes in the image and reads one by index |
| `ForEachClass(cb)` | Iterates every valid class; stops early if `cb` returns `bool` (`false`) |
| `FindClass(query)` / `FindClasses(query)` | Runs a `Sx::ClassQuery` over all classes in this image |

## Good to Know

- `Image::Find(name)` ignores whether you include `".dll"` and falls back to case-insensitive matching; resolved images and `Class(fullName)` lookups are cached and cleared on `Sx::Shutdown()`.
- `ClassAt(index)` checks bounds safely and returns an invalid `Sx::Class` if `index >= ClassCount()`.
- `FindClass(query)` respects `query.Unique()` — if `Unique()` is enabled and more than one class matches, it returns an invalid handle.

## See Also

- [Sx::Domain](Domain.md) — Root domain access and cross-image queries
- [Sx::Assembly](Assembly.md) — Loaded assembly handle paired with `Sx::Image`
- [Sx::Class](Class.md) — Inspecting fields, methods, properties, and events on a class
- [Query Builders](Query.md) — Structural and fuzzy class searches
- [Back to All Features](../../APIReference.md)
