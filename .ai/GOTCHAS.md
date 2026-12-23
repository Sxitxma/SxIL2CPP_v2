# `SxIL2CPP_v2` Gotchas, Platform Traps & Lessons Learned

> Mandatory reading for future AI sessions before modifying `Platform/`, `Core/`, `Memory/`, `API/`, `System/`, `Unity/`, `Hooking/`, `Diagnostics/`, `DevBridge/`, `Binary/`, `Dumper/`, `tools/`, or `third_party/`.

---

## 1. Config, Header Hygiene & C++20 ABI Traps

1. **Always use `#if SX_PLATFORM_*`, NEVER `#ifdef SX_PLATFORM_*`:**
   - `config.h` normalizes every unset platform/arch/toggle macro to `0`. Using `#ifdef SX_PLATFORM_WINDOWS` evaluates **true on Linux/Android/iOS**!
2. **`ManagedHandleTag` EBO & Pointer-Size Invariant (DO NOT BREAK):**
   - Every managed handle (`Object`, `Exception`, `String`, `Array<T>`, `List<T>`, `Dictionary<K,V>`, `HashSet<T>`, `Queue<T>`, `Stack<T>`, `Delegate`, `MulticastDelegate`, `AsyncOperation`, `Task<T>`, `Unity::*`, and every `Sx::Mirror<Derived, Base>` subclass) inherits `Sx::ManagedHandleTag` and MUST satisfy `sizeof(T) == sizeof(void*)`, `std::is_trivially_copyable_v<T>`, and `Sx::ManagedHandle<T>`.
   - Never add extra data members or virtual functions to handles or `Sx::Mirror` subclasses — direct ABI calls (`Core/Marshal.hpp`, `MirrorMethod`, `BoundMethod`) and `Array<T>` element layout depend on exact pointer-size value layout.
3. **`Unity::Scene` MSVC x64 Aggregate `sret` Trap (Caught & Fixed in Gate 3):**
   - Under the MSVC x64 ABI, a 4-byte struct with **any user-declared constructor** (`Scene() = default;` or `explicit Scene(int32_t)`) is a non-aggregate and is returned via a hidden `rcx` sret pointer, whereas IL2CPP's generated 4-byte `Scene_t` aggregate returns `handle` directly in `EAX`/`RAX` (causing `0xC0000005` dereferencing `[0x1]`!).
   - Keep `Sx::Unity::Scene` strictly an aggregate (`int32_t handle = 0;`, zero user-declared constructors, enforced by `static_assert(std::is_aggregate_v<Scene>)`).
4. **Never leak OS/Winsock/`<coroutine>`/heavy-STL/3p headers into public headers:**
   - All 77 `include/SxIL2CPP/**/*.hpp` + 8 root umbrellas must compile standalone with zero `-I` flags and `/W4 /WX` with `#error` guards for `<Windows.h>`, `<winsock2.h>`, `<dlfcn.h>`, `<elf.h>`, `<mach-o/loader.h>`, `<iostream>`, `<sstream>`, `<fstream>`, `<regex>`, `<thread>`, `<mutex>`, `MinHook.h`/`dobby.h`/`titanox_hook.h`, AND `<coroutine>` when `SX_ENABLE_COROUTINES == 0`.
5. **C++ `<:` Digraph Trap in Generated Mirror Macros (`tools/sx_cli.py`):**
   - Passing an unparenthesized global-qualified type/expression starting with `::` immediately after `<` or macro expansion can trigger C++ `<:` digraph parsing. Always wrap complex query expressions in parentheses (e.g., `(::Sx::FieldQuery{}...)`).
6. **Namespace collision resolved (`Sx::Domain` vs `Sx::RawDomain()`):**
   - `Sx::Domain` is the API handle (`API/Domain.hpp`); the raw initializer accessor in `Core/Initializer.hpp` is `Sx::RawDomain()`.

---

## 2. IL2CPP, Unity 2018–6000+ & GC Gotchas

1. **Unity 6 `*_Injected` `MarshalledUnityObject` Trap:**
   - Starting in Unity 6 (6000+), `*_Injected` internal calls (`Transform::get_position_Injected`, etc.) take `MarshalledUnityObject` native pointers instead of managed `Il2CppObject*` pointers. Calling them directly with raw managed objects crashes!
   - `RuntimeLayout::unity6MarshalledICalls` probes this at init. All `Unity::*` facades invoke the **managed wrapper methods** via `BoundMethod::CallDirect` / `CallDirectStatic` (with `Invoke` fallback), never raw `*_Injected` ICalls.
2. **Unity `<2021.2` Static Method Dummy `this` Argument:**
   - On Unity `<2021.2`, IL2CPP static native method pointers (`MethodInfo::methodPointer`) take a hidden leading `void* dummyThis` (plus trailing `const MethodInfo*`), whereas Unity `2021.2+` removed `dummyThis`.
   - `RuntimeLayout::staticMethodHasDummyThis` probes this dynamically; `Method::Invoke`, `BoundMethod::CallDirectStatic`, `MirrorMethod::CallDirectStatic`, `ManagedCallback` closures, `SmartRouter::CallMethodOriginal`, and `Unity::Lifecycle` (`ExecuteTasks`) all branch on `Layout().staticMethodHasDummyThis`.
3. **Trailing `const MethodInfo*` Parameter on Direct Calls:**
   - Every IL2CPP native method pointer expects a trailing `const MethodInfo*` hidden argument. Custom hook detours MUST declare `const MethodInfo* mi` as their final parameter.
4. **Pre-Init Negative Cache Poisoning:**
   - Lazy `BoundClass` / `MirrorClass` caches store `BindState::Failed` on miss. Any facade helper callable before `Sx::Init()` (e.g., `Unity/Physics`, `Rendering`, `Services`, `Mirror`) MUST check `Sx::IsInitialized()` / runtime readiness before resolving so pre-init calls don't permanently poison caches for the session.
5. **Unity `Object.Destroy()` vs. Managed `nullptr`:**
   - Destroyed `UnityEngine.Object` instances keep non-null managed pointers until GC while native `m_CachedPtr` becomes `nullptr`. Always check `UnityObject::IsAlive()`, `UnityObjectPtr<T>::LockAlive()`, or `UnityObjectCache<T>::ForEachAlive()`.
6. **Nullable<T> Layout Flip (Mono vs. CoreFX):**
   - Mono/.NET 4.x stores `{ value, hasValue }`; Unity 2021.2+/Unity 6 CoreFX stores `{ hasValue, value }`. Always use `NullableLayout<T>`, `NullableView<T>`, or `Nullable<T>::ReadFrom/WriteTo` honoring `Layout().nullableHasValueFirst`.
7. **GC Heap Walk (`ObjectScanner`) — Real `il2cpp_heap_chunk` ABI, `StopWorld`, Two-Phase Class Walk & Lazy Sweep:**
   - `il2cpp_gc_foreach_heap` invokes its callback with `const il2cpp_heap_chunk*` (`struct { void* start; uint32_t size; }`), **NOT** `Il2CppObject*`, and asserts `GC_ASSERT(I_HOLD_LOCK())` internally without taking `GC_allocate_ml` or stopping mutators!
   - Required lock/world-stop ordering: `ScopedGcDisable` (`il2cpp_gc_disable` -> `il2cpp_gc_enable`) wrapping `[ScopedStopGcWorld(il2cpp_gc_foreach_heap) .. GcRoot creation]`. Inside `StopWorld..StartWorld`, perform **ZERO** allocations (`malloc`/`new`/`std::vector` growth), **ZERO** locks, **ZERO** logging, and **ZERO** IL2CPP API calls (calling `il2cpp_gc_disable`/`il2cpp_gchandle_new` while stopped re-acquires `GC_allocate_ml` and self-deadlocks!).
   - Never call `Class::Init` / `il2cpp_class_is_assignable_from` / `il2cpp_class_is_subclass_of` inside `il2cpp_class_for_each` (can rehash internal metadata hash maps being iterated). Collect raw `Il2CppClass*` first, filter after `il2cpp_class_for_each` returns.
   - Reconstruct BoehmGC 4 KB `hblk` chunk pairs (1-chunk lookbehind) to walk exact `slotSize` strides on small-object blocks, offset 0 only on large-object blocks, and skip unzeroed FREE `hblk`s — avoiding both free-block ghosts and interior-`klass` false positives (e.g., `Il2CppReflectionField::klass` at `+0x10`). Guard chunk reads with `SafeMem::IsReadable`, compare word-0 by pointer equality without dereferencing, and validate word-1 (`monitor`).
   - Do **not** call `il2cpp_gchandle_foreach_get_target` while the world is stopped (acquires `g_HandlesMutex`). Run the fallback or `FindGCHandleObjects` outside `StopWorld`.
   - BoehmGC lazy sweeping can occasionally leave recently-dead objects in unswept blocks until the next reclaim; for `UnityEngine.Object` subclasses, also filter on `m_CachedPtr != nullptr`.
8. **Unity 6 (`6000.3+`) 64-Bit `Il2CppGCHandle` & BoehmGC `trackResurrection=true` Trap:**
   - Unity `6000.3+` changed `Il2CppGCHandle` from `uint32_t` to `void*` (64-bit pointer on x64/ARM64). Truncating to `uint32_t` causes guaranteed AVs in `il2cpp_gchandle_get_target` / `il2cpp_gchandle_free`. Always use `Il2CppGCHandle = uintptr_t` (`Core/Types.hpp`, `Core/Exports.hpp`, `Core/GcHandle.hpp`).
   - On IL2CPP BoehmGC, `il2cpp_gchandle_new_weakref(obj, true)` fails with `NotSupported` / `IL2CPP_NOT_IMPLEMENTED`; `GcHandleNewWeak` logs `SX_LOG_WARN` and downgrades `trackResurrection = true` to `false`.
   - Phantom export `il2cpp_array_addr_with_size` does not exist in `il2cpp-api-functions.h` (only a C macro in `il2cpp-object-internals.h` with reversed arg order) and was removed from `Exports.hpp` (`165` exports total: `76` REQ + `89` OPT).
9. **Never trigger `.cctor` when inspecting static fields (and guard `HasFieldRVA` / `data_size`):**
   - Read static fields via `il2cpp_class_get_static_field_data` (as `ObjectInspector::DumpStaticFields` does), never `il2cpp_runtime_class_init`. Always skip `FieldAttr::HasFieldRVA` (`<rva>`) and bounds-check `offset + elemSize <= il2cpp_class_get_data_size(klass)` (`<out-of-bounds>`), and guard live reads with `SafeMem::ReadNoFault` / `IsReadable` for render-thread/ImGui safety.
10. **`UnityDispatcher::RunSync` Timeout Stack-UAF Prevention:**
    - `RunSync` uses a mutex-protected `TaskState::{Pending, Running, Completed, TimedOut}` machine and `RunSyncResult` heap-allocates `Detail::ResultBox<Ret>` + callable via `std::shared_ptr` so a timed-out caller returning early can never cause stack UAF when `Tick()` runs later.
11. **IL2CPP `Dictionary<K,V>` Live Count & Free Slots:**
    - Live count is `_count - _freeCount`, NOT `_count` and NOT `_entries.Length()`. `ForEach` bounds by `min(_count, _entries.Length())` and skips `entry.hashCode < 0`.

---

## 3. Canonical Pattern Lock (`Dumper ↔ API`)

- `IsObfuscated(sv)` is locked strictly to `c < 0x20u || c >= 0x7Fu`, and `PatternFormat(sv)` replaces obfuscated strings with `"nullptr"`.
- Canonical formats are **unquoted**:
  - `Field::Pattern()`: `{private, Single, nullptr}`
  - `Method::Pattern()`: `{public, Void, nullptr, {Single, Vector3}}`
  - `Class::FieldPattern()`: `{{...}, {...}}`
- `NameClassifier::SemanticObfTag(cls)` (`OBF_ENUM`, `OBF_DELEGATE`, `OBF_IFACE`, `OBF_STRUCT`, `OBF_CLASS`) is strictly for `Query` v2 / `NameClassifier` — **NEVER change canonical `Pattern()` output**, which is locked 1:1 between `API/` and `Dumper::{Advanced, Json}`!
- Multi-digit backtick arities (`` `10 ``..`` `17 ``), full `DeclaringType` chains, `Var`/`MVar` → `"nullptr"`, `ByRef` (`&`), and `SZARRAY` (`T[]`) vs `ARRAY` (`T[,]`) must stay identical in `src/API/Type.cpp` and `src/Dumper/DumperEngine.cpp`.

---

## 4. Platform Safety & Watchpoint Rules

1. **`SafeMem::SafeCall` Trivial / Leaf Contract (MANDATORY):**
   - `SafeCall` unwinds hardware faults via SEH `__try`/`__except` or POSIX `siglongjmp` **without executing C++ destructors**.
   - NEVER acquire locks, allocate heap memory, construct non-trivial C++ objects with destructors, throw C++ exceptions, or invoke reentrant runtime APIs inside `SafeCall`.
2. **Non-Root Android One-Shot `mprotect(PROT_READ)` Rule (`Sx::Watch` Tier 2):**
   - Non-root Android processes cannot use `ptrace` or user-mode ARM64 `PSTATE.SS` single-stepping (`SIGILL` / EPERM).
   - `WatchManager::InstallDataWatch` on Linux/Android uses a one-shot `mprotect(PROT_READ)` page trap that immediately restores `PROT_READ|PROT_WRITE` in the signal handler and enforces a 1 ms hot-page rate throttle so heavily written pages never livelock.
3. **iOS Mach-Thread TLS Rule (`Titanox` & `Sx::Watch`):**
   - Mach exception handlers run on a dedicated foreign Mach server thread that has **no IL2CPP thread attachment and different TLS**.
   - NEVER call `FastStackWalk`, `il2cpp_*`, `Sx::Log` allocating paths, or managed APIs from a Mach exception thread. `Sx::Watch` on iOS attributes strictly via `faultingPc` + `x29` (`framePointer`) from `arm_thread_state64_t`!
4. **iOS Non-Jailbroken Codesigning (`SX_IOS_JAILBROKEN == 0`):**
   - Executable `.text` pages cannot be made writable; `Sx::Memory::Patch` detects `VM_PROT_EXECUTE` and returns `PatchStatus::CodesignForbidden` cleanly (writable data pages still work).
   - `HookHub` and `ManagedCallback` are **100% zero-JIT** (static compile-time stub pools / trampolines in `__TEXT`) so they work seamlessly under Apple W^X and `arm64e` PAC.
5. **Android Split-APK & Emulator (BlueStacks) Rules:**
   - `DynLib.cpp` preserves full `dlpi_name` (supporting Android 7+ `base.apk!/lib/arm64-v8a/libil2cpp.so` when `extractNativeLibs="false"`) and never leaks `dlopen(..., RTLD_NOLOAD)` refcounts.
   - On BlueStacks/MuMu, match your mod ABI to the game's `libil2cpp.so` ABI (`arm64-v8a`/`armeabi-v7a` under `libhoudini`/`libndk_translation`, or native `x86_64`). Use `Platform::Env::DiagnoseAbiMismatch()` at startup.

---

## 5. `DevBridge` Security & Release Warning

- Enabling `SX_ENABLE_DEVBRIDGE == 1` in a Release (`NDEBUG`) build emits a compile-time `#pragma message` warning — **never ship enabled in production**.
- Defaults to `"127.0.0.1:9229"` (loopback). Binding to a non-loopback address (`"0.0.0.0"`) **mandates** an auth token (auto-generating one if omitted).
- Remote clients can NEVER pass raw memory pointers; all object RPCs (`object.inspect`, `object.setField`) strictly validate opaque handle IDs (`"h_1"`) against the bounded GC-safe `HandleTable`.

---

## 6. Hooking, Titanox & Standalone Dumper Invariants (Do Not Regress!)

### Hooking Stack Invariants
- **Install activation race & `Disable()->Enable()` UAF:** MinHook/Dobby/Substrate/Titanox publish the shared atomic `OriginalSlot` **before** enabling/arming and refresh/clear it on `Disable()` → `Enable()`.
- **Two-phase `Quiescence` teardown:** `Hook::Remove`/`RemoveAll`/`Shutdown` disable the hook first (keeping trampoline alive), unlock the hook mutex, call `WaitForQuiescence` (excluding the caller's own nested `SelfActiveCount()` so self-unhook never deadlocks), then remove/free.
- **`VTableHook`:** Uses `SafeMem::ReadNoFault`, handles Unity 2021.2+ distinct `virtualMethodPointer`, propagates across subclasses via `il2cpp_class_for_each`, and strips/signs `arm64e` PAC.
- **`SmartRouter`:** Never silently routes non-virtual AOT methods to `VTableHook` under `HookTier::Auto`.

### 12 Titanox Bugs Fixed + 5 Optimizations Preserved (`third_party/titanox/`)
1. `mach_port_deallocate` `thread`/`task` on `KERN_SUCCESS` in `catch_mach_exception_raise_state_identity` and never leak `task_get_exception_ports` ports.
2. Record `g_exc_tid` and skip exception thread in `program_hw_all_threads_locked()` to prevent self-deadlock.
3. Preserve `MDSCR_SS` and disabled `bcr[step_hw_index]` during concurrent hook/unhook.
4. Purge matching `arm_stack` frames and clear `rearm_hw`/`rearm_page` on `titanox_unhook()`.
5. 8-deep per-thread `arm_stack` + `titanox_orig_disarm()` + evaluate args before arming.
6. Never swallow real data segfaults (IL2CPP `NullReferenceException`): Phase 2 requires `EXC_BREAKPOINT`; PAGE requires `is_exec_fault()`.
7. `arm64e` PAC `strip_pac()` + 4-byte alignment on `target`; keep `replace` signed for `arm_thread_state64_set_pc_fptr`.
8. PAGE engine only re-strips `VM_PROT_EXECUTE` when last active stepper on that page finishes.
9. Validate `ARM_THREAD_STATE64` flavor/count and clamp `g_hw_slots` to `[1, 16]`.
10. Check all Mach/pthread/vm_protect return codes and exit server loop on dead port.
11. `titanox_hw_slots()` is pure read-only `sysctlbyname` (no server thread side effect).
12. Guard `now >= since` in `titanox_stats()` against underflow.
- **5 optimizations:** zero-syscall HW hot path, `os_unfair_lock`, dense `g_hw_fast[16]`, swap-remove `g_steps`, zero ObjC/Foundation headers.

### 10 Dumper Bugs Fixed + 6 Optimizations Preserved (`src/Dumper/`)
1. Guard negative string lengths & null `chars` pointers.
2. Null-guard `RtType*`, `TypeData`, `inst->argv`, cap type recursion at `depth > 32`.
3. `InitFieldBridge` requires `with.image != without.image` and frees probed `RtAttrInfo*`.
4. `GetTypesByReflection` null-checks `corlib`/`imageName`, uses portable `snprintf`, finds `Assembly.Load(string)` by `Kind::String`.
5. `ParamDefaults::WriteSlow` null-checks `object_unbox`, falls back to name checks for `DBNull`/`Missing`, wraps in `try/catch`.
6. Zero global mutable `Engine::api` — pass `const Api&` per dump.
7. `FindTokenOffset` probes non-generic MethodDef methods (`token >> 24 == 0x06`) with ordered known offsets.
8. `NormalDumper` terminates `// unknown property\n`, emits `null` for `const string = null`, guards `setParams > 0`.
9. `ReadStaticString` skips `GameInfo` cleanly when `runtime_invoke` is absent.
10. Guard `Writer::Put`/`PutSlow` on `cap == 0`/`failed`, escape lone UTF-16 surrogates, bounds-validate PE/ELF/Mach-O exports, wrap attribute reading in `try/catch`.
- **6 optimizations:** dump-scoped `FlatPtrMap` caches for `CachedTypeInfo` & `AttrFieldDesc`, cached `enumKind`, fast `FindMethodIndex`, immediate `Writer::Failed()` abort, corlib-first `FindClass` + O(1)-clear `PatternCollisionTable` & single-pass `DumperPipeline`.
