# API, Reflection, Declarative Mirror, Bindings & Query v2 Reference

This is the complete reference guide to the **API & Reflection Subsystem** (`include/SxIL2CPP/API/*.hpp` — all **15 headers**, pulled in by [`api.h`](../api.h)) plus **`Core/Bindings.hpp`** (`BoundClass`, `BoundField<T>`, `BoundMethod<Ret(Args...)>`, `ResolveChain<PtrT>`, `BindingSet`, `BindingHealthReport`).

Every type in this layer lives in `namespace Sx`, is null-safe on every method, and registers internal caches (`Image`, `FlatClassTable`, `Method::Inflate`, `MetadataIndex`, `NameClassifier`, `Bindings`, `Mirror`) with `Core/CacheRegistry.hpp` (`Sx::RegisterShutdownHook`) so `Sx::Shutdown()` resets everything cleanly.

> **See also:** [APIReference.md](APIReference.md) (master symbol index) · [GettingStarted.md](GettingStarted.md) (`Core/*` & `config.h`) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md) (`System/*` & GC safety) · [BinaryAnalysis.md](BinaryAnalysis.md) (offline/live binary & `global-metadata.dat` analysis) · [Dumpers.md](Dumpers.md) (1:1 pattern parity & `sdkgen`) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) (`Profile` hotfixes & live explorer) · [API & Reflection MOC](../obsidian_vault/03%20-%20API%20&%20Reflection/_API%20&%20Reflection%20MOC.md)

---

## 1. Handle Taxonomy & Memory Invariants

Understanding the three categories of types in `api.h` prevents lifetime and performance mistakes:

| Category | Types | Underlying Storage | `sizeof` / Copyability | Lifetime & GC Rules |
|---|---|---|---|---|
| **VM Metadata Value Handles** | `Domain`, `Assembly`, `Image`, `Class`, `Type`, `Field`, `Method`, `Property`, `Event` | Immortal IL2CPP VM pointers (`Il2CppClass*`, `FieldInfo*`, `const MethodInfo*`, etc.) | `sizeof(void*)`, trivially copyable, `constexpr` | Immortal for the initialized runtime session; safe to copy freely and cache until `Sx::Shutdown()`. |
| **Managed Heap Handles (`ManagedHandle`)** | `Object`, `Exception`, `Mirror<Derived, Base>` | GC-tracked heap pointers (`Il2CppObject*`, `Il2CppException*`) inheriting `Sx::ManagedHandleTag` | `sizeof(void*)`, trivially copyable | **Non-owning!** Safe on attached-thread stacks for the current call/frame; root with `Sx::GcRoot<T>` / `GcPinned<T>` (or `UnityObjectPtr<T>` for Unity objects) to persist across frames. See [ManagedTypesAndGC.md](ManagedTypesAndGC.md). |
| **Atomic Caches, Index & Query Engines** | `BoundClass`, `BoundField<T>`, `BoundMethod<Sig>`, `BindingSet`, `MirrorClass`, `MirrorField`, `MirrorStaticField`, `MirrorMethod`, `MirrorProperty`, `MetadataIndex`, `NameClassifier`, `ClassQuery`, `FieldQuery`, `MethodQuery` | 3-state atomic slots, intrusive teardown nodes, `<4 MiB` flat CSR arenas, value-semantic query builders | Bindings/Mirror descriptors are non-copyable atomic caches; Query builders are copyable/movable value objects | Hot paths are **lock-free** (`std::memory_order_acquire`); all caches auto-reset on `Sx::Shutdown()`. |

All 11 handle types (`Domain`..`Exception`) share the uniform handle contract:
- Default `constexpr` null constructor + `explicit` raw-pointer constructor
- `.Raw()` (typed underlying pointer), `.Valid()`, `explicit operator bool()`, and defaulted `operator==` (with C++20 synthesized `!=`).

---

## 2. Reflection Cross-Reference Matrix

Use this matrix to navigate relationships across all 15 `API/*.hpp` headers and `Core/Bindings.hpp`:

| Type / Subsystem | Header | Navigates To / Produces | Consumed By / Interops With | Vault Deep-Dive |
|---|---|---|---|---|
| **`Sx::Domain`** | `API/Domain.hpp` | `Assembly` (`Assemblies`, `OpenAssembly`), `Image` (`FindImage`), `Class` / `ScoredClassMatch` (`FindClass`, `FindClasses`, `FindBestClass`) | Entry point from `Sx::Init()` (`Domain::Current()`); accelerates queries via `MetadataIndex` | [Domain](../obsidian_vault/03%20-%20API%20&%20Reflection/Domain.md) |
| **`Sx::Assembly`** | `API/Assembly.hpp` | `Image` (`GetImage`), assembly `Name()` | Returned by `Domain::Assemblies()` / `OpenAssembly()` and `Image::GetAssembly()` | [Assembly](../obsidian_vault/03%20-%20API%20&%20Reflection/Assembly.md) |
| **`Sx::Image`** | `API/Image.hpp` | `Assembly` (`GetAssembly`), `Class` (`ClassAt`, `GetClass`, `Class`, `ForEachClass`, `FindClass`, `FindClasses`) | Static shortcuts `Corlib()`, `AssemblyCSharp()`, `UnityCore()`, `Find()`, `All()`; feeds `ClassQuery` & `MirrorClass` | [Image](../obsidian_vault/03%20-%20API%20&%20Reflection/Image.md) |
| **`Sx::Class`** | `API/Class.hpp` | `Image`, `Type`, `Field` (`Fields`, `FieldsSpan`, `Field*`, `FindField`), `Method` (`Methods`, `MethodsSpan`, `Method*`, `FindMethod`), `Property`, `Event`, `Object` (`Instantiate`), inflated `Class` (`Inflate`), 24 `WellKnown::*` | Core hub connecting `Image` ↔ members ↔ `Object` ↔ `Query` ↔ `MetadataIndex` ↔ `Mirror` ↔ `TypeMap` | [Class](../obsidian_vault/03%20-%20API%20&%20Reflection/Class.md) |
| **`Sx::Type`** | `API/Type.hpp` | `Class` (`GetClass`), `Object` (`ReflectionObject`), `TypeEnum` (`Kind`), `PatternFullName()`, `IsObfuscated`, `PatternFormat` | Returned by `Class::GetType`, `Field::GetType`, `Method::ReturnType`/`ParamType`, `Event::GetType`; drives `Query` & `DebugChecks` | [Type](../obsidian_vault/03%20-%20API%20&%20Reflection/Type.md) |
| **`Sx::Field`** | `API/Field.hpp` | `Type`, `Class` (`Parent`), canonical `Pattern()`, typed reads/writes (`Ptr`/`Ref`/`Get`/`Set`/`GetStatic`/`SetStatic`) | Auto-applies `GcWriteField` & UTF-8 string marshaling; returned by `Class::Field*`, `Object::Field`, `FieldQuery::Find` | [Field](../obsidian_vault/03%20-%20API%20&%20Reflection/Field.md) |
| **`Sx::Method`** | `API/Method.hpp` | `Class` (`DeclaringClass`), `Type` (`ReturnType`/`ParamType`), `Object` (`ReflectionObject`), `InvokeResult<R>` (`TryRuntimeInvoke`), `VA()`/`RVA()` (PAC-stripped), inflated `Method` | Direct zero-boxing `Invoke<R>` (handles Unity `<2021.2` dummy `this`); hooked by `SmartRouter` ([Hooking.md](Hooking.md)) & verified by `VerifyDirectCallAbi` | [Method](../obsidian_vault/03%20-%20API%20&%20Reflection/Method.md) |
| **`Sx::Property`** | `API/Property.hpp` | `Class` (`Parent`), `Method` (`Getter`, `Setter`), typed `Get<T>`/`Set<T>` | Returned by `Class::Property`/`Properties`; backs `Object::Prop`/`SetProp` & `MirrorProperty<T>` | [Property](../obsidian_vault/03%20-%20API%20&%20Reflection/Property.md) |
| **`Sx::Event`** | `API/Event.hpp` | `Type`, `Class` (`Parent`), `Method` (`Adder`, `Remover`, `Raiser`), `Subscribe`/`Unsubscribe` | Pairs with zero-JIT `ManagedCallback` & RAII `EventSubscription` in [ManagedTypesAndGC.md](ManagedTypesAndGC.md) | [Event](../obsidian_vault/03%20-%20API%20&%20Reflection/Event.md) |
| **`Sx::Object`** | `API/Object.hpp` | `Class` (`GetClass`), `Field`, dynamic `GetField`/`SetField`, `Prop`/`SetProp`, `Call`/`TryCall`, `Box`/`Unbox` | Base `ManagedHandle` for `Mirror`, `String`, `Array`, `List`, `Dictionary`, `Collections`, `Delegate`, `UnityObject` | [Object](../obsidian_vault/03%20-%20API%20&%20Reflection/Object.md) |
| **`Sx::Exception` & `InvokeResult<R>`** | `API/Exception.hpp` | `Message()`, `StackTrace()`, `Format()`, `AsObjectRaw()`; `InvokeResult<R>` / `<void>` | Returned by `Method::TryRuntimeInvoke`, `Object::TryCall`, `BoundMethod::TryInvoke`, `MirrorMethod::TryInvoke`, `Class::Instantiate` | [Exception](../obsidian_vault/03%20-%20API%20&%20Reflection/Exception.md) |
| **Query v2 (`ClassQuery` / `FieldQuery` / `MethodQuery`)** | `API/Query.hpp` | `ClassQuery` → `Class`/`ScoredClassMatch`; `FieldQuery` → `Field`; `MethodQuery` → `Method` | Uses `MetadataIndex` & `NameClassifier`; consumed by `Domain`, `Image`, `Class`, `Mirror`, and `Bindings` | [Query v2](../obsidian_vault/03%20-%20API%20&%20Reflection/Query%20v2.md) |
| **`Sx::MetadataIndex`** | `API/MetadataIndex.hpp` | Reverse-edge `Class` vectors (`DerivedClasses`, `Implementers`, `ClassesWithFieldOfType`, `NestedClassesOf`) + `AllClasses()` span | `<4 MiB` lazy CSR graph automatically accelerating `ClassQuery` relational & inheritance predicates | [MetadataIndex](../obsidian_vault/03%20-%20API%20&%20Reflection/MetadataIndex.md) |
| **`Sx::NameClassifier`** | `API/NameClassifier.hpp` | `ObfuscationReason`, `IsLikelyObfuscated`, `SemanticObfTag` (`OBF_CLASS`..`OBF_ENUM`), custom rule hook | Zero-alloc ASCII+Unicode obfuscator detector powering `Query` v2 without altering canonical `Pattern()` `"nullptr"` parity | [NameClassifier](../obsidian_vault/03%20-%20API%20&%20Reflection/NameClassifier.md) |
| **`Sx::Mirror`** | `API/Mirror.hpp` | Zero-overhead `Mirror<Derived, Base>` handles + atomic `MirrorClass`/`Field`/`StaticField`/`Method`/`Property` + `SX_MIRROR_*` macros | Auto-integrates with `Sx::System::TypeMapTraits` (`Array<Player>`, `List<Player>`, `Dictionary<K, Player>`) and `SX_DEBUG_CHECKS` ABI verifier | [Mirror](../obsidian_vault/03%20-%20API%20&%20Reflection/Mirror.md) |
| **Bindings v2 (`BoundClass` / `BindingSet`)** | `Core/Bindings.hpp` | `BoundClass`, `BoundField<T>`, `BoundMethod<Sig>`, `ResolveChain<PtrT>`, `BindingSet`, `BindingHealthReport` | Zero-`<functional>` 3-state atomic bindings with patch-day top-3 candidate diagnostics & `Sx::Profile` JSON caching/hotfix overrides | [Bindings & BindingSet](../obsidian_vault/02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) |

---

## 3. Complete API & Reflection Subsystem Reference (`include/SxIL2CPP/API/*.hpp`)

### 3.1 `Sx::Domain` (`API/Domain.hpp`)

> **See also:** [Domain](../obsidian_vault/03%20-%20API%20&%20Reflection/Domain.md) · [`Assembly`](#32-sxassembly-apiassemblyhpp) · [`Image`](#33-sximage-apiimagehpp) · [`Query` v2](#314-query-v2-apiqueryhpp)

Wraps `Il2CppDomain*`.

| Member / Method | Signature | Description |
|---|---|---|
| Constructors & Handle Ops | `Domain()`, `explicit Domain(Il2CppDomain*)`, `Raw()`, `Valid()`, `operator bool()`, `operator==` | Standard pointer-sized value handle. |
| `Current()` | `static Domain Current() noexcept` | Returns the active IL2CPP root domain (`Sx::RawDomain()` / `il2cpp_domain_get()`). |
| `Assemblies()` | `std::vector<Assembly> Assemblies() const` | Enumerates all loaded managed assemblies in the domain. |
| `OpenAssembly(name)` | `Assembly OpenAssembly(std::string_view name) const` | Opens/finds a loaded assembly by name (with or without `.dll`). |
| `FindImage(name)` | `Image FindImage(std::string_view name) const` | Finds a loaded `Image` by name across domain assemblies. |
| `FindClass(q)` | `Class FindClass(const ClassQuery& q) const` | Executes a cross-image `ClassQuery` (accelerated via `MetadataIndex`); returns invalid `Class{}` if `Unique()` is set and `!= 1` match. |
| `FindClasses(q)` | `std::vector<Class> FindClasses(const ClassQuery& q) const` | Returns all classes matching `q` across all loaded images. |
| `FindBestClass(q, minScore, minMargin)` | `ScoredClassMatch FindBestClass(const ClassQuery& q, float minScore = 0.5f, float minMargin = 0.1f) const` | Runs weighted fuzzy scoring across all images, rejecting matches below `minScore` or ambiguous near-ties with `score - runnerUpScore < minMargin`. |

---

### 3.2 `Sx::Assembly` (`API/Assembly.hpp`)

> **See also:** [Assembly](../obsidian_vault/03%20-%20API%20&%20Reflection/Assembly.md) · [`Domain`](#31-sxdomain-apidomainhpp) · [`Image`](#33-sximage-apiimagehpp)

Wraps `const Il2CppAssembly*`.

| Member / Method | Signature | Description |
|---|---|---|
| Constructors & Handle Ops | `Assembly()`, `explicit Assembly(const Il2CppAssembly*)`, `Raw()`, `Valid()`, `operator bool()`, `operator==` | Standard pointer-sized value handle. |
| `GetImage()` | `Image GetImage() const noexcept` | Returns the `Il2CppImage*` belonging to this assembly. |
| `Name()` | `std::string_view Name() const noexcept` | Returns the assembly/image name view (empty view if null). |

---

### 3.3 `Sx::Image` (`API/Image.hpp`)

> **See also:** [Image](../obsidian_vault/03%20-%20API%20&%20Reflection/Image.md) · [`Class`](#34-sxclass-apiclasshpp) · [`Domain`](#31-sxdomain-apidomainhpp)

Wraps `const Il2CppImage*`. All static image lookups (`Find`, `Corlib`, `AssemblyCSharp`, `UnityCore`) are thread-safe cached and cleared automatically on `Sx::Shutdown()`.

| Member / Method | Signature | Description |
|---|---|---|
| Constructors & Handle Ops | `Image()`, `explicit Image(const Il2CppImage*)`, `Raw()`, `Valid()`, `operator bool()`, `operator==` | Standard pointer-sized value handle. |
| `Find(name)` | `static Image Find(std::string_view name)` | Finds an image by name (tolerating presence or omission of `.dll`). |
| `All()` | `static std::vector<Image> All()` | Returns all loaded images across the current domain. |
| `Corlib()` / `AssemblyCSharp()` / `UnityCore()` | `static Image Corlib()` / `AssemblyCSharp()` / `UnityCore()` | Cached shortcuts for `mscorlib.dll`, `Assembly-CSharp.dll`, and `UnityEngine.CoreModule.dll`. |
| `Name()` / `FileName()` / `GetAssembly()` | `std::string_view Name() const noexcept` / `FileName() const noexcept` / `Assembly GetAssembly() const noexcept` | Image metadata & owning `Assembly`. |
| `ClassCount()` / `ClassAt(index)` | `size_t ClassCount() const noexcept` / `Class ClassAt(size_t index) const noexcept` | Direct indexed iteration over all classes defined in the image. |
| `GetClass(ns, name)` | `Class GetClass(std::string_view ns, std::string_view name) const` | Exact namespace + class name lookup (`il2cpp_class_from_name`). |
| `Class(fullName)` | `Class Class(std::string_view fullName) const` | Resolves `"Namespace.Name"`, `"Name"`, and nested paths using **`.`**, **`/`**, or **`+`** separators (e.g. `"Game.Player+Stats"`, `"Game.Player/Stats"`, `"Game.Player.Stats"`). |
| `ForEachClass(cb)` | `template <typename Fn> void ForEachClass(Fn&& cb) const` | Iterates all valid classes in the image; if `cb(Sx::Class)` returns a `bool`-convertible value, returning `false` stops early. |
| `FindClass(query)` / `FindClasses(query)` | `Class FindClass(const ClassQuery& query) const` / `std::vector<Class> FindClasses(const ClassQuery& query) const` | Evaluates `ClassQuery` scoped to this image (or all images if `query.AcrossAllImages()` is set). |

---

### 3.4 `Sx::Class` (`API/Class.hpp`)

> **See also:** [Class](../obsidian_vault/03%20-%20API%20&%20Reflection/Class.md) · [`Type`](#35-sxtype--canonical-obfuscation-patterns-apitypehpp) · [`Field`](#36-sxfield-apifieldhpp) · [`Method`](#37-sxmethod-apimethodhpp) · [`Object`](#310-sxobject-apiobjecthpp) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md) (`TypeMap`)

Wraps `Il2CppClass*`. Hot-path field/method enumeration and lookup are backed by a **lock-free open-addressed `FlatClassTable`** (zero IL2CPP internal mutex contention, zero copies via `FieldsSpan()`/`MethodsSpan()`, valid until `Sx::Shutdown()`).

| Group | Signatures | Description |
|---|---|---|
| **Constructors & Handle Ops** | `Class()`, `explicit Class(Il2CppClass*)`, `explicit Class(const Il2CppClass*)`, `Raw()`, `Valid()`, `operator bool()`, `operator==` | Accepts mutable or `const Il2CppClass*`. |
| **Names & Hierarchy** | `Name()`, `Namespace()`, `FullName()`, `Parent()`, `DeclaringType()`, `GetImage()`, `Parents()`, `Interfaces()`, `NestedClasses()`, `NestedClass(name)` | Full type lineage, owning image, implemented interfaces, and nested type traversal. |
| **Type Relations** | `IsAssignableFrom(Class other)`, `IsSubclassOf(Class base, bool checkInterfaces = false)`, `Implements(Class iface)` | Recursive hierarchy & interface implementation checks. |
| **Flags & Layout** | `Flags()`, `IsValueType()`, `IsEnum()`, `IsInterface()`, `IsAbstract()`, `IsGeneric()`, `IsInflated()`, `InstanceSize()`, `ElementClass()`, `GetType()` / `Type()`, `StaticFieldData()`, `EnsureStaticInit()` | Metadata flags (`TypeAttr`), instance byte size, array/pointer element class, `Il2CppType*`, static field block, and `il2cpp_runtime_class_init`. |
| **Zero-Copy Metadata Spans** | `std::span<FieldInfo* const> FieldsSpan() const noexcept`, `std::span<const MethodInfo* const> MethodsSpan() const noexcept` | Lock-free immutable spans backed by `FlatClassTable` (valid until `Sx::Shutdown()`). |
| **Member Enumeration** | `Fields()`, `Methods()`, `Properties()`, `Events()` | Returns `std::vector<Sx::Field/Method/Property/Event>`. |
| **Field Lookup** | `Field(name, includeInherited = true)`, `Field(size_t index)`, `FieldByOffset(offset, isStatic = false)`, `FieldByPattern(pattern)`, `FieldByPatternContains(fragment)`, `FindField(const FieldQuery&)`, `FieldPattern()` | Name, index, exact offset, canonical pattern (1:1 dumper parity), and `FieldQuery` lookup. |
| **Method Lookup** | `Method(name, argCount = -1, includeInherited = true)`, `Method(size_t index)`, `MethodByPattern(pattern, additionalIndex = 0)`, `MethodByPatternContains(fragment, additionalIndex = 0)`, `FindMethod(const MethodQuery&)` | Name (+ optional arity), index, canonical pattern (+ overload occurrence index `additionalIndex`), and `MethodQuery` lookup. |
| **Property & Event Lookup** | `Property(name, includeInherited = true)`, `Event(name, includeInherited = true)` | Looks up properties and events walking base classes when `includeInherited == true`. |
| **Instantiation & Generics** | `Instantiate(bool callCtor = true)`, `Instantiate(bool callCtor, Sx::Exception& outException)`, `Class Inflate(std::span<const Class> typeArgs) const` | Allocates managed instances via `il2cpp_object_new` (+ optional `.ctor` with exception capture); inflates open generic classes (e.g. `List`1` + `{Int32}` → `List<int>`). |
| **`Class::WellKnown` (24 cached BCL shortcuts)** | `Void`, `Int32`, `UInt32`, `Int64`, `UInt64`, `Int16`, `UInt16`, `SByte`, `Byte`, `Char`, `Single`, `Double`, `Boolean`, `IntPtr`, `UIntPtr`, `String`, `Object`, `Type`, `List`, `Dictionary`, `Delegate`, `MulticastDelegate`, `Array`, `Exception` | Lazily resolved from `mscorlib.dll` and cleared automatically on `Sx::Shutdown()`. |

---

### 3.5 `Sx::Type` & Canonical Obfuscation Patterns (`API/Type.hpp`)

> **See also:** [Type](../obsidian_vault/03%20-%20API%20&%20Reflection/Type.md) · [Obfuscation & Pattern Matching](../obsidian_vault/01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) · [Dumpers.md](Dumpers.md)

Wraps `const Il2CppType*`. Also defines the canonical obfuscation helpers whose output is locked **byte-for-byte** with `Sx::Dumper::Advanced` and `Sx::Dumper::Json`:

- **`bool Sx::IsObfuscated(std::string_view sv) noexcept`**: Returns `true` if any byte is `< 0x20` or `>= 0x7F` (non-ASCII / control characters).
- **`std::string Sx::PatternFormat(std::string_view sv)`**: Replaces obfuscated identifiers with `"nullptr"` while preserving readable BCL/Unity names.

| Group | Signatures | Description |
|---|---|---|
| **Handle Ops & Kind** | `Type()`, `explicit Type(const Il2CppType*)`, `Raw()`, `Valid()`, `operator bool()`, `operator==`, `Equals(Type other)`, `TypeEnum Kind()` | Underlying `TypeEnum` classification (`Core/Types.hpp`). |
| **20 Type Predicates** | `IsVoid()`, `IsBoolean()`, `IsChar()`, `IsInt()`, `IsFloat()`, `IsDouble()`, `IsString()`, `IsObject()`, `IsArray()`, `IsSzArray()`, `IsMultiDimArray()`, `IsGenericInst()`, `IsInflated()` (alias), `IsGeneric()`, `IsByRef()`, `IsPointer()`, `IsStatic()`, `IsValueType()`, `IsEnum()`, `IsClass()` | Null-safe ECMA-335 / IL2CPP type predicates distinguishing `T[]` (`SzArray`) vs. `T[,]` (`MultiDimArray`) vs. `T*` (`Pointer`) vs. `ref T` (`ByRef`). |
| **Conversions** | `Class GetClass() const noexcept`, `Object ReflectionObject() const noexcept` | Resolves `Il2CppClass*` (`il2cpp_class_from_type`) or `System.Type` runtime object (`il2cpp_type_get_object`). |
| **Naming & Patterns** | `Name()`, `FullName()`, `PatternFullName()`, `RawName()` | `PatternFullName()` strips multi-digit generic arities (`` `10 ``..`` `17 ``), walks full `DeclaringType` chains, maps enums to `"ENUM"`, open generic parameters (`Var`/`MVar`) to `"nullptr"`, preserves ByRef (`&`), and formats `T[]`/`T[,]`/`T*`. |

**Canonical Pattern Formats (1:1 Dumper Parity, unquoted):**
- `Field::Pattern()`: `{<access>, <PatternType>, <NameOrNullptr>}` — e.g. `{private, Single, health}`, `{private, Single, nullptr}`, `{public static, List<nullptr>, nullptr}`
- `Method::Pattern()`: `{<access>, <ReturnPatternType>, <NameOrNullptr>, {<Param1>, ...}}` — e.g. `{public, Void, TakeDamage, {Single}}`, `{public, Void, nullptr, {Single, Vector3}}`
- `Class::FieldPattern()`: `{{<field0>}, {<field1>}, ...}`

---

### 3.6 `Sx::Field` (`API/Field.hpp`)

> **See also:** [Field](../obsidian_vault/03%20-%20API%20&%20Reflection/Field.md) · [`BoundField<T>`](#4-bindings-v2-resolvechain--bindingset-corebindingshpp) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md) (`GcWriteField`)

Wraps `FieldInfo*`. All instance/static accessors accept raw pointers (`Il2CppObject*`), `GcRoot`/`GcPinned`, or any `Sx::ManagedHandle` (`Object`, `String`, `Array`, `List`, `Dictionary`, `Unity::*`, `Mirror` subclasses).

| Group | Signatures | Description |
|---|---|---|
| **Handle & Metadata** | `Raw()`, `Valid()`, `operator bool()`, `operator==`, `Name()`, `GetType()` / `Type()`, `Parent()`, `Offset()`, `Flags()`, `IsStatic()`, `IsLiteral()` / `IsConst()`, `IsReadonly()`, `IsPrivate()`, `IsPublic()`, `AccessName()`, `Pattern()`, `Dump()` | Full field metadata, offset in bytes, ECMA-335 `FieldAttr` helpers, and canonical pattern. |
| **Instance Access** | `T* Ptr<T>(const Obj& inst)`, `T& Ref<T>(const Obj& inst)`, `T Get<T>(const Obj& inst)`, `void Set<T>(const Obj& inst, const T& value)` | `Ptr` returns `nullptr` for static/null fields. `Ref` falls back to a zeroed `thread_local T` if invalid. `Get<std::string>` decodes UTF-16→UTF-8; `Get<ManagedHandle>` wraps raw pointer. **`Set<T>` automatically calls `Sx::GcWriteField()` for every pointer, `ManagedHandle`, `GcRoot`/`GcPinned`, `nullptr`, and C++ string (`const char*`/`string_view`/`string`)!** |
| **Static / Literal Access** | `T GetStatic<T>() const`, `void SetStatic<T>(const T& value) const noexcept` | Uses `il2cpp_field_static_get_value` / `il2cpp_field_static_set_value` with automatic `ManagedHandle` and UTF-8 string conversion. |

---

### 3.7 `Sx::Method` (`API/Method.hpp`)

> **See also:** [Method](../obsidian_vault/03%20-%20API%20&%20Reflection/Method.md) · [`Exception` & `InvokeResult`](#311-sxexception--sxinvokeresultr-apiexceptionhpp) · [GettingStarted.md](GettingStarted.md) (`VerifyDirectCallAbi`, `MarshalScope`) · [Hooking.md](Hooking.md)

Wraps `const MethodInfo*`.

| Group | Signatures | Description |
|---|---|---|
| **Handle & Metadata** | `Raw()`, `Valid()`, `operator bool()`, `operator==`, `Name()`, `DeclaringClass()`, `GetClass()`, `ReturnType()`, `ParamCount()`, `ParamType(uint32_t index)`, `ParamName(uint32_t index)`, `Flags()`, `ImplFlags()`, `IsStatic()`, `IsVirtual()`, `IsAbstract()`, `IsGeneric()`, `IsInflated()` | Complete method signature and `MethodAttr` inspection. |
| **Code Addresses & Formatting** | `Il2CppMethodPointer MethodPointer()`, `uintptr_t VA()`, `uintptr_t RVA()`, `AccessName()`, `Pattern()`, `Dump()` | `VA()` and `RVA()` strip `arm64e` PAC automatically (`SX_STRIP_PAC`). |
| **Reflection Interop** | `Object ReflectionObject() const noexcept`, `static Method FromReflection(Il2CppReflectionMethod*) noexcept` | Converts between `const MethodInfo*` and `System.Reflection.MethodInfo`. |
| **Direct Native Call** | `template <typename R, typename... Args> R Invoke(Args&&... args) const` | Zero-boxing call via `MethodInfo::methodPointer`. Automatically appends IL2CPP's trailing `const MethodInfo*`, prepends Unity `<2021.2`'s static dummy `this` (`Layout().staticMethodHasDummyThis`) when `IsStatic() && sizeof...(Args) == ParamCount()`, marshals `ManagedHandle`/`GcRoot`/C++ strings via `MarshalScope<kStrCount>`, and unwraps `R` (`ManagedHandle`, `std::string`, or value). For instance methods, pass `this` as the first argument. |
| **Exception-Safe Managed Call** | `template <typename R, typename Obj, typename... Args> InvokeResult<R> TryRuntimeInvoke(const Obj& instance, Args&&... args) const` | Invokes via `il2cpp_runtime_invoke`, capturing any managed exception in `InvokeResult<R>::Exception()` and unboxing value returns automatically. Pass `nullptr` as `instance` for static methods. |
| **Convenience Managed Call** | `template <typename R, typename Obj, typename... Args> R RuntimeInvoke(const Obj& instance, Args&&... args) const` | Wrapper over `TryRuntimeInvoke<R>` returning `R{}` on exception/failure. |
| **Generic Method Inflation** | `Method Inflate(std::span<const Sx::Class> typeArgs) const` | Inflates an open generic method (e.g., `GameObject.GetComponent<T>`), thread-safe cached and cleared on `Sx::Shutdown()`. |

---

### 3.8 `Sx::Property` (`API/Property.hpp`)

> **See also:** [Property](../obsidian_vault/03%20-%20API%20&%20Reflection/Property.md) · [`Method`](#37-sxmethod-apimethodhpp) · [`MirrorProperty<T>`](#315-declarative-sxmirror-apimirrorhpp)

Wraps `const PropertyInfo*`.

| Member / Method | Signature | Description |
|---|---|---|
| Handle & Metadata | `Raw()`, `Valid()`, `operator bool()`, `operator==`, `Name()`, `Parent()`, `Flags()` | Property name, declaring class, and flags. |
| Accessor Methods | `Method Getter() const noexcept`, `Method Setter() const noexcept` | Returns the underlying `get_*` / `set_*` `Sx::Method` handles. |
| Typed Helpers | `template <typename T, typename Obj> T Get(const Obj& instance) const`, `void Set(const Obj& instance, const T& value) const` | Invokes `Getter()` / `Setter()` via `RuntimeInvoke`. Pass `nullptr` as `instance` for static properties. |

---

### 3.9 `Sx::Event` (`API/Event.hpp`)

> **See also:** [Event](../obsidian_vault/03%20-%20API%20&%20Reflection/Event.md) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md) (`ManagedCallback` & `EventSubscription`)

Wraps `const EventInfo*`. Reads `EventInfo` directly without requiring missing IL2CPP C-API event exports.

| Member / Method | Signature | Description |
|---|---|---|
| Handle & Metadata | `Raw()`, `Valid()`, `operator bool()`, `operator==`, `Name()`, `GetType()` / `Type()`, `Parent()` | Event name, delegate `Type`, and declaring `Class`. |
| Accessor Methods | `Method Adder() const noexcept`, `Method Remover() const noexcept`, `Method Raiser() const noexcept` | Returns `add_*`, `remove_*`, and optional `raise_*` methods. |
| Subscription Helpers | `bool Subscribe(Object instance, Object delegate) const`, `bool Unsubscribe(Object instance, Object delegate) const` | Invokes `Adder()` / `Remover()` (pass empty `Object{}` for static events). For RAII auto-unsubscribing C++20 lambdas, prefer `Sx::EventSubscription::Subscribe(...)` ([ManagedTypesAndGC.md](ManagedTypesAndGC.md)). |

---

### 3.10 `Sx::Object` (`API/Object.hpp`)

> **See also:** [Object](../obsidian_vault/03%20-%20API%20&%20Reflection/Object.md) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md)

Wraps `Il2CppObject*` and inherits `Sx::ManagedHandleTag` (`static_assert` verified: `sizeof(Object) == sizeof(void*)`, trivially copyable, `ManagedHandle<Object>`).

| Member / Method | Signature | Description |
|---|---|---|
| Handle Ops | `Object()`, `explicit Object(Il2CppObject*)`, `Raw()`, `Valid()`, `operator bool()`, `operator==` | Standard non-owning `ManagedHandle`. |
| Runtime Type | `Class GetClass() const noexcept`, `bool Is(Class klass) const noexcept` | Runtime `il2cpp_object_get_class` and C# `is` assignability check. |
| Dynamic Field Access | `Field Field(std::string_view name) const`, `T GetField<T>(name) const`, `void SetField<T>(name, const T& value) const` | Dynamic field read/write (writes route through `Field::Set` → `GcWriteField`). |
| Dynamic Property Access | `T Prop<T>(name) const`, `void SetProp<T>(name, const T& value) const` | Dynamic property getter/setter invocation. |
| Dynamic Method Calls | `InvokeResult<R> TryCall<R = void>(methodName, Args&&... args) const`, `R Call<R = void>(methodName, Args&&... args) const` | Resolves `methodName` with `sizeof...(Args)` arity on `GetClass()` and calls `TryRuntimeInvoke<R>`. |
| Boxing & Unboxing | `T Unbox<T>() const noexcept`, `static Object Box<T>(Class valueTypeClass, const T& value) noexcept` | Boxes C++ value types (`il2cpp_value_box`) into managed `Il2CppObject*`, or unboxes (`il2cpp_object_unbox`) / reinterprets `ManagedHandle`s. |

---

### 3.11 `Sx::Exception` & `Sx::InvokeResult<R>` (`API/Exception.hpp`)

> **See also:** [Exception](../obsidian_vault/03%20-%20API%20&%20Reflection/Exception.md) · [`Method`](#37-sxmethod-apimethodhpp)

- **`Sx::Exception`** (inherits `ManagedHandleTag`, wraps `Il2CppException*`, `sizeof == void*`, trivially copyable):
  - `Raw()`, `Valid()`, `operator bool()`, `operator==`, `Il2CppObject* AsObjectRaw() const noexcept`
  - `std::string Message() const`, `std::string StackTrace() const`, `std::string Format() const` (uses `il2cpp_format_exception` / `il2cpp_format_stack_trace` with managed fallback).
- **`Sx::InvokeResult<R>`** and **`Sx::InvokeResult<void>`**:
  - Static factories: `Success(R value)` / `Success()`, `Failure(Sx::Exception exc = {})`
  - Inspection: `Ok()` (`ok_ && !exception_.Valid()`), `explicit operator bool()`, `HasException()`, `Value()` (`const&` / `&`, non-void only), `Sx::Exception Exception() const noexcept`.

---

### 3.12 `Sx::NameClassifier` (`API/NameClassifier.hpp`)

> **See also:** [NameClassifier](../obsidian_vault/03%20-%20API%20&%20Reflection/NameClassifier.md) · [Obfuscation & Pattern Matching](../obsidian_vault/01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md)

Zero-allocation obfuscation detector covering **both ASCII and Unicode obfuscators** (BeeByte uppercase/consonant names, `Il1O0o` confusables, high-entropy/bigram anomalies, non-ASCII, plus optional custom project rules).

| Symbol | Signature / Values | Description |
|---|---|---|
| `Sx::ObfuscationReason` | `None`, `NonAscii`, `ConfusableCharset`, `BeeBytePattern`, `EntropyAnomaly`, `UserRule` | `enum class : uint8_t` classification reason. |
| `Sx::CustomNameClassifier` | `using CustomNameClassifier = bool (*)(std::string_view name, void* userData);` | Project-specific rule callback. |
| `NameClassifier::Classify(name)` | `static ObfuscationReason Classify(std::string_view name) noexcept` | Classifies an identifier with zero heap allocations. |
| `NameClassifier::IsLikelyObfuscated(name)` / `Sx::IsLikelyObfuscated(name)` | `bool IsLikelyObfuscated(std::string_view name) noexcept` | Returns `Classify(name) != ObfuscationReason::None`. |
| `NameClassifier::SetCustomClassifier(fn, ud)` / `ClearCustomClassifier()` | `static void SetCustomClassifier(CustomNameClassifier fn, void* userData = nullptr) noexcept` | Registers/clears a custom predicate (auto-cleared on `Sx::Shutdown()` via `CacheRegistry`). |
| `NameClassifier::SemanticObfTag(cls)` / `Sx::SemanticObfTag(cls)` | `std::string_view SemanticObfTag(Class cls) noexcept` | Returns `"OBF_ENUM"`, `"OBF_DELEGATE"`, `"OBF_IFACE"`, `"OBF_STRUCT"`, or `"OBF_CLASS"` (or empty view if invalid) for `Query` v2 without altering canonical `Pattern()` `"nullptr"` parity. |

---

### 3.13 `Sx::MetadataIndex` (`API/MetadataIndex.hpp`)

> **See also:** [MetadataIndex](../obsidian_vault/03%20-%20API%20&%20Reflection/MetadataIndex.md) · [`Query` v2](#314-query-v2-apiqueryhpp)

Lazy, thread-safe (double-checked build), flat-arena **Compressed Sparse Row (CSR)** inverted metadata graph consuming **`< 4 MiB` even at 50,000+ classes** and auto-cleared on `Sx::Shutdown()`.

| Method (`Sx::MetadataIndex`) | Signature | Description |
|---|---|---|
| `EnsureBuilt()` / `IsBuilt()` | `static void EnsureBuilt()` / `static bool IsBuilt() noexcept` | Lazily builds or checks snapshot state. |
| `Rebuild()` / `Clear()` | `static void Rebuild()` / `static void Clear() noexcept` | Re-indexes all loaded assemblies / frees all arenas. |
| `DerivedClasses(parent, transitive)` | `static std::vector<Class> DerivedClasses(Class parent, bool transitive = true)` | All direct (or transitive) subclasses of `parent` in `O(degree)`. |
| `Implementers(iface)` | `static std::vector<Class> Implementers(Class iface)` | All classes implementing interface `iface`. |
| `ClassesWithFieldOfType(fieldType)` | `static std::vector<Class> ClassesWithFieldOfType(Class fieldType)` | All classes holding a field referencing `fieldType` (automatically unwraps arrays, pointers, and `GenericInst` type arguments). |
| `NestedClassesOf(declaring)` | `static std::vector<Class> NestedClassesOf(Class declaring)` | All nested types declared inside `declaring`. |
| `AllClasses()` / `ClassCount()` / `ApproxMemoryBytes()` | `std::span<Il2CppClass* const> AllClasses() noexcept` / `size_t ClassCount() noexcept` / `size_t ApproxMemoryBytes() noexcept` | Zero-copy contiguous class table and memory footprint diagnostics. |

---

### 3.14 `Query` v2 (`API/Query.hpp`)

> **See also:** [Query v2](../obsidian_vault/03%20-%20API%20&%20Reflection/Query%20v2.md) · [`MetadataIndex`](#313-sxmetadataindex-apimetadataindexhpp) · [`NameClassifier`](#312-sxnameclassifier-apinameclassifierhpp) · [Recipe - Surviving BeeByte Obfuscation & Game Updates](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md)

`Query` v2 provides fluent, obfuscation-resilient structural, relational, positional, enum-value, and weighted fuzzy query builders backed automatically by `MetadataIndex`.

#### `Sx::ScoredMatch<T>` & `Sx::ScoredClassMatch`

```cpp
template <typename T>
struct ScoredMatch {
    T     klass{};
    float score         = 0.0f;
    float runnerUpScore = 0.0f;

    [[nodiscard]] constexpr float Margin() const noexcept { return score - runnerUpScore; }
    [[nodiscard]] constexpr bool  Valid() const noexcept  { return static_cast<bool>(klass); }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return Valid(); }
};
using ScoredClassMatch = ScoredMatch<Class>;
```

#### `Sx::FieldQuery`

| Method | Signature | Description |
|---|---|---|
| `.Name(sv)` / `.Type(sv)` / `.TypeClass(cls)` | `FieldQuery&` | Match exact field name, type name/substring, or exact `Class` handle. |
| `.TypeMatches(ClassQuery)` | `FieldQuery&` | Match fields whose field type satisfies a nested `ClassQuery`! |
| `.GenericArg(argIndex, typeName)` | `FieldQuery&` | Match generic field types (e.g., `List<ItemData>`, `Dictionary<K, V>`) by type argument index. |
| `.IsStatic(bool)` / `.Offset(size_t)` / `.Access(sv)` | `FieldQuery&` | Filter by static flag, exact byte offset, or access specifier (`"public"`, `"private"`, etc.). |
| `.Pattern(sv)` / `.PatternContains(sv)` | `FieldQuery&` | Match exact canonical `Field::Pattern()` or substring fragment. |
| `.Between(FieldQuery before, FieldQuery after)` | `FieldQuery&` | Positional disambiguation: keep only fields declared strictly between an `anchorBefore` field and an `anchorAfter` field! |
| `.Nth(size_t index)` / `.Unique(bool = true)` | `FieldQuery&` | Select the `index`-th matching field or require exactly 1 match (`RequiresUnique()`). |
| Execution | `bool Matches(Field) const`, `Field Find(Class) const`, `std::vector<Field> FindAll(Class) const` | Evaluates predicates on a single field or across `Class`. |

#### `Sx::MethodQuery`

| Method | Signature | Description |
|---|---|---|
| `.Name(sv)` / `.Returns(sv)` / `.ReturnsClass(cls)` | `MethodQuery&` | Match method name, return type name, or exact return `Class`. |
| `.Params({ ... })` / `.Params(std::vector<std::string>)` | `MethodQuery&` | Exact ordered parameter type list (accepts `initializer_list<string_view>` or `vector<string>`). |
| `.ParamCount(uint32_t)` / `.ParamCountRange(int32_t min, int32_t max)` | `MethodQuery&` | Exact or bounded parameter count. |
| `.ContainsParamType(sv)` | `MethodQuery&` | Requires at least one parameter matching `typeName` (chainable for multiple types). |
| `.IsStatic(bool)` / `.IsVirtual(bool)` / `.Access(sv)` | `MethodQuery&` | Filter by static/virtual flags or access modifier. |
| `.Pattern(sv)` / `.PatternContains(sv)` | `MethodQuery&` | Canonical `Method::Pattern()` exact or fragment match. |
| `.Nth(size_t index)` / `.Unique(bool = true)` | `MethodQuery&` | Select `index`-th match or require uniqueness (`RequiresUnique()`). |
| Execution | `bool Matches(Method) const`, `Method Find(Class) const`, `std::vector<Method> FindAll(Class) const` | Evaluates predicates on a single method or across `Class`. |

#### `Sx::ClassQuery`

| Category | Methods & Overloads | Description |
|---|---|---|
| **Identity & Hierarchy** | `.Namespace(sv)`, `.Name(sv)`, `.Inherits(sv \| Class)`, `.Implements(sv \| Class)` | Exact namespace/name and inheritance/interface constraints (`MetadataIndex`-narrowed when `Class` or known base is given). |
| **Field Structure** | `.HasFieldType(sv)`, `.HasField(FieldQuery)`, `.HasFieldCount(size_t)`, `.FieldCountRange(min, max)`, `.HasFieldMultiset(init_list \| vector of {type, count})`, `.HasFieldSubsequence(init_list \| vector of orderedTypes, size_t maxGap = 4)` | Exact counts, count ranges, type multisets, and non-greedy ordered type subsequences surviving field insertions up to `maxGap`. |
| **Methods & Kind** | `.HasMethod(MethodQuery)`, `.IsEnum(bool)`, `.IsValueType(bool)`, `.IsInterface(bool)`, `.IsAbstract(bool)` | Required method signatures and type-kind predicates. |
| **Relational & Enum Graphs** | `.ReferencedByFieldOf(Class \| ClassQuery)`, `.ReferencesClass(Class \| ClassQuery)`, `.DeclaringClass(Class \| ClassQuery)`, `.HasNested(ClassQuery)`, `.HasEnumValues({ {"Name", val}, ... })`, `.HasEnumValues({ val0, val1, ... })` | Relational graph traversal accelerated by `MetadataIndex`, plus name+value or **value-only** `int64_t` enum matching (survives 100% obfuscated enum member names!). |
| **Scope & Uniqueness** | `.AcrossAllImages(bool = true)` (`IsAcrossAllImages()`), `.Unique(bool = true)` (`RequiresUnique()`) | Controls single-image vs. cross-assembly search and strict uniqueness. |
| **Weighted Fuzzy Soft Predicates** | `.PreferFieldType(sv, weight = 1.0f)`, `.PreferMethod(MethodQuery, weight = 1.0f)`, `.PreferInherits(sv, weight = 2.0f)`, `.PreferFieldCountNear(targetCount, weight = 1.0f)` | Contributes weighted soft evidence to `Score(cls)` (`[0.0, 1.0]`) without hard-rejecting slightly shifted game updates. |
| **Execution** | `bool Matches(Class)`, `float Score(Class)`, `Class Find(Image)`, `std::vector<Class> FindAll(Image)`, `ScoredClassMatch FindBest(Image, minScore = 0.5f, minMargin = 0.1f)`, `ScoredClassMatch FindBest(minScore = 0.5f, minMargin = 0.1f)`, `std::vector<ScoredClassMatch> FindTopK(Image, k = 5)`, `std::vector<ScoredClassMatch> FindTopK(k = 5)` | Exact search, single best scored match with margin guard, or ranked top-`k` diagnostics (image-less overloads search all images). |

---

### 3.15 Declarative `Sx::Mirror` (`API/Mirror.hpp`)

> **See also:** [Mirror](../obsidian_vault/03%20-%20API%20&%20Reflection/Mirror.md) · [C-Sharp Style Ergonomics](../obsidian_vault/01%20-%20Concepts/C-Sharp%20Style%20Ergonomics.md) · [ManagedTypesAndGC.md](ManagedTypesAndGC.md) (`TypeMap`)

`Sx::Mirror<Derived, Base = Sx::Object>` builds strongly typed, inheritance-capable (`BossPlayer -> Player -> Sx::Unity::Component`) C++20 handles over managed game classes with **zero size overhead**:

- Guaranteed `sizeof(Derived) == sizeof(void*)`, `std::is_trivially_copyable_v<Derived>`, `Sx::ManagedHandle<Derived>`, and `Sx::MirrorHandle<Derived>`.
- **Automatic `TypeMap` integration:** `Mirror.hpp` specializes `Sx::System::TypeMapTraits<T>` for every `MirrorHandle`, so `ToIl2CppClass<Player>()`, `Sx::Array<Player>`, `Sx::List<Player>`, and `Sx::Dictionary<Sx::String, Player>` work automatically.
- **Lock-free atomic hot path + 3-state negative caching + auto-reset on `Sx::Shutdown()`** via `MirrorCacheRegistry`.
- When `SX_DEBUG_CHECKS == 1`, `MirrorMethod` and `MirrorProperty` run `Sx::Debug::VerifyDirectCallAbi` automatically at bind time.

#### `Sx::Mirror<Derived, Base>` Members

| Member / Method | Signature | Description |
|---|---|---|
| Static / Aliases | `kIsSxMirror = true`, `MirrorBase`, `BaseHandle`, `DerivedType`, `RawPtrType` | CRTP & base-handle introspection. |
| Constructors | `Mirror()`, `Mirror(nullptr_t)`, `explicit Mirror(Il2CppObject*)`, `explicit Mirror(Object)`, `explicit Mirror(Base)` | Inherits base constructors via `using MirrorBase::MirrorBase;`. |
| Conversions & Equality | `operator Object()` (when `Base` does not derive from `Object`), `AsObject()`, `AsBase()`, `operator==(const Mirror&)`, `operator==(nullptr_t)` | Seamless upcasting to `Base` and `Sx::Object`. |
| Runtime Casting & Creation | `IsInstance()`, `Is<Other>()`, `As<Other>()`, `CastUnchecked<Other>()`, `static Cast(Object \| Il2CppObject*)`, `static CastUnchecked(Object)`, `static New(bool callCtor = true)` | C#-style `is` / `as` checked casting and allocation via `Derived::StaticClass()`. |

#### Macro-Free Primitives & Optional `SX_MIRROR_*` Macros

| Primitive (`namespace Sx`) | Constructors & Key Methods | Optional Macro & Generated API |
|---|---|---|
| `MirrorClassBase` / `MirrorClass<Derived>` | `(image, className)`, `(image, ClassQuery)`, `(ClassQuery)`, `(Class (*)())`; `Get()`, `Raw()`, `Valid()`, `operator bool()`, `Reset()` | `SX_MIRROR_CLASS(ImageName, ClassNameOrQuery)` / `SX_MIRROR_CLASS_RESOLVER(ResolverFn)` → `ClassBinding()`, `StaticClass()` |
| `MirrorField<T>` | `(ownerFn \| ownerClass, name \| FieldQuery)` or `(Field (*)())`; `RawField()`, `Offset()`, `Valid()`, `Ptr(inst)`, `Get(inst)`, `Set(inst, val)` (GC write barrier!), `Reset()` | `SX_MIRROR_FIELD(Type, CppName, FieldNameOrQuery)` → `CppName()`, `Set_CppName(val)`, `Field_CppName()` |
| `MirrorStaticField<T>` | Same owner/name/query/custom ctors; `RawField()`, `Valid()`, `Get()`, `Set(val)`, `Reset()` | `SX_MIRROR_STATIC_FIELD(Type, CppName, FieldNameOrQuery)` → `static CppName()`, `static Set_CppName(val)`, `static Field_CppName()` |
| `MirrorMethod<Ret(Args...)>` | `(ownerFn \| ownerClass, name [, argCount] \| MethodQuery)` or `(Method (*)())`; `RawMethod()`, `Valid()`, `CallDirect(inst, ...)` (auto virtual dispatch + runtime fallback), `CallDirectStatic(...)` (Unity `<2021.2` dummy-`this` aware), `TryInvoke(inst, ...)`, `TryInvokeStatic(...)`, `Call(inst, ...)`, `CallStatic(...)`, `Reset()` | `SX_MIRROR_METHOD(Ret, CppName, ParamsTuple, NameOrQuery)` / `SX_MIRROR_STATIC_METHOD(...)` → `CppName(...)` (supports C++ overloads!), `Try_CppName(...)` (`InvokeResult<Ret>`), `Method_CppName(...)` |
| `MirrorProperty<T>` | `(ownerFn \| ownerClass, propName)` or `(Property (*)())`; `RawProperty()`, `Valid()`, `HasGetter()`, `HasSetter()`, `Get(inst)`, `Set(inst, val)`, `GetStatic()`, `SetStatic(val)`, `Reset()` | `SX_MIRROR_PROPERTY(Type, CppName, PropName)` / `SX_MIRROR_STATIC_PROPERTY(...)` → `CppName()`, `Set_CppName(val)`, `Prop_CppName()` |

---

## 4. Bindings v2, `ResolveChain` & `BindingSet` (`Core/Bindings.hpp`)

> **See also:** [Bindings & BindingSet](../obsidian_vault/02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [GettingStarted.md](GettingStarted.md) (`Profile`, `CacheRegistry`) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md)

`Core/Bindings.hpp` provides standalone, zero-`<functional>` (`Detail::TinyResolver<R>` with 32-byte inline SBO) 3-state atomic bindings (`BindState::{Unresolved, Resolved, Failed}`) with intrusive auto-reset on `Sx::Shutdown()`, ordered fallback chains, and patch-day health diagnostics.

### `Sx::ResolveChain<PtrT>`

Ordered fallback resolver chain (`PtrT` = `Il2CppClass*`, `FieldInfo*`, or `const MethodInfo*`, move-only):
- `.Then(Fn&&)` (unwraps `Class`/`Field`/`Method` or raw pointers automatically), `.ThenResolver(TinyResolver<PtrT>)`
- Class helpers: `.ThenName(assembly, ns, className)`, `.ThenName(nsOrAssembly, classNameOrFullName)`
- Field/Method helpers: `.ThenField(const BoundClass& owner, const char* fieldName)`, `.ThenMethod(const BoundClass& owner, const char* methodName, int argCount = -1)`
- Execution: `.Resolve()`, `.Empty()`, `.Size()`, `.TakeSteps()`.

### `Sx::BoundClass`, `Sx::BoundField<T>` & `Sx::BoundMethod<Ret(Args...)>`

| Type | Constructors | Chainable `.Or(...)` Fallbacks | Runtime Accessors |
|---|---|---|---|
| **`BoundClass`** | `()`, `(asm, ns, cls)`, `(nsOrAsm, clsOrFull)`, `(fullName)`, `(ResolveChain<Il2CppClass*>)`, `(Fn&& resolver)` | `.Or(asm, ns, cls)`, `.Or(nsOrAsm, clsOrFull)`, `.Or(ResolveChain)`, `.Or(Fn&&)` | `State()`, `Raw()`, `Valid()`, `operator bool()`, `Reset()`, `HintAssembly()`, `HintNamespace()`, `HintName()`, `IsTwoArgHint()` |
| **`BoundField<T>`** | `()`, `(owner, fieldName)`, `(ResolveChain<FieldInfo*>)`, `(Fn&&)`, `(owner, Fn&&)` (callable taking `Il2CppClass*`, `const BoundClass&`, or `()`) | `.Or(altFieldName)`, `.Or(altOwner, altFieldName)`, `.Or(ResolveChain)`, `.Or(Fn&&)` | `State()`, `Raw()`, `Offset()` (`kUnresolved`), `IsStatic()`, `Valid()`, `Reset()`, `Ptr(void* \| const void* \| ManagedHandle)`, `Get(inst)`, `Set(inst, val)` (with `GcWriteField`!), `GetStatic<U = T>()`, `SetStatic<U = T>(val)` |
| **`BoundMethod<Ret(Args...)>`** | `()`, `(owner, methodName, argCount = sizeof...(Args))`, `(ResolveChain<const MethodInfo*>)`, `(Fn&&)`, `(owner, Fn&&)` | `.Or(altName, argCount)`, `.Or(altOwner, altName, argCount)`, `.Or(ResolveChain)`, `.Or(Fn&&)` | `State()`, `Raw()`, `Valid()`, `Reset()`; **Direct zero-boxing:** `CallDirect(inst, ...)`, `CallDirectStatic(...)`, `CallVirtual(inst, ...)`; **Managed exception-safe:** `TryInvoke(inst, ...)`, `TryInvokeStatic(...)`, `InvokeEx(inst, &exc, ...)`, `Invoke(inst, ...)`, `InvokeStatic(...)` |

> **Static Field Safety Guard:** Calling `BoundField::Ptr()`, `Get()`, or `Set()` on a static field logs an error and safely returns `nullptr` / `T{}` / `false` instead of dereferencing offset `0`. Always use `GetStatic()` / `SetStatic()` for static fields.

### `Sx::BindingSet` & `Sx::BindingHealthReport`

Register all bindings in a `BindingSet` to verify every class, field, and method at startup — validating **static vs. instance** (`ExpectedStatic::{Any, Instance, Static}`), **C++ vs. IL2CPP type ABI**, and **parameter counts**, and automatically ranking the **top 3 closest candidates** in `BindingFailure::candidates` whenever a game update breaks a binding:

| Type / Method | Signature / Members | Description |
|---|---|---|
| `BindingKind` / `ExpectedStatic` | `Class / Field / Method` · `Any / Instance / Static` | Enumerators for `BindingFailure` and `BindingSet::Add`. |
| `BindingFailure` | `{ BindingKind kind; std::string label, reason; std::vector<std::string> candidates; }` | Detailed failure entry with up to 3 closest candidate signatures. |
| `BindingHealthReport` | `{ size_t total, resolved, failed; std::vector<BindingFailure> failures; bool AllOk(); explicit operator bool(); std::string Format() const; }` | Structured startup health report. |
| `BindingSet::Add(...)` | Overloads for `BoundClass&`, `BoundField<T>&`, and `BoundMethod<Ret(Args...)>&` with optional `label`, optional `ResolveChain`, and optional `ExpectedStatic` | Registers bindings and captures `DescribeCppType<T>()` ABI descriptors. |
| `BindingSet::ResolveAll()` / `ResetAll()` / `Size()` / `Empty()` / `Clear()` | `BindingHealthReport ResolveAll() const`, `void ResetAll() noexcept` | Batch-resolves, validates ABI, or resets all entries. Integrates directly with `Sx::Profile::SaveCache`/`LoadCache`/`LoadOverrides` ([GettingStarted.md](GettingStarted.md)). |

---

## 5. Real-World C++20 Examples: Surviving BeeByte & Obfuscated Game Updates

### Example A: Relational + Subsequence + Enum-Value + Fuzzy BeeByte Class Discovery

```cpp
#include "./SxIL2CPP_v2/include.h"

void DiscoverObfuscatedCombatTypes() {
    // 1. Optional custom obfuscation rule (e.g. studio-specific prefix)
    Sx::NameClassifier::SetCustomClassifier([](std::string_view n, void*) {
        return n.starts_with("OBF_");
    });

    // 2. Inspect compact CSR graph memory footprint
    Sx::MetadataIndex::EnsureBuilt();
    SX_LOG_INFO("Index", "Indexed %zu classes in %.2f MiB",
                Sx::MetadataIndex::ClassCount(),
                static_cast<double>(Sx::MetadataIndex::ApproxMemoryBytes()) / (1024.0 * 1024.0));

    // 3. Locate an obfuscated DamageType enum strictly by its integer literal values
    Sx::Class dmgEnum = Sx::Domain::Current().FindClass(
        Sx::ClassQuery{}
            .IsEnum(true)
            .HasEnumValues({ 0, 1, 2, 4, 8 }) // Survives 100% renamed enum fields!
            .AcrossAllImages()
            .Unique());

    // 4. Locate obfuscated Player controller using structural + fuzzy scoring
    Sx::ScoredClassMatch playerMatch = Sx::Domain::Current().FindBestClass(
        Sx::ClassQuery{}
            .Inherits("UnityEngine.MonoBehaviour")
            .FieldCountRange(10, 45)
            .HasFieldMultiset({ { "Single", 3 }, { "Int32", 2 } })
            .HasFieldSubsequence({ "Transform", "Single", "Single" }, /*maxGap=*/3)
            .PreferFieldType("UnityEngine.Camera", 2.0f)
            .PreferMethod(Sx::MethodQuery{}.Returns("Void").ParamCountRange(1, 2).ContainsParamType("Single"), 2.0f)
            .PreferFieldCountNear(22, 1.0f),
        /*minScore=*/0.60f,
        /*minMargin=*/0.15f);

    if (!playerMatch) {
        SX_LOG_ERROR("Resolve", "Could not uniquely match Player (best=%.2f, margin=%.2f)",
                     playerMatch.score, playerMatch.Margin());
        return;
    }

    Sx::Class playerCls = playerMatch.klass;
    SX_LOG_INFO("Resolve", "Player = %s [tag=%.*s, score=%.2f, margin=%.2f]",
                playerCls.FullName().c_str(),
                static_cast<int>(Sx::SemanticObfTag(playerCls).size()),
                Sx::SemanticObfTag(playerCls).data(),
                playerMatch.score, playerMatch.Margin());

    // 5. Relational lookup: find Weapon class referenced by a field of Player
    Sx::Class weaponCls = Sx::Domain::Current().FindClass(
        Sx::ClassQuery{}
            .ReferencedByFieldOf(playerCls)
            .HasField(Sx::FieldQuery{}.GenericArg(0, "String"))
            .HasMethod(Sx::MethodQuery{}.Returns("Boolean").ContainsParamType("Vector3"))
            .AcrossAllImages()
            .Unique());

    if (weaponCls) {
        // 6. Positional field disambiguation between two known field types
        Sx::Field ammoField = weaponCls.FindField(
            Sx::FieldQuery{}
                .Type("Int32")
                .Between(Sx::FieldQuery{}.Type("Single"), Sx::FieldQuery{}.Type("Boolean"))
                .Nth(0));
        SX_LOG_INFO("Resolve", "Weapon ammo offset = 0x%zx (pattern=%s)",
                    ammoField.Offset(), ammoField.Pattern().c_str());
    }
    (void)dmgEnum;
}
```

### Example B: Multi-Level `Sx::Mirror` Hierarchy + `BindingSet` Patch-Day Report

```cpp
#include "./SxIL2CPP_v2/include.h"

// Strongly typed, zero-overhead inheritance: BossEnemy -> Enemy -> Sx::Unity::Component
struct Enemy : Sx::Mirror<Enemy, Sx::Unity::Component> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll",
        Sx::ClassQuery{}
            .Inherits("UnityEngine.MonoBehaviour")
            .HasFieldSubsequence({ "Single", "Single", "Boolean" }, 2)
            .Unique())

    SX_MIRROR_FIELD(float,      Health,    Sx::FieldQuery{}.Type("Single").Nth(0))
    SX_MIRROR_FIELD(float,      MaxHealth, Sx::FieldQuery{}.Type("Single").Nth(1))
    SX_MIRROR_FIELD(Sx::String, Name,      Sx::FieldQuery{}.Type("String").Unique())
    SX_MIRROR_STATIC_FIELD(int32_t, AliveCount, "AliveCount")

    SX_MIRROR_METHOD(void, TakeDamage, (float amount),
        Sx::MethodQuery{}.Returns("Void").Params({ "Single" }).Unique())
    SX_MIRROR_METHOD(void, TakeDamage, (float amount, int32_t dmgType),
        Sx::MethodQuery{}.Returns("Void").Params({ "Single", "Int32" }).Unique())
    SX_MIRROR_PROPERTY(float, MoveSpeed, "MoveSpeed")
};

struct BossEnemy : Sx::Mirror<BossEnemy, Enemy> {
    SX_MIRROR_CLASS("Assembly-CSharp.dll", "Game.Entities.BossEnemy")
    SX_MIRROR_FIELD(int32_t, Phase, "currentPhase")
    SX_MIRROR_METHOD(void, TriggerEnrage, (), "TriggerEnrage")
};

void ProcessEnemyList(Sx::List<Enemy> enemies) {
    // TypeMapTraits<MirrorHandle> makes List<Enemy> and Array<Enemy> work automatically!
    for (Enemy e : enemies) {
        if (!e || !e.IsInstance()) continue;

        if (e.Health() > 0.0f) {
            e.Set_Health(1.0f);               // Direct offset write
            e.Set_Name("Marked");             // Automatic GcWriteField + UTF-8 marshal
            auto res = e.Try_TakeDamage(1.f); // Exception-safe il2cpp_runtime_invoke
            if (res.HasException()) {
                SX_LOG_WARN("Combat", "TakeDamage threw: %s", res.Exception().Message().c_str());
            }
        }

        // Safe C#-style downcast to derived Mirror
        if (BossEnemy boss = e.As<BossEnemy>()) {
            if (boss.Phase() >= 2) {
                boss.TriggerEnrage();         // Direct zero-boxing virtual-aware call
            }
        }
    }
}
```

---

## 6. Cross-Reference Matrix & Vault Navigation

| Subsystem / Header | Public Reference Guide | Obsidian Vault Deep-Dive |
|---|---|---|
| **Master Symbol Index** | [APIReference.md](APIReference.md) | [API & Reflection MOC](../obsidian_vault/03%20-%20API%20&%20Reflection/_API%20&%20Reflection%20MOC.md) |
| **Core Runtime, Exports & Profiles** | [GettingStarted.md](GettingStarted.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) | [Exports](../obsidian_vault/02%20-%20Platform%20&%20Core/Exports.md) · [Bindings & BindingSet](../obsidian_vault/02%20-%20Platform%20&%20Core/Bindings%20&%20BindingSet.md) · [Profile](../obsidian_vault/02%20-%20Platform%20&%20Core/Profile.md) |
| **Core Reflection (`Domain`..`Type`)** | [Section 3.1](#31-sxdomain-apidomainhpp)–[Section 3.5](#35-sxtype--canonical-obfuscation-patterns-apitypehpp) | [Domain](../obsidian_vault/03%20-%20API%20&%20Reflection/Domain.md) · [Assembly](../obsidian_vault/03%20-%20API%20&%20Reflection/Assembly.md) · [Image](../obsidian_vault/03%20-%20API%20&%20Reflection/Image.md) · [Class](../obsidian_vault/03%20-%20API%20&%20Reflection/Class.md) · [Type](../obsidian_vault/03%20-%20API%20&%20Reflection/Type.md) |
| **Members & Objects (`Field`..`Exception`)** | [Section 3.6](#36-sxfield-apifieldhpp)–[Section 3.11](#311-sxexception--sxinvokeresultr-apiexceptionhpp) | [Field](../obsidian_vault/03%20-%20API%20&%20Reflection/Field.md) · [Method](../obsidian_vault/03%20-%20API%20&%20Reflection/Method.md) · [Property](../obsidian_vault/03%20-%20API%20&%20Reflection/Property.md) · [Event](../obsidian_vault/03%20-%20API%20&%20Reflection/Event.md) · [Object](../obsidian_vault/03%20-%20API%20&%20Reflection/Object.md) · [Exception](../obsidian_vault/03%20-%20API%20&%20Reflection/Exception.md) |
| **Obfuscation, Indexing, `Query` v2 & `Mirror`** | [Section 3.12](#312-sxnameclassifier-apinameclassifierhpp)–[Section 3.15](#315-declarative-sxmirror-apimirrorhpp) | [NameClassifier](../obsidian_vault/03%20-%20API%20&%20Reflection/NameClassifier.md) · [MetadataIndex](../obsidian_vault/03%20-%20API%20&%20Reflection/MetadataIndex.md) · [Query v2](../obsidian_vault/03%20-%20API%20&%20Reflection/Query%20v2.md) · [Mirror](../obsidian_vault/03%20-%20API%20&%20Reflection/Mirror.md) · [Obfuscation & Pattern Matching](../obsidian_vault/01%20-%20Concepts/Obfuscation%20&%20Pattern%20Matching.md) |
| **System Types, GC & Binary/Dumper Interop** | [ManagedTypesAndGC.md](ManagedTypesAndGC.md) · [BinaryAnalysis.md](BinaryAnalysis.md) · [Dumpers.md](Dumpers.md) · [UnityHelpers.md](UnityHelpers.md) · [Hooking.md](Hooking.md) | [Recipe - Surviving BeeByte Obfuscation & Game Updates](../obsidian_vault/08%20-%20Real-World%20Recipes/Recipe%20-%20Surviving%20BeeByte%20Obfuscation%20&%20Game%20Updates.md) |
