# Sx::Domain

`Sx::Domain` is a lightweight handle wrapping `Il2CppDomain*`, the root container that holds every managed assembly loaded by the game. It is mainly used to get the active domain, list or open assemblies, and run `Sx::ClassQuery` searches across all loaded images.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Domain.hpp"`) · Header: `include/SxIL2CPP/API/Domain.hpp`

## Quick Examples

### 1. List all loaded assemblies

```cpp
Sx::Domain dom = Sx::Domain::Current();
if (!dom) return;

for (const Sx::Assembly& asmHandle : dom.Assemblies()) {
    Sx::Image img = asmHandle.GetImage();
    SX_LOG_INFO("Domain", "%.*s (%zu classes)",
                (int)asmHandle.Name().size(), asmHandle.Name().data(),
                img.ClassCount());
}
```

### 2. Open an assembly or find an image by name

```cpp
Sx::Domain dom = Sx::Domain::Current();
Sx::Assembly gameAsm = dom.OpenAssembly("Assembly-CSharp");
Sx::Image coreImg    = dom.FindImage("UnityEngine.CoreModule.dll");

if (gameAsm && coreImg) {
    Sx::Class player = gameAsm.GetImage().Class("Game.Player");
    Sx::Class mono   = coreImg.GetClass("UnityEngine", "MonoBehaviour");
}
```

### 3. Search for a class across all loaded images

```cpp
Sx::Domain dom = Sx::Domain::Current();
Sx::ClassQuery q = Sx::ClassQuery{}
    .Inherits("UnityEngine.MonoBehaviour")
    .HasFieldSubsequence({ "Single", "Single", "Boolean" }, 3)
    .PreferMethod(Sx::MethodQuery{}.Returns("Void").ParamCount(1), 2.0f);

Sx::ScoredClassMatch best = dom.FindBestClass(q, /*minScore=*/0.6f, /*minMargin=*/0.15f);
if (best) {
    SX_LOG_INFO("Domain", "Matched %s (score=%.2f)", best.klass.FullName().c_str(), best.score);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Sx::Domain::Current()` | Returns the active root `Il2CppDomain*` handle |
| `Valid()` / `operator bool()` / `Raw()` | Checks if the handle is non-null or returns the raw `Il2CppDomain*` |
| `Assemblies()` | Returns a `std::vector<Sx::Assembly>` of every loaded assembly |
| `OpenAssembly(name)` | Opens a loaded assembly by name (falls back to matching image names) |
| `FindImage(name)` | Finds a loaded `Sx::Image` by name (`".dll"` suffix is optional) |
| `FindClass(q)` / `FindClasses(q)` | Runs a `ClassQuery` across all images and returns the first/unique or all matches |
| `FindBestClass(q, minScore, minMargin)` | Scores all matching classes across images and returns the top `ScoredClassMatch` |

## Good to Know

- Call `Sx::Init()` (or wait for `Sx::InitAsync()` to succeed) before calling `Domain::Current()`, otherwise it returns an invalid handle.
- Cross-image `FindClass`, `FindClasses`, and `FindBestClass` automatically use `Sx::MetadataIndex` on the current domain for fast candidate lookup.
- If you already know which assembly holds your class, `Sx::Image::AssemblyCSharp()` or `Sx::Image::Find(...)` is shorter and cached.

## See Also

- [Sx::Assembly](Assembly.md) — Handle for a single loaded assembly
- [Sx::Image](Image.md) — Fast cached assembly image lookup and class enumeration
- [Query Builders](Query.md) — Structural and fuzzy `ClassQuery` builder
- [Sx::MetadataIndex](MetadataIndex.md) — Reverse class graph that speeds up domain queries
- [Initializer](../core/Initializer.md) — Starting up and shutting down the IL2CPP bridge
- [Back to All Features](../../APIReference.md)
