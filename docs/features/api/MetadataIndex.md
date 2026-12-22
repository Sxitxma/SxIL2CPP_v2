# Sx::MetadataIndex

`Sx::MetadataIndex` is a lazy, compact (`< 4 MiB`) reverse-lookup graph of every class loaded in the IL2CPP runtime. It is mainly used to answer reverse questions instantly — such as finding all subclasses of a base class, every implementer of an interface, or every class that holds a field of a given type — and to speed up `Sx::ClassQuery`.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/MetadataIndex.hpp"`) · Header: `include/SxIL2CPP/API/MetadataIndex.hpp`

## Quick Examples

### 1. Find all subclasses of a base class or implementers of an interface

```cpp
Sx::Class mono   = Sx::Image::UnityCore().GetClass("UnityEngine", "MonoBehaviour");
Sx::Class iDmg   = Sx::Image::AssemblyCSharp().Class("Game.IDamageable");

std::vector<Sx::Class> allScripts  = Sx::MetadataIndex::DerivedClasses(mono, /*transitive=*/true);
std::vector<Sx::Class> damageables = Sx::MetadataIndex::Implementers(iDmg);

SX_LOG_INFO("Index", "MonoBehaviours=%zu, IDamageable=%zu",
            allScripts.size(), damageables.size());
```

### 2. Find every class that stores a field of a given type or nested classes

```cpp
Sx::Class weaponCls = Sx::Image::AssemblyCSharp().Class("Game.Weapon");
Sx::Class playerCls = Sx::Image::AssemblyCSharp().Class("Game.Player");

std::vector<Sx::Class> weaponOwners = Sx::MetadataIndex::ClassesWithFieldOfType(weaponCls);
std::vector<Sx::Class> nestedTypes  = Sx::MetadataIndex::NestedClassesOf(playerCls);

for (const Sx::Class& owner : weaponOwners) {
    SX_LOG_INFO("Index", "Holds Weapon field: %s", owner.FullName().c_str());
}
```

### 3. Prebuild, inspect memory usage, or refresh the index

```cpp
if (!Sx::MetadataIndex::IsBuilt()) {
    Sx::MetadataIndex::EnsureBuilt();
}
SX_LOG_INFO("Index", "Indexed %zu classes using ~%zu KiB",
            Sx::MetadataIndex::ClassCount(),
            Sx::MetadataIndex::ApproxMemoryBytes() / 1024);

// Call Rebuild() if the game dynamically loads new assemblies later
Sx::MetadataIndex::Rebuild();
```

## Key APIs

| API | What it does |
|---|---|
| `EnsureBuilt()` / `IsBuilt()` | Thread-safely builds the index once on demand, or checks if active |
| `Rebuild()` / `Clear()` | Rebuilds the snapshot across all loaded assemblies, or frees all tables |
| `DerivedClasses(parent, transitive = true)` | Returns direct (`false`) or full-tree (`true`) subclasses of `parent` |
| `Implementers(iface)` | Returns all classes implementing `iface` (directly or through base types) |
| `ClassesWithFieldOfType(fieldType)` | Returns all classes with a field referencing `fieldType` (including arrays/generics) |
| `NestedClassesOf(declaring)` | Returns all direct nested classes declared inside `declaring` |
| `AllClasses()` | Returns a zero-copy `std::span<Il2CppClass* const>` of every indexed class |
| `ClassCount()` / `ApproxMemoryBytes()` | Reports total indexed class count and approximate RAM footprint |

## Good to Know

- You do not have to call `EnsureBuilt()` manually — the first reverse query or relational `ClassQuery` builds the index automatically in a thread-safe way.
- `MetadataIndex` registers a shutdown hook and clears itself on `Sx::Shutdown()`; calling `Clear()` manually frees memory immediately if you no longer need queries.
- `AllClasses()` spans remain valid even across `Rebuild()` calls until `Clear()` or `Sx::Shutdown()`.

## See Also

- [Query Builders](Query.md) — Relational `ClassQuery` searches powered by `MetadataIndex`
- [Sx::Domain](Domain.md) — Cross-image `FindClass` and `FindBestClass` queries
- [Sx::Class](Class.md) — Direct hierarchy inspection on a single class
- [CacheRegistry](../core/CacheRegistry.md) — Automatic cleanup of runtime caches on shutdown
- [Back to All Features](../../APIReference.md)
