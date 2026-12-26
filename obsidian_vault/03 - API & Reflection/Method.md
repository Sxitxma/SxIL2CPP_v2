---
title: Method
tags:
  - api
  - reflection
  - method
  - invoke
  - hooking
  - il2cpp
aliases:
  - Sx::Method
  - MethodInfo
layer: api
header: include/SxIL2CPP/API/Method.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Method`

## Plain-English Overview

`Sx::Method` wraps IL2CPP's `const MethodInfo*`, bridging metadata reflection, native code invocation, exception-safe VM invocation, generic method inflation, and hooking address resolution.

It provides **two distinct invocation modes** so you can pick the exact speed/safety trade-off needed at every call site:
1. **`Invoke<R>(args...)`** — **Direct zero-boxing native function-pointer call** through `MethodInfo::methodPointer`. Automatically appends the hidden trailing `const MethodInfo*` parameter required by IL2CPP's calling convention, automatically prepends a dummy `nullptr` `this` pointer for static methods on Unity `< 2021.2` (`Layout().staticMethodHasDummyThis`), marshals C++ strings into call-scoped GC-rooted `Il2CppString*` temporaries (`Detail::MarshalScope`), and unwraps `ManagedHandle` / `std::string` return values.
2. **`TryRuntimeInvoke<R>(instance, args...)` / `RuntimeInvoke<R>(instance, args...)`** — **Managed invocation through `il2cpp_runtime_invoke`**. Handles virtual dispatch, boxing/unboxing, and catches managed C# exceptions cleanly into `Sx::InvokeResult<R>` (see [Exception](Exception.md)) instead of aborting the process.

For hooking and binary analysis, `Method::MethodPointer()`, `Method::VA()` (automatically PAC-stripped via `SX_STRIP_PAC` on ARM64e/iOS!), and `Method::RVA()` give exact native targets for [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md), [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md), and [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md).

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Method.hpp"  // Direct header (also includes Exception.hpp, Field.hpp, Marshal.hpp, RuntimeLayout.hpp)
#include "./SxIL2CPP_v2/api.h"              // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"          // Full library umbrella
```

| Property | Value |
| --- | --- |
| **Namespace** | `Sx` |
| **Wrapped Pointer** | `const MethodInfo*` |
| **Layout** | `sizeof(Sx::Method) == sizeof(void*)`, trivially copyable, `constexpr`-constructible |
| **Inherits `ManagedHandleTag`?** | **No** — wraps an immortal IL2CPP VM `const MethodInfo*` |
| **Caching & Teardown** | `Method::Inflate` caches closed generic methods in a `std::shared_mutex` map (`g_methodInflateCache`), cleared automatically on `Sx::Shutdown()` via [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md). |

---

## Complete Function & Method Reference

### Construction, Validity & Comparison

| Signature | Description |
| --- | --- |
| `constexpr Method() noexcept = default` | Constructs an invalid/null `Method` handle. |
| `constexpr explicit Method(const MethodInfo* raw) noexcept` | Wraps a raw `const MethodInfo*`. |
| `[[nodiscard]] constexpr const MethodInfo* Raw() const noexcept` | Returns the underlying `const MethodInfo*`. |
| `[[nodiscard]] constexpr bool Valid() const noexcept` | Returns `true` iff `Raw() != nullptr`. |
| `[[nodiscard]] constexpr explicit operator bool() const noexcept` | Equivalent to `Valid()`. |
| `[[nodiscard]] constexpr bool operator==(const Method&) const noexcept = default` | Pointer equality comparison. |

### Metadata & Signature Inspection

| Signature | Description |
| --- | --- |
| `[[nodiscard]] std::string_view Name() const noexcept` | Method name (`il2cpp_method_get_name`), e.g. `"Update"`, `".ctor"`, `"get_Health"`. Zero-copy view. |
| `[[nodiscard]] Sx::Class DeclaringClass() const noexcept` | Declaring [Class](Class.md) (`il2cpp_method_get_declaring_type`, fallback to `GetClass()`). |
| `[[nodiscard]] Sx::Class GetClass() const noexcept` | Class owning this `MethodInfo*` (`il2cpp_method_get_class`, fallback to `il2cpp_method_get_declaring_type`). |
| `[[nodiscard]] Sx::Type ReturnType() const noexcept` | Return [Type](Type.md) (`il2cpp_method_get_return_type`). |
| `[[nodiscard]] uint32_t ParamCount() const noexcept` | Number of explicit C# parameters (excludes hidden `this` and trailing `MethodInfo*`). |
| `[[nodiscard]] Sx::Type ParamType(uint32_t index) const noexcept` | Bounds-checked parameter [Type](Type.md) (`il2cpp_method_get_param`). |
| `[[nodiscard]] std::string_view ParamName(uint32_t index) const noexcept` | Bounds-checked parameter name (`il2cpp_method_get_param_name`). Note: IL2CPP may strip parameter names in release builds, returning empty views. |
| `[[nodiscard]] uint32_t Flags() const noexcept` | ECMA-335 `MethodAttributes` bitmask (`Sx::MethodAttr::*` in [Types & Handles](../02%20-%20Platform%20&%20Core/Types%20&%20Handles.md)). |
| `[[nodiscard]] uint32_t ImplFlags() const noexcept` | ECMA-335 `MethodImplAttributes` bitmask (second out-param of `il2cpp_method_get_flags`). |
| `[[nodiscard]] bool IsStatic() const noexcept` | `!il2cpp_method_is_instance(raw_)` (fallback to `(Flags() & MethodAttr::Static) != 0`). |
| `[[nodiscard]] bool IsVirtual() const noexcept` | `(Flags() & MethodAttr::Virtual) != 0`. |
| `[[nodiscard]] bool IsAbstract() const noexcept` | `(Flags() & MethodAttr::Abstract) != 0`. |
| `[[nodiscard]] bool IsGeneric() const noexcept` | `il2cpp_method_is_generic(raw_)` (`true` for open generic method definitions like `GetComponent<T>`). |
| `[[nodiscard]] bool IsInflated() const noexcept` | `il2cpp_method_is_inflated(raw_)` (`true` for closed generic instantiations like `GetComponent<Camera>`). |

### Native Addresses & Formatting

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Il2CppMethodPointer MethodPointer() const noexcept` | Reads `MethodInfo::methodPointer` directly from offset `0` of `raw_` via `std::memcpy` + `SX_SIGN_PAC_FN` (universal invariant across Unity 5.x through Unity 6). Returns `nullptr` for abstract/stripped/uncompiled methods. |
| `[[nodiscard]] uintptr_t VA() const noexcept` | Returns `reinterpret_cast<uintptr_t>(SX_STRIP_PAC(MethodPointer()))` — strips ARM64e Pointer Authentication bits on iOS so the address is directly usable for disassembly, hooks, and RVA subtraction. |
| `[[nodiscard]] uintptr_t RVA() const noexcept` | Computes `VA() - Sx::ModuleBase()` (relative offset inside `GameAssembly.dll` / `libil2cpp.so` / `UnityFramework`). Returns `0` if `VA() == 0` or below `ModuleBase()`. |
| `[[nodiscard]] std::string AccessName() const` | Formats C# modifiers (`public`, `private`, `protected`, `internal`, `protected internal`, `static`, `abstract`, `sealed override`, `virtual`, `override`, `extern`). |
| `[[nodiscard]] std::string Pattern() const` | Formats `"{<AccessName>, <ReturnType::PatternFullName>, <Name>, {<Param0>, <Param1>, ...}}"` (AdvancedDumper pattern parity). |
| `[[nodiscard]] std::string Dump() const` | Fast metadata-only C# signature string (zero reflection calls): `"<AccessName> <RetFullName> <Name>(<Param0Type> <Param0Name>, ...)"`. |

### Reflection Conversion

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Sx::Object ReflectionObject() const noexcept` | Converts `MethodInfo*` into a managed `System.Reflection.MethodInfo` (`Il2CppReflectionMethod*` wrapped as [Object](Object.md)) via `il2cpp_method_get_object`. |
| `[[nodiscard]] static Method FromReflection(Il2CppReflectionMethod* reflectionMethod) noexcept` | Recovers a `Method` handle from a managed `Il2CppReflectionMethod*` via `il2cpp_method_get_from_reflection`. |

### Invocation (`Invoke`, `TryRuntimeInvoke`, `RuntimeInvoke`)

| Signature | Behavior, Marshaling & Calling Convention |
| --- | --- |
| `template <typename R, typename... Args> R Invoke(Args&&... args) const` | **Direct native call** via `MethodPointer()`.<br>• For **instance methods**, pass `instance` (`Sx::Object`, `ManagedHandle`, `GcRoot`, or raw `Il2CppObject*`) as the **first** argument in `args...`.<br>• For **static methods**, pass only the C# arguments — if `IsStatic() && Layout().staticMethodHasDummyThis && sizeof...(Args) == ParamCount()`, `Invoke` automatically prepends `nullptr` as the dummy `this` argument!<br>• Stages C++ `ByRef` (`T&`, mutable `ManagedHandle&`) parameters and writes back mutated handles on return.<br>• Always appends `raw_` (`const MethodInfo*`) as the final argument.<br>• Automatically roots temporary `std::string` / `const char*` arguments in `Detail::MarshalScope<kStrCount>`.<br>• Returns `R{}` (or void) if `MethodPointer() == nullptr`. **Does NOT catch C# exceptions or perform virtual override dispatch!** |
| `template <typename R, typename Obj, typename... Args> [[nodiscard]] InvokeResult<R> TryRuntimeInvoke(const Obj& instance, Args&&... args) const` | **Safe managed call** via `il2cpp_runtime_invoke` (guarded by `SX_TRY`/`SX_CATCH_ALL`). Pass `nullptr` for `instance` on static methods.<br>• Marshals all args (`ManagedHandle`, `GcRoot`, C/C++ strings via `MarshalScope`, value types via `&arg`, and `ParamType(i).IsByRef()` `ManagedHandle&`, `std::string&`, and `in string` string-like args via `Il2CppObject**` / `Il2CppString**` staging + explicit `Commit()` invoked only when `invoked && exc == nullptr`).<br>• Captures any thrown managed exception in `InvokeResult<R>::Exception()` ([Exception](Exception.md)).<br>• Unwraps `ManagedHandle`, `std::string`, `Nullable<T>`, raw VM pointers, or size-validated value types via `il2cpp_object_unbox` + `std::memcpy`. |
| `template <typename R, typename Obj, typename... Args> R RuntimeInvoke(const Obj& instance, Args&&... args) const` | Convenience wrapper over `TryRuntimeInvoke<R>`: returns `res.Value()` on success or `R{}` on failure/exception. |

### Generic Method Inflation

| Signature | Description |
| --- | --- |
| `[[nodiscard]] Method Inflate(std::span<const Sx::Class> typeArgs) const` | Thread-safe cached inflation of an open generic method (e.g., `GameObject::GetComponent<T>`). Runs `MethodInfo.MakeGenericMethod(System.Type[])` **outside** the cache lock (writing array elements with `GcWriteField`), recovers the inflated `const MethodInfo*` via `il2cpp_method_get_from_reflection`, and caches it until `Sx::Shutdown()`. Returns `*this` if `typeArgs.empty()`. |

---

## Real-World Game RE & Modding Examples

### 1. Comparing Direct `Invoke` vs Exception-Safe `TryRuntimeInvoke`

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <cstdio>

void CallDamageMethods(Sx::Object playerObj) {
    Sx::Class cls = playerObj.GetClass();

    // 1. Direct zero-boxing call (instance method: pass playerObj as first arg!)
    Sx::Method getHp = cls.Method("GetHealth", 0);
    float hp = getHp.Invoke<float>(playerObj);

    // 2. Direct static call (Unity <2021.2 dummy `this` is injected automatically!)
    Sx::Method calcArmor = cls.Method("ComputeMitigation", 2);
    float dmg = calcArmor.Invoke<float>(50.0f, 0.25f);

    // 3. Exception-safe managed call when target method might throw NullReferenceException
    Sx::Method applyDmg = cls.Method("TakeDamage", 2);
    auto res = applyDmg.TryRuntimeInvoke<bool>(playerObj, dmg, "Headshot");
    if (!res.Ok()) {
        if (res.HasException()) {
            std::printf("TakeDamage threw: %s\n", res.Exception().Format().c_str());
        }
    }
}
```

### 2. Inflating a Generic Method (`Component.GetComponent<T>`)

```cpp
#include "./SxIL2CPP_v2/api.h"
#include <array>

Sx::Object GetComponentTyped(Sx::Object go, Sx::Class compClass) {
    Sx::Class goClass = Sx::Image::UnityCore().GetClass("UnityEngine", "GameObject");
    // Find generic 0-arg GetComponent<T>()
    Sx::Method openGetComp = goClass.FindMethod(
        Sx::MethodQuery{}.Name("GetComponent").ParamCount(0).IsStatic(false));
    if (!openGetComp || !openGetComp.IsGeneric()) return {};

    const std::array<Sx::Class, 1> args = { compClass };
    Sx::Method closed = openGetComp.Inflate(args);
    return closed ? closed.RuntimeInvoke<Sx::Object>(go) : Sx::Object{};
}
```

### 3. Hooking an Obfuscated Method Using `VA()` and `RVA()`

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <cstdio>

void LogAndHookTarget(Sx::Class playerCls) {
    Sx::Method shoot = playerCls.FindMethod(
        Sx::MethodQuery{}
            .Returns("System.Void")
            .Params({"UnityEngine.Vector3", "UnityEngine.Vector3", "System.Single"})
            .IsStatic(false));
    if (!shoot) return;

    std::printf("Shoot target: VA=0x%llx RVA=0x%llx sig=%s\n",
                static_cast<unsigned long long>(shoot.VA()),
                static_cast<unsigned long long>(shoot.RVA()),
                shoot.Dump().c_str());
    // Ready to pass shoot.MethodPointer() / shoot.VA() into Sx::Hook or Sx::Hook::SmartRouter!
}
```

---

## Gotchas & Best Practices

> [!CAUTION]
> **`Method::Invoke` Does NOT Perform Virtual Override Dispatch!**
> Calling `baseMethod.Invoke<R>(derivedObj, ...)` jumps straight to `baseMethod`'s `methodPointer` — bypassing any override in `derivedObj`'s concrete subclass! For virtual methods, either:
> - Use `Method::TryRuntimeInvoke` / `RuntimeInvoke`, **or**
> - Use [`MirrorMethod<Sig>::CallDirect`](Mirror.md), which automatically checks `kFlagVirtual` and resolves the override via `il2cpp_object_get_virtual_method` before calling natively with zero boxing!

> [!WARNING]
> **Never Call `Method::Invoke` on a Unattached Background Thread**
> Calling any managed code (`Invoke` or `TryRuntimeInvoke`) from a native thread not attached to IL2CPP will crash inside GC/thread-local VM state. Attach worker threads with [Sx::ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md), and dispatch UnityEngine calls to the main thread with [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md).

> [!WARNING]
> **Value-Type (`struct`) `this` Pointer in `Method::Invoke`**
> When directly invoking an instance method on a C# `struct` (like `Vector3.Normalize()`), IL2CPP expects a pointer to the unboxed struct (`&vec3`), whereas `il2cpp_runtime_invoke` handles unboxed value-type pointers directly as well. Double-check ABI expectations with [SX_DEBUG_CHECKS](../02%20-%20Platform%20&%20Core/DebugChecks.md) enabled in Debug builds!

> [!TIP]
> **Prefer `TryRuntimeInvoke` for Unfamiliar / Third-Party Game Methods**
> If an arbitrary game method throws a C# exception during direct `Method::Invoke`, IL2CPP unwinds via C++ exception / longjmp straight through your hook frame. Use `TryRuntimeInvoke` whenever the callee might throw!

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Direct Neighbors**: [Class](Class.md) · [Type](Type.md) · [Exception](Exception.md) · [Property](Property.md) · [Event](Event.md) · [Object](Object.md)
- **Declarative Caching**: [Mirror](Mirror.md) · [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [Query v2](Query%20v2.md)
- **Core Dependencies**: [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [Exports](../02%20-%20Platform%20&%20Core/Exports.md) · [ThreadGuard](../02%20-%20Platform%20&%20Core/ThreadGuard.md) · [UnityDispatcher](../02%20-%20Platform%20&%20Core/UnityDispatcher.md) · [DebugChecks](../02%20-%20Platform%20&%20Core/DebugChecks.md)
- **Hooking & Analysis**: [Hook & ScopedHook](../06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md) · [VTableHook](../06%20-%20Hooking%20&%20Memory/VTableHook.md) · [SmartRouter & ICallHook](../06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) · [Tracer & Perfetto](../07%20-%20Dumpers%20Binary%20&%20Tooling/Tracer%20&%20Perfetto.md) · [Binary ImageView & FunctionIndex](../07%20-%20Dumpers%20Binary%20&%20Tooling/Binary%20ImageView%20&%20FunctionIndex.md)
