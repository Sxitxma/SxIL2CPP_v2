# Sx::Class

`Sx::Class` is a lightweight handle wrapping `Il2CppClass*`, representing a managed C# class, struct, interface, or enum. It is mainly used to look up fields, methods, properties, and events, check type relationships, instantiate objects, and inflate generic classes.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Class.hpp"`) · Header: `include/SxIL2CPP/API/Class.hpp`

## Quick Examples

### 1. Look up fields, methods, properties, and events

```cpp
Sx::Class player = Sx::Image::AssemblyCSharp().Class("Game.Player");
if (!player) return;

Sx::Field    hp    = player.Field("health");         // Searches base classes too
Sx::Method   hit   = player.Method("TakeDamage", 1); // Exact arg count = 1
Sx::Property speed = player.Property("MoveSpeed");
Sx::Event    died  = player.Event("OnDeath");
```

### 2. Check inheritance and create a new managed object

```cpp
Sx::Class mono   = Sx::Image::UnityCore().GetClass("UnityEngine", "MonoBehaviour");
Sx::Class config = Sx::Image::AssemblyCSharp().Class("Game.MatchConfig");

if (config && !config.IsSubclassOf(mono)) {
    Sx::Exception exc{};
    Sx::Object obj = config.Instantiate(/*callCtor=*/true, exc);
    if (!obj && exc) {
        SX_LOG_WARN("Class", "Ctor threw: %s", exc.Message().c_str());
    }
}
```

### 3. Inflate an open generic class (`List<int>`)

```cpp
Sx::Class typeArgs[] = { Sx::Class::WellKnown::Int32() };
Sx::Class intListCls = Sx::Class::WellKnown::List().Inflate(typeArgs);

if (intListCls && intListCls.IsInflated()) {
    Sx::Object listObj = intListCls.Instantiate(/*callCtor=*/true);
}
```

## Key APIs

| API | What it does |
|---|---|
| `Name()` / `Namespace()` / `FullName()` | Returns short name, namespace, or full nested name |
| `Parent()` / `Parents()` / `DeclaringType()` / `GetImage()` | Navigates base classes, outer declaring class, and owning `Sx::Image` |
| `Interfaces()` / `NestedClasses()` / `NestedClass(name)` | Lists implemented interfaces and nested classes |
| `IsAssignableFrom(other)` / `IsSubclassOf(base, checkIfaces)` / `Implements(iface)` | Checks runtime inheritance and interface implementation |
| `IsValueType()` / `IsEnum()` / `IsInterface()` / `IsAbstract()` / `IsGeneric()` / `IsInflated()` | Type-kind checks |
| `Field(name, includeInherited)` / `Field(index)` / `FieldByOffset(off, isStatic)` / `FindField(q)` | Looks up fields by name, index, byte offset, or `FieldQuery` |
| `Method(name, argCount, includeInherited)` / `Method(index)` / `FindMethod(q)` | Looks up methods by name/arity, index, or `MethodQuery` |
| `Property(name, includeInherited)` / `Event(name, includeInherited)` | Looks up properties and events (walks parents by default) |
| `FieldsSpan()` / `MethodsSpan()` / `Fields()` / `Methods()` / `Properties()` / `Events()` | Zero-copy cached spans or vector lists of class members |
| `FieldByPattern(pat)` / `MethodByPattern(pat, additionalIndex)` / `FieldPattern()` | Obfuscation-safe pattern lookup matching `Sx::Dumper` |
| `Instantiate(callCtor [, outException])` / `Inflate(typeArgs)` | Allocates/initializes a managed object or closes a generic class |
| `GetType()` / `InstanceSize()` / `ElementClass()` / `StaticFieldData()` / `EnsureStaticInit()` | Gets `Sx::Type`, layout size, element class, or static storage |
| `Class::WellKnown::*` | 24 cached BCL classes (`Void`, `Int32`, `Single`, `String`, `Object`, `List`, `Dictionary`, etc.) |

## Good to Know

- `Field(name)`, `Method(name)`, `Property(name)`, and `Event(name)` search parent classes by default (`includeInherited = true`); pass `false` to inspect only this class.
- `Method(name)` defaults to `argCount = -1` (matches the first overload with any parameter count); pass the exact count when a C# method is overloaded.
- `FieldsSpan()` and `MethodsSpan()` are backed by a lock-free cache that stays valid until `Sx::Shutdown()` — prefer them in tight loops to avoid allocations.

## See Also

- [Sx::Image](Image.md) — Resolving classes from loaded assemblies
- [Sx::Type](Type.md) — Inspecting `Il2CppType*` details and type kinds
- [Sx::Field](Field.md) — Reading and writing instance or static fields
- [Sx::Method](Method.md) — Calling and inspecting managed methods
- [Sx::Object](Object.md) — Working with live managed instances
- [Back to All Features](../../APIReference.md)
