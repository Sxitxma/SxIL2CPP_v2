# Reflection, Queries, Mirror & Bindings

This guide covers all **15 `API/*.hpp` headers** (pulled in by [`api.h`](../api.h)) plus **`Core/Bindings.hpp`** for finding IL2CPP classes, reading/writing fields, calling methods, surviving obfuscation, and caching bindings cleanly.

> [!NOTE]
> Every handle in `namespace Sx` is null-safe (`.Valid()`, `operator bool()`, `.Raw()`), and all internal caches auto-clear on `Sx::Shutdown()`. For startup and thread setup, see [GettingStarted.md](GettingStarted.md).

## Feature Guides

Each API class and binder below has its own dedicated page with quick examples. For the full catalog, see the [All 80 Features Index](APIReference.md).

| Feature Guide | Header | What it covers |
| --- | --- | --- |
| [Sx::Domain](features/api/Domain.md) | `API/Domain.hpp` | Root app domain, loaded assemblies, cross-image queries |
| [Sx::Assembly](features/api/Assembly.md) | `API/Assembly.hpp` | Assembly handle and image lookup |
| [Sx::Image](features/api/Image.md) | `API/Image.hpp` | Assembly image shortcuts (`AssemblyCSharp`, `UnityCore`) and class lookup |
| [Sx::Class](features/api/Class.md) | `API/Class.hpp` | Class inspection, member lookup, instantiation, generic inflation |
| [Sx::Type](features/api/Type.md) | `API/Type.hpp` | `Il2CppType*` predicates, `TypeEnum`, pattern formatting |
| [Sx::Field](features/api/Field.md) | `API/Field.hpp` | Instance/static field read & write with automatic GC write barrier |
| [Sx::Method](features/api/Method.md) | `API/Method.hpp` | Direct native `Invoke`, exception-safe `TryRuntimeInvoke`, inflation |
| [Sx::Property](features/api/Property.md) | `API/Property.hpp` | Read/write C# property getters and setters |
| [Sx::Event](features/api/Event.md) | `API/Event.hpp` | Subscribe/unsubscribe managed delegates on C# events |
| [Sx::Object](features/api/Object.md) | `API/Object.hpp` | Dynamic field/property/method access and boxing/unboxing |
| [Sx::Exception](features/api/Exception.md) | `API/Exception.hpp` | Capture managed exceptions and `InvokeResult` safely |
| [Sx::NameClassifier](features/api/NameClassifier.md) | `API/NameClassifier.hpp` | Detect obfuscated names and semantic tags (`OBF_CLASS`, etc.) |
| [Sx::MetadataIndex](features/api/MetadataIndex.md) | `API/MetadataIndex.hpp` | Reverse class graph for fast inheritance and reference lookups |
| [Query Builders](features/api/Query.md) | `API/Query.hpp` | `ClassQuery`, `FieldQuery`, `MethodQuery` and fuzzy scoring |
| [Sx::Mirror](features/api/Mirror.md) | `API/Mirror.hpp` | Zero-overhead C++ structs mirroring C# classes and inheritance |
| [Bindings](features/core/Bindings.md) | `Core/Bindings.hpp` | `BoundClass`, `BoundField`, `BoundMethod`, `ResolveChain`, `BindingSet` |

---

## 1. Quick Mental Model

There are three kinds of types in this layer:

| Kind | Types | Lifetime & Copying |
|---|---|---|
| **Metadata Handles** | `Domain`, `Assembly`, `Image`, `Class`, `Type`, `Field`, `Method`, `Property`, `Event` | Pointer-sized, trivially copyable; valid until `Sx::Shutdown()` |
| **Managed Heap Handles** | `Object`, `Exception`, `Mirror<Derived, Base>` | Pointer-sized, **non-owning**; root with `Sx::GcRoot<T>` to keep across frames ([ManagedTypesAndGC.md](ManagedTypesAndGC.md)) |
| **Caches & Queries** | `BoundClass`/`BoundField`/`BoundMethod`, `BindingSet`, `Mirror*`, `ClassQuery`/`FieldQuery`/`MethodQuery`, `MetadataIndex` | Lock-free atomic hot paths; auto-reset on `Sx::Shutdown()` |

---

## 2. Finding Classes & Inspecting Types (`Domain`, `Assembly`, `Image`, `Class`, `Type`)

### `API/Domain.hpp`, `API/Assembly.hpp`, `API/Image.hpp`

`Sx::Domain`, `Sx::Assembly`, and `Sx::Image` represent the root IL2CPP app domain and its loaded `.dll` assemblies. They are mainly used as the entry point to look up classes by name or run cross-assembly queries. → Full guides: [Sx::Domain](features/api/Domain.md) · [Sx::Assembly](features/api/Assembly.md) · [Sx::Image](features/api/Image.md)

```cpp
Sx::Image gameImg = Sx::Image::AssemblyCSharp();          // Cached shortcut
Sx::Class player  = gameImg.GetClass("Game", "Player");   // Exact namespace + name
Sx::Class nested  = gameImg.Class("Game.Player+Stats");   // Supports '.', '/', or '+'
Sx::Image custom  = Sx::Image::Find("MyGame.Combat.dll"); // ".dll" is optional
```

| Header & Type | Key APIs | What it does |
|---|---|---|
| `API/Domain.hpp` ([Sx::Domain](features/api/Domain.md)) | `Domain::Current()`, `Assemblies()`, `OpenAssembly(name)`, `FindImage(name)`, `FindClass(q)`, `FindClasses(q)`, `FindBestClass(q, minScore, minMargin)` | Root domain access and cross-image `ClassQuery` search |
| `API/Assembly.hpp` ([Sx::Assembly](features/api/Assembly.md)) | `GetImage()`, `Name()` | Gets the `Image` or name from an assembly returned by `Domain` |
| `API/Image.hpp` ([Sx::Image](features/api/Image.md)) | `Find(name)`, `All()`, `Corlib()`, `AssemblyCSharp()`, `UnityCore()`, `ClassCount()`, `ClassAt(i)`, `GetClass(ns, name)`, `Class(fullName)`, `ForEachClass(cb)`, `FindClass(q)` | Looks up or iterates classes inside one loaded assembly |

### `API/Class.hpp` & `API/Type.hpp`

`Sx::Class` represents a managed class/struct/enum and gives fast, lock-free access to its fields, methods, properties, events, and base types. `Sx::Type` wraps `const Il2CppType*` and is mainly used to inspect parameter/field types, check `TypeEnum`, and format obfuscation-safe pattern strings. → Full guides: [Sx::Class](features/api/Class.md) · [Sx::Type](features/api/Type.md)

```cpp
Sx::Class cls = Sx::Image::AssemblyCSharp().Class("Game.Player");
Sx::Field  hp = cls.Field("health");               // Walks base classes by default
Sx::Method dm = cls.Method("TakeDamage", 1);       // Name + arg count (-1 = any)
Sx::Object inst = cls.Instantiate(/*callCtor=*/true);

// Inflate an open generic class: List<int>
Sx::Class args[] = { Sx::Class::WellKnown::Int32() };
Sx::Class intListCls = Sx::Class::WellKnown::List().Inflate(args);
```

| Header & Type | Key APIs | What it does |
|---|---|---|
| `API/Class.hpp` ([Sx::Class](features/api/Class.md)) | `Name()`, `Namespace()`, `FullName()`, `Parent()`, `Parents()`, `Interfaces()`, `NestedClass(name)`, `IsSubclassOf(base)`, `Implements(iface)`, `IsValueType()`, `IsEnum()`, `InstanceSize()`, `FieldsSpan()`, `MethodsSpan()`, `Fields()`, `Methods()`, `Properties()`, `Events()`, `Field(...)`, `FieldByOffset(off)`, `FieldByPattern(pat)`, `FindField(q)`, `Method(...)`, `MethodByPattern(pat)`, `FindMethod(q)`, `Property(name)`, `Event(name)`, `Instantiate()`, `Inflate(typeArgs)`, `Class::WellKnown::*` | Full class inspection, member lookup, object creation, generic inflation, and 24 cached BCL class shortcuts (`Int32`, `String`, `List`, `Dictionary`, etc.) |
| `API/Type.hpp` ([Sx::Type](features/api/Type.md)) | `Kind()` (`TypeEnum`), `IsVoid()`..`IsClass()` (20 predicates), `IsSzArray()`, `IsByRef()`, `IsGenericInst()`, `GetClass()`, `ReflectionObject()`, `Name()`, `FullName()`, `PatternFullName()`, `Sx::IsObfuscated(sv)`, `Sx::PatternFormat(sv)` | Type classification and pattern strings matching `Sx::Dumper` ([Dumpers.md](Dumpers.md)) |

---

## 3. Fields, Methods, Properties, Events, Objects & Exceptions

### `API/Field.hpp`, `API/Method.hpp`, `API/Property.hpp`, `API/Event.hpp`

These handles wrap individual class members so you can read/write data, call managed code, and attach event handlers. All of them accept raw `Il2CppObject*`, `Sx::Object`, `Sx::GcRoot`, or any `ManagedHandle`. → Full guides: [Sx::Field](features/api/Field.md) · [Sx::Method](features/api/Method.md) · [Sx::Property](features/api/Property.md) · [Sx::Event](features/api/Event.md)

```cpp
// Reading & writing fields (reference writes automatically use Sx::GcWriteField)
float hp = hpField.Get<float>(player);
hpField.Set(player, 100.0f);
nameField.Set(player, "Hero");                     // Auto-allocates Il2CppString*
int32_t total = aliveCountField.GetStatic<int32_t>();

// Direct fast call vs. exception-safe managed call
takeDmgMethod.Invoke<void>(player, 25.0f);         // Fast direct call (pass `this` first)
auto res = takeDmgMethod.TryRuntimeInvoke<void>(player, 25.0f);
if (res.HasException()) {
    SX_LOG_WARN("Combat", "%s", res.Exception().Message().c_str());
}
```

| Header & Type | Key APIs | What it does |
|---|---|---|
| `API/Field.hpp` ([Sx::Field](features/api/Field.md)) | `Name()`, `GetType()`, `Parent()`, `Offset()`, `IsStatic()`, `IsLiteral()`, `IsThreadStatic()`, `HasFieldRva()`, `Pattern()`, `Ptr<T>(obj)`, `Ref<T>(obj)`, `Get<T>(obj)`, `Set(obj, val)`, `GetStatic<T>()`, `SetStatic(val)` | Reads/writes instance or static fields; auto-runs GC write barrier for managed refs and UTF-8 strings |
| `API/Method.hpp` ([Sx::Method](features/api/Method.md)) | `Name()`, `DeclaringClass()`, `ReturnType()`, `ParamCount()`, `ParamType(i)`, `ParamName(i)`, `IsStatic()`, `IsVirtual()`, `VA()`, `RVA()`, `Pattern()`, `Invoke<R>(...)`, `TryRuntimeInvoke<R>(obj, ...)`, `RuntimeInvoke<R>(obj, ...)`, `Inflate(typeArgs)` | Direct native calls (`Invoke`, zero boxing, supports `ByRef` `T&` args & Unity `<2021.2` static dummy `this`) and exception-safe calls (`TryRuntimeInvoke`) |
| `API/Property.hpp` ([Sx::Property](features/api/Property.md)) | `Name()`, `Parent()`, `Getter()`, `Setter()`, `Get<T>(obj)`, `Set(obj, val)` | Calls a C# property's `get_*` / `set_*` methods |
| `API/Event.hpp` ([Sx::Event](features/api/Event.md)) | `Name()`, `GetType()`, `Parent()`, `Adder()`, `Remover()`, `Raiser()`, `Subscribe(obj, del)`, `Unsubscribe(obj, del)` | Subscribes/unsubscribes delegates; pairs with `EventSubscription` ([ManagedTypesAndGC.md](ManagedTypesAndGC.md)) |

- **Must know:** For `Method::Invoke<R>(...)` on an **instance** method, pass the instance (`this`) as the first argument. For a **static** method, pass only the managed parameters. For `TryRuntimeInvoke` / `RuntimeInvoke`, pass `nullptr` as `instance` for static methods.

### `API/Object.hpp` & `API/Exception.hpp`

`Sx::Object` wraps any managed heap instance for quick dynamic member access and boxing/unboxing. `Sx::Exception` and `Sx::InvokeResult<R>` capture managed C# exceptions returned by `TryRuntimeInvoke`, `TryCall`, `BoundMethod::TryInvoke`, and `MirrorMethod::TryInvoke`. → Full guides: [Sx::Object](features/api/Object.md) · [Sx::Exception](features/api/Exception.md)

```cpp
Sx::Object obj = player;
if (obj.Is(playerCls)) {
    float spd = obj.Prop<float>("MoveSpeed");
    obj.SetField("health", 100.0f);
    auto call = obj.TryCall<bool>("CanAttack", 5.0f); // Resolves method by name + arg count
    if (call.Ok() && call.Value()) { /* ... */ }
}
Sx::Object boxed = Sx::Object::Box(Sx::Class::WellKnown::Int32(), 42);
int32_t unboxed  = boxed.Unbox<int32_t>();
```

| Header & Type | Key APIs | What it does |
|---|---|---|
| `API/Object.hpp` ([Sx::Object](features/api/Object.md)) | `GetClass()`, `Is(cls)`, `Field(name)`, `GetField<T>(name)`, `SetField(name, v)`, `Prop<T>(name)`, `SetProp(name, v)`, `Call<R>(name, ...)`, `TryCall<R>(name, ...)`, `Box<T>(cls, v)`, `Unbox<T>()` | Dynamic reflection and value boxing/unboxing on any `Il2CppObject*` |
| `API/Exception.hpp` ([Sx::Exception](features/api/Exception.md)) | `Message()`, `StackTrace()`, `Format()`, `AsObjectRaw()` · `InvokeResult<R>`: `Ok()`, `HasException()`, `Value()`, `Exception()` | Inspects managed exceptions without crashing the native thread |

---

## 4. Surviving Obfuscation (`NameClassifier`, `MetadataIndex`, `Query`)

### `API/NameClassifier.hpp` & `API/MetadataIndex.hpp`

`NameClassifier` detects obfuscated names (non-ASCII, BeeByte patterns, `Il1O0o` confusables, custom rules) with zero heap allocations. `MetadataIndex` builds a lazy, compact (`< 4 MiB`) reverse-lookup graph of all loaded classes so inheritance and field-reference queries run fast. → Full guides: [Sx::NameClassifier](features/api/NameClassifier.md) · [Sx::MetadataIndex](features/api/MetadataIndex.md)

```cpp
// Check if a name is obfuscated & register an optional studio prefix rule
Sx::NameClassifier::SetCustomClassifier([](std::string_view n, void*) { return n.starts_with("OBF_"); });
bool obf = Sx::IsLikelyObfuscated(cls.Name());
std::string_view tag = Sx::SemanticObfTag(cls); // "OBF_CLASS", "OBF_STRUCT", "OBF_ENUM", ...

// Fast reverse lookups via MetadataIndex (built lazily on first use)
Sx::Class mono = Sx::Image::UnityCore().GetClass("UnityEngine", "MonoBehaviour");
auto scripts = Sx::MetadataIndex::DerivedClasses(mono);
auto holders = Sx::MetadataIndex::ClassesWithFieldOfType(weaponCls);
```

| Header & Type | Key APIs | What it does |
|---|---|---|
| `API/NameClassifier.hpp` ([Sx::NameClassifier](features/api/NameClassifier.md)) | `Classify(name)` (`ObfuscationReason`), `IsLikelyObfuscated(name)`, `SetCustomClassifier(fn, ud)`, `ClearCustomClassifier()`, `SemanticObfTag(cls)` | Detects obfuscated identifiers and tags types (`OBF_CLASS`, `OBF_STRUCT`, `OBF_ENUM`, `OBF_IFACE`, `OBF_DELEGATE`) |
| `API/MetadataIndex.hpp` ([Sx::MetadataIndex](features/api/MetadataIndex.md)) | `EnsureBuilt()`, `IsBuilt()`, `Rebuild()`, `Clear()`, `DerivedClasses(parent, transitive)`, `Implementers(iface)`, `ClassesWithFieldOfType(type)`, `NestedClassesOf(decl)`, `AllClasses()`, `ClassCount()`, `ApproxMemoryBytes()` | Reverse class graph accelerating relational `ClassQuery` lookups |

### `API/Query.hpp` (`ClassQuery`, `FieldQuery`, `MethodQuery`)

`Query.hpp` lets you find classes, fields, and methods by their structure, inheritance, field order, enum values, or fuzzy score instead of fragile names. It is mainly used to survive BeeByte obfuscation and game updates. → Full guide: [Query Builders](features/api/Query.md)

```cpp
// Find an obfuscated Player class using structure + weighted fuzzy scoring
Sx::ScoredClassMatch match = Sx::Domain::Current().FindBestClass(
    Sx::ClassQuery{}
        .Inherits("UnityEngine.MonoBehaviour")
        .FieldCountRange(10, 45)
        .HasFieldSubsequence({ "Transform", "Single", "Single" }, /*maxGap=*/3)
        .PreferFieldType("UnityEngine.Camera", 2.0f)
        .PreferMethod(Sx::MethodQuery{}.Returns("Void").ContainsParamType("Single"), 2.0f),
    /*minScore=*/0.60f, /*minMargin=*/0.15f);

// Find an obfuscated enum purely by its integer values, and a field by neighbors
Sx::Class dmgEnum = Sx::Domain::Current().FindClass(
    Sx::ClassQuery{}.IsEnum(true).HasEnumValues({ 0, 1, 2, 4 }).AcrossAllImages().Unique());
Sx::Field ammo = weaponCls.FindField(
    Sx::FieldQuery{}.Type("Int32").Between(Sx::FieldQuery{}.Type("Single"), Sx::FieldQuery{}.Type("Boolean")).Nth(0));
```

| Builder | Key Predicates | Execution |
|---|---|---|
| `Sx::ClassQuery` | `Namespace`, `Name`, `Inherits`, `Implements`, `HasFieldType`, `HasField`, `HasFieldCount`, `FieldCountRange`, `HasFieldMultiset`, `HasFieldSubsequence`, `HasMethod`, `IsEnum`, `IsValueType`, `IsInterface`, `IsAbstract`, `ReferencedByFieldOf`, `ReferencesClass`, `DeclaringClass`, `HasNested`, `HasEnumValues`, `AcrossAllImages`, `Unique`, `PreferFieldType`/`PreferMethod`/`PreferInherits`/`PreferFieldCountNear` | `Find(img)`, `FindAll(img)`, `FindBest([img,] minScore, minMargin)` (`ScoredClassMatch`), `FindTopK([img,] k)`, `Matches(cls)`, `Score(cls)` |
| `Sx::FieldQuery` | `Name`, `Type`, `TypeClass`, `TypeMatches(ClassQuery)`, `GenericArg(i, type)`, `IsStatic`, `Offset`, `Access`, `Pattern`, `PatternContains`, `Between(before, after)`, `Nth(i)`, `Unique` | `Find(cls)`, `FindAll(cls)`, `Matches(field)` |
| `Sx::MethodQuery` | `Name`, `Returns`, `ReturnsClass`, `Params({...})`, `ParamCount`, `ParamCountRange(min, max)`, `ContainsParamType`, `IsStatic`, `IsVirtual`, `Access`, `Pattern`, `PatternContains`, `Nth(i)`, `Unique` | `Find(cls)`, `FindAll(cls)`, `Matches(method)` |

---

## 5. Typed Game Class Wrappers (`API/Mirror.hpp`)

`Mirror.hpp` lets you declare C++ structs that look and feel like C# classes with cached offsets, direct method calls, inheritance, and zero size overhead (`sizeof == void*`). It is mainly used to write clean, readable mod code that also works directly inside `Sx::List<Enemy>` and `Sx::Array<Enemy>`. → Full guide: [Sx::Mirror](features/api/Mirror.md)

```cpp
struct Enemy : Sx::Mirror<Enemy, Sx::Unity::Component> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll",
        Sx::ClassQuery{}.Inherits("UnityEngine.MonoBehaviour").HasFieldSubsequence({"Single", "Single"}, 2).Unique())
    SX_MIRROR_FIELD(float, Health, Sx::FieldQuery{}.Type("Single").Nth(0))
    SX_MIRROR_STATIC_FIELD(int32_t, AliveCount, "AliveCount")
    SX_MIRROR_METHOD(void, TakeDamage, (float amount), "TakeDamage")
    SX_MIRROR_PROPERTY(float, MoveSpeed, "MoveSpeed")
};
struct BossEnemy : Sx::Mirror<BossEnemy, Enemy> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.BossEnemy")
    SX_MIRROR_FIELD(int32_t, Phase, "currentPhase")
};
for (Enemy e : enemyList) {               // Works directly with Sx::List<Enemy>
    if (!e || !e.IsInstance()) continue;
    e.Set_Health(1.0f); (void)e.Try_TakeDamage(5.0f);
    if (BossEnemy boss = e.As<BossEnemy>()) { int p = boss.Phase(); }
}
```

| Macro / Type | What it generates / provides |
|---|---|
| `Sx::Mirror<Derived, Base>` | `IsInstance()`, `Is<T>()`, `As<T>()`, `Cast(obj)`, `New(callCtor)`, `AsObject()`, `AsBase()`, automatic `TypeMap` support |
| `SX_MIRROR_CLASS` / `SX_MIRROR_CLASS_RESOLVER` | `ClassBinding()` (`MirrorClass<Derived>`), `StaticClass()` |
| `SX_MIRROR_FIELD` / `SX_MIRROR_STATIC_FIELD` | `Name()`, `Set_Name(val)`, `Field_Name()` (`MirrorField<T>` / `MirrorStaticField<T>`) |
| `SX_MIRROR_METHOD` / `SX_MIRROR_STATIC_METHOD` | `Name(...)` (direct call), `Try_Name(...)` (`InvokeResult`), `Method_Name()` (`MirrorMethod<Sig>`); supports C++ overloads and C# `ref`/`out` `ByRef` args |
| `SX_MIRROR_PROPERTY` / `SX_MIRROR_STATIC_PROPERTY` | `Name()`, `Set_Name(val)`, `Prop_Name()` (`MirrorProperty<T>`) |

- **Must know:** Never add non-static data members to a `Mirror` struct (it must stay `sizeof(void*)`). When `SX_DEBUG_CHECKS == 1`, `MirrorMethod` and `MirrorProperty` check your C++ signature against IL2CPP automatically on first bind.

---

## 6. Cached Bindings, Fallbacks & Patch-Day Reports (`Core/Bindings.hpp`)

`Bindings.hpp` provides lock-free, 3-state (`BindState::{Unresolved, Resolved, Failed}`) cached handles with fallback chains and startup health reports. It is mainly used when you want standalone global/static bindings with ordered fallbacks and automatic patch-day diagnostics when a game update renames symbols. → Full guide: [Bindings](features/core/Bindings.md)

```cpp
static Sx::BoundClass               g_player("Assembly-CSharp.dll", "Game", "Player");
static Sx::BoundField<float>        g_hp(g_player, "health");
static Sx::BoundMethod<void(float)> g_heal(g_player, "Heal", 1);

void InitBindings() {
    Sx::ResolveChain<FieldInfo*> hpFallbacks;
    hpFallbacks.ThenField(g_player, "m_Health")
               .Then([] { return Sx::Class(g_player.Raw()).FindField(Sx::FieldQuery{}.Type("Single").Nth(0)); });

    Sx::BindingSet set;
    set.Add(g_player, "Player")
       .Add(g_hp,     "Player.health", std::move(hpFallbacks), Sx::ExpectedStatic::Instance)
       .Add(g_heal,   "Player.Heal",   Sx::ExpectedStatic::Instance);

    if (auto report = set.ResolveAll(); !report.AllOk())
        SX_LOG_WARN("Bind", "\n%s", report.Format().c_str()); // Prints top-3 closest matches
}
```

| Type | Key APIs | What it does |
|---|---|---|
| `Sx::BoundClass` | Ctors `(asm, ns, cls)` / `(nsOrAsm, cls)` / `(full)` / `(chain)` / `(fn)`, `.Or(...)`, `Raw()`, `Valid()`, `State()`, `Reset()` | Atomic cached `Il2CppClass*` |
| `Sx::BoundField<T>` | Ctors `(owner, name)` / `(owner, fn)` / `(chain)`, `.Or(...)`, `Offset()`, `IsStatic()`, `Ptr(obj)`, `Get(obj)`, `Set(obj, v)` (GC barrier), `GetStatic()`, `SetStatic(v)` | Atomic cached field offset and typed accessor (rejects `std::string_view` / `char*` at compile time) |
| `Sx::BoundMethod<Ret(Args...)>` | Ctors `(owner, name, argCount)` / `(owner, fn)` / `(chain)`, `.Or(...)`, `CallDirect(obj, ...)`, `CallDirectStatic(...)`, `CallVirtual(obj, ...)`, `TryInvoke(obj, ...)`, `TryInvokeStatic(...)`, `Invoke(...)`, `InvokeEx(obj, &exc, ...)`, `InvokeStatic(...)` | Dual-path method calls (including `ByRef` `T&` args): fast direct/virtual calls or exception-safe managed calls |
| `Sx::ResolveChain<PtrT>` | `Then(fn)`, `ThenName(...)`, `ThenField(owner, name)`, `ThenMethod(owner, name, argc)`, `Resolve()` | Reusable ordered list of fallback resolvers |
| `Sx::BindingSet` & `BindingHealthReport` | `Add(binding, label, [chain,] [ExpectedStatic])`, `ResolveAll()`, `ResetAll()`, `report.AllOk()`, `report.Format()` | Batch-resolves bindings, checks ABI & static flags, lists top-3 closest candidates on failure, and works with `Sx::Profile` ([GettingStarted.md](GettingStarted.md)) |

- **Must know:** Calling `BoundField::Ptr()`, `Get()`, or `Set()` on a static field logs an error and returns null/default safely — always use `GetStatic()` / `SetStatic()` for static fields.

---

## 7. Related Features

| Feature | Connects To | Guide |
|---|---|---|
| `Domain` → `Assembly` → `Image` → `Class` → `Field`/`Method`/`Property`/`Event` | Direct metadata navigation & invocation | Sections 2–3 above |
| `Query` + `MetadataIndex` + `NameClassifier` | Obfuscation-resilient discovery (BeeByte, updates) | Section 4 above · [Dumpers.md](Dumpers.md) |
| `Mirror` ↔ `TypeMap` & Collections | Use `Sx::List<Enemy>`, `Sx::Array<Enemy>`, `Sx::GcRoot` | Section 5 above · [ManagedTypesAndGC.md](ManagedTypesAndGC.md) |
| `Bindings` & `BindingSet` ↔ `Profile` | Cached lookups, fallbacks, JSON hotfixes | Section 6 above · [GettingStarted.md](GettingStarted.md) |
| `Method` ↔ Hooks & Binary Scanning | Hook resolved methods or recover stripped metadata/exports | [Hooking.md](Hooking.md) · [BinaryAnalysis.md](BinaryAnalysis.md) |
