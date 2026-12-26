---
title: Mirror
tags:
  - api
  - reflection
  - mirror
  - managed-handle
  - zero-overhead
  - c-sharp-ergonomics
  - il2cpp
aliases:
  - Sx::Mirror
  - Sx::MirrorHandle
  - Sx::MirrorClass
  - Sx::MirrorField
  - Sx::MirrorStaticField
  - Sx::MirrorMethod
  - Sx::MirrorProperty
  - SX_MIRROR_CLASS
layer: api
header: include/SxIL2CPP/API/Mirror.hpp
namespace: Sx
platforms:
  - windows
  - linux
  - android
  - ios
---

# `Sx::Mirror` — Declarative C++20 Class Mirroring

## Plain-English Overview

`Sx::Mirror` (`include/SxIL2CPP/API/Mirror.hpp`) is SxIL2CPP_v2's flagship ergonomic feature: it lets you define **strongly-typed, pointer-sized C++20 mirror classes** for game classes (unobfuscated OR obfuscated via [Query v2](Query%20v2.md)) so interacting with IL2CPP objects feels like writing native C# — with **zero runtime overhead on hot paths** and **zero boilerplate**!

```cpp
class Player : public Sx::Mirror<Player, Sx::Unity::Behaviour> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.PlayerController");
    SX_MIRROR_FIELD(float, Health, "_health");
    SX_MIRROR_FIELD(Sx::String, DisplayName, "_displayName");
    SX_MIRROR_STATIC_FIELD(Player, LocalPlayer, "Instance");
    SX_MIRROR_METHOD(void, TakeDamage, (float amount, int32_t kind), "TakeDamage");
    SX_MIRROR_PROPERTY(bool, IsAlive, "IsAlive");
};
```

Because `Player` inherits single-inheritance `Sx::Mirror<Player, Base>`, it is **compile-time asserted** to be:
- `sizeof(Player) == sizeof(void*)` (8 bytes on 64-bit)
- `std::is_trivially_copyable_v<Player> == true`
- `Sx::ManagedHandle<Player> == true` and `Sx::MirrorHandle<Player> == true`
- **Automatically registered with `Sx::System::TypeMapTraits<T>`** — meaning `Sx::List<Player>`, `Sx::Array<Player>`, `Sx::Dictionary<Sx::String, Player>`, `Field::Get<Player>`, `Method::Invoke<Player>`, and `ToIl2CppClass<Player>()` work out of the box regardless of header include order!

And behind the scenes, every `MirrorClass`, `MirrorField`, `MirrorStaticField`, `MirrorMethod`, and `MirrorProperty` resolves lazily once, caches into lock-free `std::atomic` slots (**single acquire load on hot paths**), verifies direct-call ABIs in Debug builds (`SX_DEBUG_CHECKS`), handles virtual method override dispatch automatically (`il2cpp_object_get_virtual_method`), routes reference writes through `GcWriteField`, and registers an intrusive doubly-linked `MirrorCacheNode` with `MirrorCacheRegistry` so **`Sx::Shutdown()` resets every single mirror cache cleanly without static-teardown UAF**!

---

## Header, Umbrella & Memory Layout

```cpp
#include "include/SxIL2CPP/API/Mirror.hpp"  // Direct header (header-only!)
#include "./SxIL2CPP_v2/api.h"              // Reflection layer umbrella
#include "./SxIL2CPP_v2/include.h"          // Full library umbrella
```

| Type | Layout / Invariants | Inherits `ManagedHandleTag`? |
| --- | --- | --- |
| `Sx::Mirror<Derived, Base>` (and user subclasses) | `sizeof(Derived) == sizeof(void*)`, trivially copyable (enforced by `static_assert` inside `MirrorClass<Derived>::Get()`!). **Do NOT add non-static data members to a Mirror subclass.** | **Yes** (transitively via `Base`, default `Sx::Object`, or another `Mirror<Parent>`, or `Unity::Component` / `Unity::Behaviour`). Non-owning GC handle! |
| `MirrorClassBase`, `MirrorClass<Derived>` | Non-copyable atomic metadata descriptor (`cached_`, `state_`, `MirrorCacheNode`). | No (metadata cache; auto-resets on `Sx::Shutdown()`) |
| `MirrorField<T>`, `MirrorStaticField<T>` | Non-copyable atomic offset + `FieldInfo*` descriptor. | No (metadata cache; auto-resets on `Sx::Shutdown()`) |
| `MirrorMethod<Ret(Args...)>` | Non-copyable atomic `MethodInfo*` + `methodPointer` + virtual/static flags descriptor. | No (metadata cache; auto-resets on `Sx::Shutdown()`) |
| `MirrorProperty<T>` | Non-copyable atomic `PropertyInfo*` + getter/setter `MethodInfo*` & `methodPointer` descriptor. | No (metadata cache; auto-resets on `Sx::Shutdown()`) |

---

## Complete Function, Concept, Class & Macro Reference

### 1. `Sx::Mirror<Derived, ManagedHandle Base = Object>` & `Sx::MirrorHandle`

```cpp
template <typename Derived, ManagedHandle Base = Object>
class Mirror : public Base;

template <typename T>
concept MirrorHandle =
    ManagedHandle<T> &&
    requires {
        { std::remove_cvref_t<T>::kIsSxMirror } -> std::convertible_to<bool>;
        { std::remove_cvref_t<T>::StaticClass() } -> std::same_as<Class>;
    } &&
    std::remove_cvref_t<T>::kIsSxMirror;
```

| Member / Signature | Description |
| --- | --- |
| `static constexpr bool kIsSxMirror = true` | Tag recognized by `MirrorHandle`. |
| `using MirrorBase = Mirror<Derived, Base>` | Base alias — expose constructors with `using MirrorBase::MirrorBase;`. |
| `using BaseHandle = Base`, `DerivedType = Derived`, `RawPtrType = ...` | Type aliases for generic code and macros. |
| `constexpr Mirror() noexcept = default`<br>`constexpr Mirror(std::nullptr_t) noexcept` | Null handle constructors. |
| `constexpr explicit Mirror(Il2CppObject* raw) noexcept`<br>`constexpr explicit Mirror(Object obj) noexcept`<br>`constexpr explicit Mirror(Base base) noexcept` | Explicit handle wrapping constructors (`Base` overload active when `Base` is not `Object`). |
| `constexpr operator Object() const noexcept` (when `!std::is_base_of_v<Object, Base>`) | Implicit upcast to `Sx::Object` even when `Base` is e.g. `Unity::Component`. (When `Base` derives from `Object`, standard C++ upcast applies automatically.) |
| `[[nodiscard]] constexpr Object AsObject() const noexcept` | Explicit conversion to `Sx::Object`. |
| `[[nodiscard]] constexpr Base AsBase() const noexcept` | Explicit conversion to `Base`. |
| `operator==(const Mirror&) const`, `operator==(std::nullptr_t) const` | Pointer identity / null checks. |
| `[[nodiscard]] bool IsInstance() const noexcept` | Runtime check: `Raw() != nullptr && AsObject().Is(Derived::StaticClass())`. |
| `template <typename Other> [[nodiscard]] bool Is() const noexcept` | C# `obj is Other` check (requires `Other::StaticClass() -> Class`). |
| `template <typename Other> [[nodiscard]] Other As() const noexcept` | Safe C# `obj as Other` downcast — returns null `Other{}` if `Is<Other>()` is false. |
| `template <ManagedHandle Other> [[nodiscard]] Other CastUnchecked() const noexcept` | Zero-cost unchecked pointer cast to any `ManagedHandle`. |
| `[[nodiscard]] static Derived Cast(Object obj) noexcept`<br>`[[nodiscard]] static Derived Cast(Il2CppObject* raw) noexcept` | Checked downcast: returns valid `Derived` iff `obj.Is(Derived::StaticClass())`, else null `Derived{}`. |
| `[[nodiscard]] static Derived CastUnchecked(Object obj) noexcept` | Unchecked static downcast. |
| `[[nodiscard]] static Derived New(bool callCtor = true)` | Allocates and optionally constructs a new managed instance via `Derived::StaticClass().Instantiate(callCtor)`. |

### 2. `Sx::System::TypeMapTraits<T>` Auto-Integration

```cpp
namespace Sx::System {
template <typename T>
    requires ::Sx::MirrorHandle<T>
struct TypeMapTraits<T> {
    [[nodiscard]] static ::Sx::Class Resolve() { return T::StaticClass(); }
};
}
```

Any `Mirror` subclass with `StaticClass()` automatically plugs into [TypeMap](../04%20-%20System%20Types/TypeMap.md) (`ToIl2CppClass<Player>()`, `Sx::List<Player>::New()`, `Sx::Array<Player>::New(n)`, `Sx::Dictionary<Sx::String, Player>::New()`).

### 3. Macro-Free Atomic Cache Descriptors

Every macro is a thin convenience wrapper around these five first-class C++20 types — use them directly whenever you prefer macro-free code or custom resolvers!

#### `Sx::MirrorClassBase` & `Sx::MirrorClass<Derived>`

| Constructors & Methods | Description |
| --- | --- |
| `MirrorClassBase(const char* / string_view imageName, const char* / string_view fullClassName)` | Binds by image (pass `""` to search all images) + full class name. |
| `MirrorClassBase(const char* / string_view imageName, ClassQuery query)`<br>`explicit MirrorClassBase(ClassQuery query)` | Binds via [ClassQuery](Query%20v2.md) (in `imageName` or across all images). |
| `explicit MirrorClassBase(CustomResolverFn resolver) noexcept` | Binds via custom `Class (*)()` function pointer (e.g. `&Sx::Class::WellKnown::Exception`). |
| `Get()`, `Raw()`, `Valid()`, `operator bool()`, `Reset()` | Lock-free atomic lookup (`state_ == kMirrorResolved` fast path); failed lookups cache `kMirrorFailed` until `Reset()` or `Sx::Shutdown()`. `MirrorClass<Derived>::Get()` enforces pointer-size & `ManagedHandle<Derived>` `static_assert`s. |

#### `Sx::MirrorField<T>` (Instance Fields)

| Constructors & Methods | Description |
| --- | --- |
| Constructors | Accept `(OwnerClassFn or const MirrorClassBase&, const char* / string_view fieldName or FieldQuery)` or `explicit MirrorField(Field (*)())`. Note: `FieldQuery` resolution automatically walks up `Parent()` inheritance chain! Rejects static fields with `SX_LOG_ERROR`. |
| `RawField()`, `Offset()`, `Valid()`, `operator bool()`, `Reset()` | Lock-free cached `FieldInfo*` and `size_t` byte offset (`kUnresolvedOffset = static_cast<size_t>(-1)`). |
| `template <typename Obj> [[nodiscard]] T* Ptr(const Obj& instance) const noexcept` | Direct offset pointer (runs `SX_CHECK_NON_NULL` in Debug). |
| `template <typename Obj> [[nodiscard]] T Get(const Obj& instance) const` | Null-safe typed read (`ManagedHandle`, `std::string` UTF-16->UTF-8, or `std::memcpy` value type). |
| `template <typename Obj, typename Val = T> bool Set(const Obj& instance, const Val& value) const noexcept` | Null-safe typed write returning `bool` (`true` on success). Automatically uses `GcWriteField` for `ManagedHandle`, `GcRoot`/`GcPinned`, `nullptr_t`, C/C++ strings, and raw pointers; uses `std::memcpy` for value types. |

#### `Sx::MirrorStaticField<T>` (Static & Literal Fields)

| Constructors & Methods | Description |
| --- | --- |
| Constructors | Same overloads as `MirrorField<T>`. Rejects non-static instance fields with `SX_LOG_ERROR`. |
| `RawField()`, `Valid()`, `operator bool()`, `Reset()` | Lock-free cached `FieldInfo*`. |
| `[[nodiscard]] T Get() const`<br>`template <typename Val = T> bool Set(const Val& value) const noexcept` | Delegates to `Field::GetStatic<T>()` and `Field::SetStatic(value)`. |

#### `Sx::MirrorMethod<Ret(Args...)>`

| Constructors & Methods | Description |
| --- | --- |
| Constructors | Accept `(OwnerClassFn or const MirrorClassBase&, const char* / string_view methodName, int argCount = sizeof...(Args))`, `(..., MethodQuery query)`, or `explicit MirrorMethod(Method (*)())`. Note: `MethodQuery` walks up `Parent()` chain! In Debug (`SX_DEBUG_CHECKS`), verifies calling-convention ABI via `Debug::VerifyDirectCallAbi`. |
| `RawMethod()`, `Valid()`, `operator bool()`, `Reset()` | Lock-free cached `const MethodInfo*`, `Il2CppMethodPointer`, and `kFlagStatic` / `kFlagVirtual` bits. |
| `template <typename Obj> Ret CallDirect(const Obj& instance, Args... args) const` | **Zero-boxing native instance call!** Automatically resolves virtual overrides via `il2cpp_object_get_virtual_method` if virtual; applies `SX_SIGN_PAC_FN` on `arm64e`; unboxes non-virtual value-type `this` on Unity `>= 2021.2`; stages C++ `ByRef` (`T&`, mutable `ManagedHandle&`, and mutable `std::string&`) via `MirrorDirectArgStage` with explicit `Commit()` only on normal return; coerces Windows `x64`/`x86` 1/2/4/8B struct returns via `DirectReturnTypeT<Ret>`; roots temporary string args in `MarshalScope`; falls back to `RuntimeInvoke` if `methodPointer == nullptr`! |
| `Ret CallDirectStatic(Args... args) const` | **Zero-boxing native static call!** Automatically prepends dummy `nullptr` `this` on Unity `< 2021.2` (`Layout().staticMethodHasDummyThis`); applies `SX_SIGN_PAC_FN`; stages `ByRef` (`T&`, `ManagedHandle&`, `std::string&`) with explicit post-call `Commit()`; falls back to `RuntimeInvoke` if `methodPointer == nullptr`. |
| `template <typename Obj> InvokeResult<Ret> TryInvoke(const Obj& instance, Args... args) const`<br>`InvokeResult<Ret> TryInvokeStatic(Args... args) const` | Exception-safe managed invocation via `il2cpp_runtime_invoke` (guarded by `SX_TRY`/`SX_CATCH_ALL`, supporting `ByRef` `T&`/`ManagedHandle&`/`std::string&`/`in string` writeback committed only on non-throwing return) returning `Sx::InvokeResult<Ret>` ([Exception](Exception.md)). |
| `Call(instance, args...)`, `CallStatic(args...)` | Ergonomic defaults forwarding to `CallDirect` / `CallDirectStatic`. |

#### `Sx::MirrorProperty<T>`

| Constructors & Methods | Description |
| --- | --- |
| Constructors | Accept `(OwnerClassFn or const MirrorClassBase&, const char* / string_view propName)` or `explicit MirrorProperty(Property (*)())`. Verifies getter & setter ABIs under `SX_DEBUG_CHECKS`. |
| `RawProperty()`, `Valid()`, `operator bool()`, `HasGetter()`, `HasSetter()`, `Reset()` | Lock-free cached `PropertyInfo*` + getter/setter `MethodInfo*` & native `methodPointer`s. |
| `Get(instance)`, `Set(instance, value)` | Direct zero-boxing instance getter/setter with automatic virtual override dispatch and `RuntimeInvoke` fallback! |
| `GetStatic()`, `SetStatic(value)` | Direct zero-boxing static getter/setter respecting Unity `< 2021.2` dummy `this`! |

### 4. Declarative Macros (`SX_MIRROR_*`)

| Macro | Generated Members | Notes |
| --- | --- | --- |
| `SX_MIRROR_CLASS(ImageName, ClassNameOrQuery)` | `using MirrorBase::MirrorBase;`<br>`static MirrorClass<DerivedType>& ClassBinding()`<br>`static Class StaticClass()` | Accepts `"Namespace.Class"` OR `Sx::ClassQuery{...}`. Pass `""` for `ImageName` to search all images. |
| `SX_MIRROR_CLASS_RESOLVER(ResolverFn)` | Same as above using `Class (*)()` | Great for `WellKnown` or custom resolution pipelines. |
| `SX_MIRROR_FIELD(Type, CppName, FieldNameOrQuery)` | `static MirrorField<Type>& Field_<CppName>()`<br>`Type <CppName>() const`<br>`bool Set_<CppName>(const Type& v) const` | Accepts field name string OR `Sx::FieldQuery{...}`. |
| `SX_MIRROR_STATIC_FIELD(Type, CppName, FieldNameOrQuery)` | `static MirrorStaticField<Type>& Field_<CppName>()`<br>`static Type <CppName>()`<br>`static bool Set_<CppName>(const Type& v)` | Accepts field name string OR `Sx::FieldQuery{...}`. |
| `SX_MIRROR_METHOD(Ret, CppName, ParamsTuple, MethodNameOrQuery)` | `static MirrorMethod<Ret ParamsTuple>& Method_<CppName>(SignatureTag = {})`<br>`Ret <CppName>(Args...) const`<br>`InvokeResult<Ret> Try_<CppName>(Args...) const` | `ParamsTuple` accepts `()`, `(float, int32_t)`, or named `(float dmg, int32_t kind)` AND supports **overloading the same `CppName` with distinct signatures**! |
| `SX_MIRROR_STATIC_METHOD(Ret, CppName, ParamsTuple, MethodNameOrQuery)` | Static versions of `Method_<CppName>`, `<CppName>`, and `Try_<CppName>` | Supports overloading + `MethodQuery`. |
| `SX_MIRROR_PROPERTY(Type, CppName, PropName)` | `static MirrorProperty<Type>& Prop_<CppName>()`<br>`Type <CppName>() const`<br>`bool Set_<CppName>(const Type& v) const` | Direct cached getter/setter with virtual dispatch. |
| `SX_MIRROR_STATIC_PROPERTY(Type, CppName, PropName)` | Static versions of `Prop_<CppName>`, `<CppName>`, and `Set_<CppName>` | Direct cached static getter/setter. |

---

## Real-World Game RE & Modding Examples

### 1. Inheritance Hierarchy + Method Overloading + Seamless `List<T>` / `Unity::Behaviour` Interop

```cpp
#include "./SxIL2CPP_v2/include.h"
#include <cstdio>

// Base entity mirroring a Unity MonoBehaviour via Sx::Unity::Behaviour (inherits GetTransform(), GetGameObject(), IsAlive()!)
class Entity : public Sx::Mirror<Entity, Sx::Unity::Behaviour> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.Entity");

    SX_MIRROR_FIELD(float, Health, "_health");
    SX_MIRROR_FIELD(float, MaxHealth, "_maxHealth");
    SX_MIRROR_PROPERTY(Sx::String, Name, "DisplayName");
};

// Derived mirror inheriting directly from Entity!
class Player : public Sx::Mirror<Player, Entity> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.Player");

    SX_MIRROR_STATIC_FIELD(Sx::List<Player>, AllPlayers, "s_AllPlayers");
    SX_MIRROR_FIELD(int32_t, TeamId, "_teamId");

    // Overloaded C# methods with the SAME CppName work seamlessly via SignatureTag!
    SX_MIRROR_METHOD(void, Teleport, (Sx::Unity::Vector3 pos), "Teleport");
    SX_MIRROR_METHOD(void, Teleport, (Sx::Unity::Vector3 pos, bool resetVelocity), "Teleport");

    // C# `out` / `ref` parameter via C++ reference (automatically passed as pointer in CallDirect!)
    SX_MIRROR_METHOD(bool, TryGetAimPoint, (Sx::Unity::Vector3& outPoint), "TryGetAimPoint");
};

void InspectAllPlayers() {
    Sx::List<Player> players = Player::AllPlayers();
    if (!players) return;

    for (Player p : players) {
        if (!p.IsAlive()) continue; // inherited from Unity::Behaviour -> Component -> UnityObject!

        Sx::Unity::Vector3 aim{};
        if (p.TryGetAimPoint(aim)) {
            std::printf("%s: HP=%.0f/%.0f aim=(%.1f, %.1f, %.1f)\n",
                        p.Name().ToUtf8().c_str(), p.Health(), p.MaxHealth(),
                        aim.x, aim.y, aim.z);
        }
    }
}
```

### 2. Obfuscated BeeByte Mirror Using `ClassQuery` / `FieldQuery` / `MethodQuery` + Direct Hook Target Access

```cpp
#include "./SxIL2CPP_v2/include.h"

class Weapon : public Sx::Mirror<Weapon> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll",
        Sx::ClassQuery{}
            .Inherits("MonoBehaviour")
            .HasFieldSubsequence({"System.Int32", "System.Int32", "System.Single"}, /*maxGap=*/2)
            .HasMethod(Sx::MethodQuery{}.Returns("System.Boolean").Params({"UnityEngine.Vector3"}))
            .Unique());

    SX_MIRROR_FIELD(int32_t, Ammo,
        Sx::FieldQuery{}.Type("System.Int32").IsStatic(false).Nth(0));

    SX_MIRROR_FIELD(int32_t, MaxAmmo,
        Sx::FieldQuery{}.Type("System.Int32").IsStatic(false).Nth(1));

    SX_MIRROR_METHOD(bool, Fire, (Sx::Unity::Vector3 dir),
        Sx::MethodQuery{}.Returns("System.Boolean").Params({"UnityEngine.Vector3"}).IsStatic(false));
};

void SetupWeaponHook() {
    // Grab the cached underlying Sx::Method directly from the Mirror descriptor to hook it!
    Sx::Method fireMethod = Weapon::Method_Fire().RawMethod();
    if (fireMethod) {
        uintptr_t targetVA = fireMethod.VA();
        (void)targetVA;
    }
}
```

---

## Gotchas & Best Practices

> [!CAUTION]
> **NEVER Add Non-Static Data Members to a `Sx::Mirror` Subclass**
> Adding even a single `int` member breaks `sizeof(Derived) == sizeof(void*)`, which fails the `static_assert` inside `MirrorClass<Derived>::Get()` and breaks `ManagedHandle<Derived>` / `List<Derived>` / `Field::Get<Derived>` interop! Mirrors are zero-cost pointer views — store auxiliary C++ state in your own manager or [TripleSnapshot & ObjectCache](../05%20-%20Unity%20Engine/TripleSnapshot%20&%20ObjectCache.md).

> [!WARNING]
> **Failed Resolutions Are Cached Until `Reset()` or `Sx::Shutdown()`**
> Once a `MirrorClass`, `MirrorField`, `MirrorMethod`, or `MirrorProperty` runs `ResolveSlow()` after the runtime is ready (`GetExports().il2cpp_domain_get != nullptr`) and fails to find its target, it caches `kMirrorFailed` so it won't stall hot paths re-scanning every frame. If a target assembly loads dynamically *later* (e.g. Addressables/DLC), call `MyMirror::ClassBinding().Reset()` (and `.Reset()` on its member bindings) after the module loads!

> [!WARNING]
> **Beware Comma-Containing Template Types Inside Macro Arguments**
> The C preprocessor splits macro arguments on unparenthesized commas: writing `SX_MIRROR_FIELD(Sx::Dictionary<Sx::String, Player>, Map, "_map")` will fail to compile unless you alias the type first:
> ```cpp
> using PlayerMap = Sx::Dictionary<Sx::String, Player>;
> SX_MIRROR_FIELD(PlayerMap, Map, "_map");
> ```

> [!TIP]
> **Use `Try_<Name>(...)` Whenever the Target Method Might Throw**
> `<Name>(...)` generated by `SX_MIRROR_METHOD` calls `CallDirect` (zero-boxing native call) for maximum speed. If the game method can throw a C# exception, call `obj.Try_<Name>(...)` instead, which invokes `il2cpp_runtime_invoke` and returns `Sx::InvokeResult<Ret>` cleanly!

---

## Cross-References (XRefs)

- **Layer MOC**: [_API & Reflection MOC](_API%20&%20Reflection%20MOC.md)
- **Core Concepts**: [C-Sharp Style Ergonomics](../01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md) · [ManagedHandle & GC Safety](../01%20-%20Concepts/ManagedHandle%20&%20GC%20Safety.md) · [Obfuscation & Pattern Matching](../01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)
- **Underlying Reflection Primitives**: [Class](Class.md) · [Field](Field.md) · [Method](Method.md) · [Property](Property.md) · [Object](Object.md) · [Exception](Exception.md) · [Query v2](Query%20v2.md)
- **Core Plumbing**: [CacheRegistry](../02%20-%20Platform%20&%20Core/CacheRegistry.md) · [DebugChecks](../02%20-%20Platform%20&%20Core/DebugChecks.md) · [GcHandle & WriteBarrier](../02%20-%20Platform%20&%20Core/GcHandle%20&%20WriteBarrier.md) · [Marshal](../02%20-%20Platform%20&%20Core/Marshal.md) · [RuntimeLayout](../02%20-%20Platform%20&%20Core/RuntimeLayout.md) · [Bindings & BindingSet](../02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md)
- **Automatic Container Interop**: [TypeMap](../04%20-%20System%20Types/TypeMap.md) · [List](../04%20-%20System%20Types/List.md) · [Array & ByteArray](../04%20-%20System%20Types/Array%20&%20ByteArray.md) · [Dictionary](../04%20-%20System%20Types/Dictionary.md) · [String & SmallCStr](../04%20-%20System%20Types/String%20&%20SmallCStr.md) · [UnityObject & UnityObjectPtr](../05%20-%20Unity%20Engine/UnityObject%20&%20UnityObjectPtr.md)
- **Recipes**: [Recipe - ESP & Aimbot Snapshot Pipeline](../08%20-%20Real-World%20Recipes/Recipe%20-%20ESP%20&%20Aimbot%20Snapshot%20Pipeline.md) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)
