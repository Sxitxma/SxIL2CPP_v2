# Sx::Method

`Sx::Method` is a lightweight handle wrapping `const MethodInfo*`, representing a compiled managed method. It is mainly used to call instance or static C# methods (fast direct calls or exception-safe runtime invokes), inflate generic methods, and get native function pointers for hooking.

Include: `#include "./SxIL2CPP_v2/api.h"` (or `#include "./SxIL2CPP_v2/include/SxIL2CPP/API/Method.hpp"`) · Header: `include/SxIL2CPP/API/Method.hpp`

## Quick Examples

### 1. Call an instance method (direct fast call vs. exception-safe call)

```cpp
Sx::Class  playerCls  = Sx::Image::AssemblyCSharp().Class("Game.Player");
Sx::Method takeDamage = playerCls.Method("TakeDamage", 1);

// Fast direct native call (pass `this` as the first argument)
takeDamage.Invoke<void>(playerObj, 25.0f);

// Exception-safe managed call via il2cpp_runtime_invoke
auto res = takeDamage.TryRuntimeInvoke<void>(playerObj, 25.0f);
if (res.HasException()) {
    SX_LOG_WARN("Combat", "TakeDamage threw: %s", res.Exception().Message().c_str());
}

// C# `ref` / `out` ByRef parameters work with C++ references (`T&`, `Sx::String&`, `Sx::Object&`)
Sx::Method tryGetTag = playerCls.Method("TryGetTag", 1);
Sx::String outTag{};
if (tryGetTag.Invoke<bool>(playerObj, outTag) && outTag) {
    SX_LOG_INFO("Player", "Tag: %s", outTag.ToUtf8().c_str());
}
```

### 2. Call a static method and inflate a generic method

```cpp
Sx::Class  camCls  = Sx::Image::UnityCore().GetClass("UnityEngine", "Camera");
Sx::Method getMain = camCls.Method("get_main", 0);

// Static direct call: pass only managed params (Unity <2021.2 dummy `this` is automatic)
Sx::Object mainCam = getMain.Invoke<Sx::Object>();

// Static RuntimeInvoke: pass nullptr for instance
auto staticRes = getMain.TryRuntimeInvoke<Sx::Object>(nullptr);

// Inflate a generic method: GameObject.GetComponent<T>()
Sx::Class  typeArgs[] = { playerCls };
Sx::Method getCompT   = gameObjCls.Method("GetComponent", 0).Inflate(typeArgs);
Sx::Object comp       = getCompT.RuntimeInvoke<Sx::Object>(gameObj);
```

### 3. Get the raw native function pointer, VA, and RVA for direct calls or hooks

```cpp
Sx::Method update = playerCls.Method("Update", 0);
if (update && update.MethodPointer()) {
    SX_LOG_INFO("Method", "%s -> VA=0x%llx RVA=0x%llx",
                update.Dump().c_str(),
                (unsigned long long)update.VA(),
                (unsigned long long)update.RVA());

    // Direct native function pointer (trailing const MethodInfo* is part of IL2CPP ABI)
    using UpdateFn = void (*)(Il2CppObject*, const MethodInfo*);
    auto rawFn = reinterpret_cast<UpdateFn>(update.MethodPointer());
    rawFn(playerObj.Raw(), update.Raw());
}
```

## Key APIs

| API | What it does |
|---|---|
| `Name()` / `DeclaringClass()` / `GetClass()` / `ReturnType()` | Gets method name, owner `Sx::Class`, and return `Sx::Type` |
| `ParamCount()` / `ParamType(i)` / `ParamName(i)` | Inspects parameter count, types, and names |
| `IsStatic()` / `IsVirtual()` / `IsAbstract()` / `IsGeneric()` / `IsInflated()` | Checks method modifiers and generic status |
| `MethodPointer()` / `VA()` / `RVA()` | Gets the compiled native function pointer, PAC-stripped VA, or module RVA |
| `Invoke<R>(args...)` | Fast zero-boxing direct call via `MethodPointer()` (supports C# `ref`/`out` `ByRef` args via `T&`) |
| `TryRuntimeInvoke<R>(instance, args...)` / `RuntimeInvoke<R>(instance, args...)` | Managed call via `il2cpp_runtime_invoke` (catches C# exceptions; supports `ByRef` args & `Nullable<T>` returns) |
| `Inflate(typeArgs)` | Closes a generic method with `Sx::Class` type arguments (cached) |
| `AccessName()` / `Pattern()` / `Dump()` | Formats modifiers, obfuscation-safe pattern, or readable signature |
| `ReflectionObject()` / `Method::FromReflection(refl)` | Converts between `Sx::Method` and `System.Reflection.MethodInfo` |

## Good to Know

- For `Invoke<R>(...)`, pass the object (`this`) first on **instance** methods and omit `this` on **static** methods; for `TryRuntimeInvoke` / `RuntimeInvoke`, always pass `nullptr` as `instance` for static methods.
- `Invoke<R>` calls `MethodPointer()` directly with zero boxing, so it skips virtual dispatch and does not catch C# exceptions — use `TryRuntimeInvoke` for virtual overrides or methods that can throw.
- Calling `Invoke<R>` with the wrong C++ parameter or return types will crash; check `ParamCount()` / `Dump()` or enable `SX_DEBUG_CHECKS` with `Sx::MirrorMethod` / `Sx::BoundMethod`.

## See Also

- [Sx::Exception](Exception.md) — Handling `InvokeResult<R>` and C# exceptions
- [Sx::Class](Class.md) — Looking up methods by name, arity, or pattern
- [Sx::Mirror](Mirror.md) — Typed cached method wrappers with automatic virtual dispatch
- [Hook](../hooking/Hook.md) — Installing native detours on resolved `MethodPointer()` targets
- [Back to All Features](../../APIReference.md)
