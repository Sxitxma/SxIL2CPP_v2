# `SxIL2CPP_v2` AI Worklog

> Every AI session MUST append a new entry at the bottom of this file before finishing.

## Entry Template

```markdown
---
### YYYY-MM-DD — <Short Title>
- **When:** YYYY-MM-DD
- **Request:** <Summary of request>
- **Why:** <Problem being solved or architectural goal>
- **What:** <Files created, modified, or removed>
- **How:** <Key implementation details and decisions>
- **Verification:** <Commands run, builds/tests executed, and results>
- **Open issues:** <Remaining gaps, follow-ups, or unverified platforms>
```

---

### 2026-12-13 — Initial Repository Scaffolding & Third-Party Vendoring
- **When:** 2026-12-13
- **Request:** Create foundational repository configuration (`config.h`, `.gitignore`, `LICENSE`, `AI_GUIDELINES.md`, `.ai/CONVENTIONS.md`, `.ai/WORKLOG.md`) and cleanly vendor MinHook and Dobby into `third_party/`.
- **Why:** Establish cross-platform configuration macros, AI governance rules, clean licensing, and static vendored hooking dependencies before core/hook/dumper modules are built.
- **What:**
  - Created `config.h` with auto-detect + manual platform/arch overrides, iOS jailbroken/non-jailbroken toggle, feature toggles, and runtime defaults.
  - Created `.gitignore`, `LICENSE` (MIT, Sxitxma 2026), `AI_GUIDELINES.md`, `.ai/CONVENTIONS.md`, and `.ai/WORKLOG.md`.
  - Vendored MinHook (`third_party/minhook/`) and Dobby (`third_party/dobby/`) cleanly without `.git` folders.
- **How:** Cloned upstream MinHook and Dobby at depth 1, stripped `.git` and unnecessary docs/examples/tests, and verified architecture support (`x86_64`, `arm64`, `arm`, `x86`).
- **Verification:** Verified directory layout, license files, and CMake/source completeness for MinHook and Dobby.
- **Open issues:** CMake integration and cross-platform compilation tests to be completed by the build/hook/test modules.

---

### 2026-12-13 — Full Core, API, System, Unity, Hooking, Inspector, Dumper & Documentation Implementation
- **When:** 2026-12-13
- **Request:** Build the complete `SxIL2CPP_v2` C++20 cross-platform IL2CPP toolkit (Platform, Core, API, System, Unity, Hooking + audited Titanox, Inspector, standalone Dumpers) and author full user-facing and AI handoff documentation.
- **Why:** Replace fragmented legacy platform forks with a unified, thin-header, zero-overhead, GC-safe, obfuscation-resilient IL2CPP library supporting Windows, Linux, Android (incl. x86_64 emulators), and iOS (Jailbroken & Non-Jailbroken).
- **What:**
  - **Titanox (`third_party/titanox/`):** Audited & ported ARM64 HW-breakpoint + NX page-fault engine (`titanox_hook.h`, `hook.h`, `titanox_orig.h`, `hook.c`, `mach_excServer.{c,h}`, `CHANGES.md`) fixing 12 bugs and adding 5 optimizations.
  - **Platform & Core (`include/SxIL2CPP/{Platform,Core}/`, `src/{Platform,Core}/`):** `Platform`, `DynLib` (PE/ELF/Mach-O), `Types`, `Log`, `Exports` (with `_wasting_your_life` fallback), `RuntimeLayout`, `CacheRegistry`, `ThreadGuard`, `GcHandle` (`GcRoot`, `GcPinned`, `GcWeakRef`, `GcWriteField`), `ICall`, `Bindings` (`BoundClass`, `BoundField`, `BoundMethod`), `UnityDispatcher`, `Initializer` (`Sx::Init`, `Sx::Shutdown`, `Sx::RawDomain`).
  - **API (`include/SxIL2CPP/API/`, `src/API/`):** 12 modules (`Domain`, `Assembly`, `Image`, `Type`, `Class`, `Field`, `Method`, `Property`, `Event`, `Object`, `Exception`, `Query`) — trivially copyable single-pointer handles, `std::shared_mutex` caches, `ClassQuery`/`FieldQuery`/`MethodQuery`, and BeeByte pattern matching.
  - **System & Unity (`include/SxIL2CPP/{System,Unity}/`, `src/{System,Unity}/`, `include.h`):** `TypeMap`, `String` (`NewTemp`/`NewPinned`/`Intern`), `Array<T>`/`ByteArray`, `List<T>`, `Dictionary<K,V>`, `Delegate`/`MulticastDelegate`/`ManagedCallback`, `Enum`, `Nullable`/`KeyValuePair`/`Span`/`ReadOnlySpan`, `Diagnostics` (`FastStackWalk`/`StackTrace`), full `Math` suite, `UnityObject`/`UnityObjectPtr<T>`, `Transform`/`Component`/`GameObject`/`Camera`/`Time`/`SceneManager`, and drop-in root `include.h`.
  - **Hooking & Inspector (`include/SxIL2CPP/{Hooking,Inspector}/`, `src/{Hooking,Inspector}/`):** Unified `Sx::Hook` + `ScopedHook<Ret(Args...)>` (MinHook/Dobby/Titanox/Substrate), native-patch-free `VTableHook`, cycle-safe `ObjectInspector`, and GC-callback-safe `ObjectScanner`.
  - **Standalone Dumpers (`include/SxIL2CPP/Dumper/`, `src/Dumper/`):** Cross-platform `Sx::Dumper::Normal` and `Sx::Dumper::Advanced` with 10 audit bugs fixed and 6 optimizations.
  - **Documentation:** Created `README.md`, `docs/GettingStarted.md`, `docs/Platforms.md`, `docs/ResolverAndPatterns.md`, `docs/ManagedTypesAndGC.md`, `docs/Hooking.md`, `docs/UnityHelpers.md`, `docs/Dumpers.md`, `.ai/ARCHITECTURE.md`, and `.ai/GOTCHAS.md`.
- **How:** Enforced thin-header rules (relative includes, zero OS/third-party headers in public `.hpp`), dynamic `RuntimeLayout` offset probing, `CacheRegistry` LIFO shutdown, and 1:1 pattern parity between `API/` and `Dumper::Advanced`.
- **Verification:** All C++20 modules compiled cleanly with MSVC `/std:c++20 /W4 /WX` and zero `-I` flags; live Windows x64 smoke tests passed for MinHook `ScopedHook`, `VTableHook`, `Inspector`, ABI/template static assertions, and header hygiene checks.
- **Open issues:** Full build-system files (`CMakeLists.txt`, `SxIL2CPP_v2.sln`/`.vcxproj`, `Android.mk`, `build/SxIL2CPP_v2.theos.mk`) and cross-platform CI verification on Linux, Android NDK, and iOS Theos.

---

### 2026-12-13 — Build Systems & Mock Runtime Test Suite
- **When:** 2026-12-13
- **Request:** Add Visual Studio, CMake, Android NDK, and iOS Theos build definitions, and compile and run end-to-end tests against a mock IL2CPP runtime.
- **Why:** Verify the complete static library builds cleanly with zero warnings and passes live runtime assertions across every subsystem (resolver, patterns/queries, bindings, GC handles, math, MinHook/VTableHook, inspector, and dumpers).
- **What:**
  - Created `CMakeLists.txt`, `SxIL2CPP_v2.sln`, `SxIL2CPP_v2.vcxproj`, `SxIL2CPP_v2.vcxproj.filters`, `build/Android.mk`, `build/Application.mk`, `build/SxIL2CPP_v2.theos.mk`.
  - Created `tests/MockGameAssembly.cpp` and `tests/TestRunner.cpp` (including only `../include.h`).
  - Updated `.gitignore` so `build/*.mk`, `SxIL2CPP_v2.sln`, and `SxIL2CPP_v2.vcxproj*` are tracked while `build_out/` is ignored.
- **How:** Configured `SxIL2CPP_v2` as a static library bundling MinHook (Windows), Dobby (Linux/Android/iOS JB), and audited Titanox (iOS non-JB), with `ObjectFileName=$(IntDir)%(RelativeDir)` in `.vcxproj` to prevent `Hook.cpp`/`hook.c` object collisions.
- **Verification:**
  - `MSBuild.exe SxIL2CPP_v2.sln /p:Configuration=Release /p:Platform=x64 /t:Rebuild` -> exit code `0` (0 errors, 0 warnings).
  - `MSBuild.exe SxIL2CPP_v2.sln /p:Configuration=Debug /p:Platform=x64` -> exit code `0` (0 errors, 0 warnings).
  - Built `MockGameAssembly.dll` and `TestRunner.exe` linked against `SxIL2CPP_v2.lib`, executed `TestRunner.exe` -> exit code `0`, **155 passed, 0 failed** across all 9 test groups.
- **Open issues:** Linux (GCC/Clang), Android Studio NDK (`arm64-v8a`/`armeabi-v7a`/`x86_64`), and iOS Theos (`arm64` JB & non-JB) builds are configured and guarded but have not been compiled on their native toolchains yet; real Unity game runtime validation remains pending.

---

### 2026-12-22 — Phases 0–5 Complete Feature Expansion, Hardening & Full Documentation Refresh
- **When:** 2026-12-22
- **Request:** Execute full 6-phase architectural upgrade (Phases 0–5) of `SxIL2CPP_v2` covering critical safety/ABI fixes, C#-style managed ergonomics, hardened 4-platform core & modular builds/CI, declarative `Sx::Mirror` + `Bindings` v2 + zero-slot-first hooking (`SmartRouter`/`HookHub`/`Quiescence`), `<4 MiB` `MetadataIndex` + `Query` v2 + `NameClassifier` + zero-HW-hook `Unity::Lifecycle` + `TripleSnapshot`/`CameraProjection`, single-pass `DumperPipeline` + `tools/sx_cli.py` + opt-in `DevBridge`/`Profile`/`CrashGuard` + `Platform::Env`, and opt-in `Binary/` analysis + `Coro<T>` + `Collections`/`ModernTypes` + `Physics`/`Rendering`/`Services` + `Memory::Patch` + `Tracer`/`Watch`, followed by full public documentation & `.ai/` handoff refresh.
- **Why:** Elevate `SxIL2CPP_v2` from a solid base toolkit into a complete, battle-hardened, zero-bloat, 4-platform C++20 IL2CPP reverse-engineering & modding platform across Unity 2018 through Unity 6 (6000+), while strictly maintaining thin-header hygiene, `SX_ENABLE_*=0` default opt-in discipline, and zero-slot non-jailbroken iOS compatibility.
- **What:**
  - **Phase 0 (Critical Safety, ABI & Ergonomics):**
    - Added `ManagedHandleTag` / `ManagedHandle` concept (`Core/Types.hpp`), `Core/Marshal.hpp`, and `System/ManagedArg.hpp` (`Sx::String s = "Hello";`, `Sx::Dictionary<Sx::String, Sx::Array<Sx::byte>> d = { {"key", u8"byte arr"} };`, nested `Dictionary<String, Object>` boxing).
    - Fixed `UnityDispatcher::RunSync` timeout stack UAF (`TaskState` + `shared_ptr<ResultBox>`), `BoundField` static-field guards + `GetStatic`/`SetStatic` + `GcWriteField`, `Hook` install activation race & `Disable()->Enable()` trampoline UAF (`OriginalSlot` + `EngineHint::Page` + `GetTelemetry`), `VTableHook` (`SafeMem::ReadNoFault`, Unity 2021.2+ `virtualMethodPointer`, derived-class propagation, `arm64e` PAC), `ObjectScanner` (`FlatPtrSet` + word-0 `memcpy` safe on `GC_malloc_atomic` + `ScopedGcDisable`), `ManagedCallback` dynamic `ClosureMethodBlock` + deferred retirement, `NullableLayout`/`NullableView` (Mono vs CoreFX), `Quaternion::ToEuler` (Unity Y-X-Z + gimbal lock), `ObjectInspector` (DAG `<ref 0x...>` vs `<cycle>` + UTF-8 surrogates), `Log` (standard C++20 `__VA_OPT__`, 8-slot `AddSink`/`RemoveSink`, 64-entry `GetRecentLogs`), `Initializer` publication race (`ProbeRuntimeLayout` before `g_initialized`), `DynLib` (split-APK `extractNativeLibs="false"`, zero `RTLD_NOLOAD` leaks, Mach-O `LC_DYLD_EXPORTS_TRIE` + bounds-checked `LC_SYMTAB`), and byte-for-byte `Dumper ↔ API` canonical unquoted pattern parity.
  - **Phase 1 (Hardened 4-Platform Core, Modular Builds & Multi-ABI CI):**
    - Created `Platform/SafeMem.{hpp,cpp}`, `Platform/Paths.{hpp,cpp}`, `Platform/ModuleWatcher.{hpp,cpp}`, single-pass `O(S)` `DynLib::EnumerateExports` + affix learner in `Core/Exports.cpp`, and non-blocking `Sx::InitAsync`/`CancelInitAsync`.
    - Created 7 modular umbrellas (`core.h`, `api.h`, `system.h`, `unity.h`, `hooks.h`, `inspector.h`, `dumper.h`), modular CMake targets (`SxIL2CPP::Core`, `Hooks`, `Inspector`, `Dumper`, `SxIL2CPP_v2`), `SxIL2CPP_v2.props`, `Win32` (`x86`) VS configs, `scripts/prebuild_dobby.{sh,ps1}`, `.github/workflows/ci.yml`, and portable 4-profile `MockGameAssembly` (`default`, `unity2022_corefx`, `unity2019_mono`, `unity6_obfuscated`).
  - **Phase 2 (Declarative `Mirror`, `Result`, `DebugChecks`, `Bindings` v2, 3-Tier `RuntimeLayout`, Zero-Slot Hooking):**
    - Created `Core/Result.hpp`, `Core/DebugChecks.hpp` (`SX_DEBUG_CHECKS`, `SX_CHECK_*`, `VerifyDirectCallAbi`), and `API/Mirror.hpp` (`Sx::Mirror<Derived, Base>`, macro-free primitives + `SX_MIRROR_*`, `TypeMapTraits` auto-integration).
    - Upgraded `Core/Bindings.{hpp,cpp}` (`TinyResolver`, 3-state `BindState`, intrusive `CacheRegistry` auto-reset, `CallDirect`/`CallVirtual`/`TryInvoke`, `ResolveChain`, `BindingSet`/`BindingHealthReport`), `API/Class.{hpp,cpp}` (lock-free `FlatClassTable` + `FieldsSpan`/`MethodsSpan`), and `Core/RuntimeLayout.{hpp,cpp}` (3-tier Name → Structural → Fallback + Unity 6 probes).
    - Created `Hooking/Quiescence.{hpp,cpp}` (16-stripe 64B cache-line lock-free draining), `Hooking/HookHub.{hpp,cpp}` (zero-JIT 32-slot static stub pool + RCU priority chains), and `Hooking/SmartRouter.{hpp,cpp}` (`ICall` → `VTable` → `PageFault` → `Hardware`/`Inline` waterfall + `ICallHook` + ABI-aware `CallMethodOriginal` + `GetBudget`/`BudgetSummary`).
  - **Phase 3 (`MetadataIndex`, `Query` v2, `NameClassifier`, Stateful Callbacks, `Unity::Lifecycle`, `TripleSnapshot`, Unity 2018–6000+):**
    - Created `API/NameClassifier.{hpp,cpp}` (ASCII + Unicode obfuscation classifier + `SemanticObfTag`), `API/MetadataIndex.{hpp,cpp}` (`<4 MiB` CSR inverted graph), and upgraded `API/Query.{hpp,cpp}` & `API/Domain.{hpp,cpp}` (relational edges, `HasFieldMultiset`, DP `HasFieldSubsequence`, `HasEnumValues`, `Between`/`Nth`, weighted fuzzy `FindBest`/`FindTopK`).
    - Upgraded `System/Delegate.{hpp,cpp}` with zero-JIT stateful C++20 `ManagedCallback` closures (`CreateClosure`/`CreateAction`/`CreateFunc`/`CreateUnityAction`) and RAII `EventSubscription`.
    - Created `Unity/Lifecycle.{hpp,cpp}` (zero-HW-hook `ExecuteTasksVTable` → lazy `PlayerLoop` → `BeforeRenderEvent` → `Manual`), `Unity/Snapshot.hpp` (`TripleSnapshot<T>` + `UnityObjectCache<T>`), `Unity/Screen.{hpp,cpp}` (`Screen` + `CameraProjection`), and expanded `Unity/Engine.{hpp,cpp}` (`Behaviour`, `Scene`, `GameObject::FindByPath`/`FindObjectsByType`, `CallDirect` hot paths).
  - **Phase 4 (`DumperPipeline`, `tools/sx_cli.py`, Opt-In `DevBridge`/`Profile`/`CrashGuard`, `Platform::Env`, Zero-Alloc Polish):**
    - Created `src/Dumper/JsonDumper.cpp`, `src/Dumper/DumperPipeline.cpp`, Pattern Collision Linter (`LintPatterns`, `// [COLLISION xN]`, `"unique"`), `StreamJsonToCallback`, and zero-pip `tools/sx_cli.py` (`diff`, `sdkgen --matrix`, `export` for 6 RE tools, `connect`).
    - Created `Platform/Env.{hpp,cpp}`, opt-in `DevBridge/DevBridge.{hpp,cpp}` (HTTP/1.1 + RFC 6455 WS + 13 JSON-RPC + embedded SPA + opaque `HandleTable`), opt-in `Core/Profile.{hpp,cpp}` (`SaveCache`/`LoadCache`/`LoadOverrides`/`ApplyOverridesJson`), and opt-in `Diagnostics/CrashGuard.{hpp,cpp}`.
    - Added zero-alloc `String::SmallCStr<N>`/`ToUtf8(span)`/`Equals(sv)` + transparent `Intern`, `List::Pin()` (`PinnedListView<T>`) + lock-free `ListMethodCache`, and `Dictionary::operator[]` (`ValueProxy`) + `DictMethodCache`.
  - **Phase 5 (Binary Analysis, Coroutines, Modern Collections/Types, Extended Unity, Atomic `Patch`, `Tracer`, `Watch`, Final Docs):**
    - Created opt-in `Binary/{ImageView,Pattern,XRefEngine,GlobalMetadata,ExportRecovery}.{hpp,cpp}` (`SX_ENABLE_BINARY_ANALYSIS`, default `0`).
    - Created opt-in `Unity/Coroutine.{hpp,cpp}` (`SX_ENABLE_COROUTINES`, default `0`), `System/Collections.hpp` (`HashSet`/`Queue`/`Stack`), `System/ModernTypes.hpp` (`DateTime`/`TimeSpan`/`Guid`/`Decimal`/`ValueTuple`/`NativeArray`/`AsyncOperation`/`Task`), and `Unity/{Physics,Rendering,Services}.{hpp,cpp}`.
    - Created always-on `Memory/Patch.{hpp,cpp}` (atomic RAII cross-arch patcher), opt-in `Diagnostics/Tracer.{hpp,cpp}` (`SX_ENABLE_TRACER`, Perfetto JSON), and opt-in `Diagnostics/Watch.{hpp,cpp}` (`SX_ENABLE_WATCH`, Tier 1 `FieldWatcher` + Tier 2 4-platform write traps).
    - Updated all 14 documentation & AI handoff files: `README.md`, `docs/{GettingStarted,Platforms,ResolverAndPatterns,ManagedTypesAndGC,Hooking,UnityHelpers,Dumpers}.md`, **NEW** `docs/DevBridgeAndTooling.md`, **NEW** `docs/BinaryAnalysis.md`, and `.ai/{ARCHITECTURE,CONVENTIONS,GOTCHAS,WORKLOG}.md`.
- **How (Key Bugs Caught & Fixed During Implementation):**
  - Caught MSVC x64 non-aggregate hidden-`sret` crash on 4-byte `Unity::Scene` during Gate 3 live testing → removed user-declared constructors and locked `static_assert(std::is_aggregate_v<Scene>)`.
  - Caught C++ `<:` digraph issue when `tools/sx_cli.py sdkgen` passed `::Sx::` expressions inside `SX_MIRROR_*` macro calls → wrapped query expressions in parentheses.
  - Aligned `SX_ENABLE_CRASHGUARD == 0` inline stubs + `.cpp` disabled anchor with `DevBridge`/`Profile`/`Binary`/`Tracer`/`Watch`/`Coroutine` so omitted opt-in `.cpp` files link cleanly with zero overhead and zero `LNK4221` warnings.
  - Moved `VTableHook.cpp` into `SxIL2CPP_Core` so `Unity::Lifecycle` links standalone even when `SX_ENABLE_HOOKS=OFF`.
- **Verification:**
  - **Gates 1–4 (Full MSBuild + CMake + CTest + Hygiene):** All passed with 0 errors, 0 warnings, 0 failures on both `x64` and `Win32` (`x86`): Gate 4 verified 71/71 headers under zero-`-I` `/W4 /WX` hygiene, MSBuild `Release|x64`/`Debug|x64`/`Release|Win32`, 4/4 CTest profiles (`714`/`714`/`708`/`719` x64; `714`/`714`/`708`/`718` Win32), and isolated opt-in live tests (`101/101` x64 & Win32 covering live localhost `DevBridge` HTTP/RPC/WS, `Profile` cache/hotfix, and `CrashGuard`).
  - **Phase 5 Module Verification (x64 & Win32, `/std:c++20 /W4 /WX`, zero `-I` hygiene):**
    - `Binary/*`: 40/40 TUs (`=0` & `=1`), live runtime `127/127` x64 & `121/121` Win32 (`=1`), `17/17` (`=0`), plus `15/15` `MockGameAssembly` integration on x64 & Win32.
    - `Memory::Patch`, `Tracer`, `Watch`: all TUs (`=0` & `=1`), live runtime `219/219` (`=1`, Perfetto JSON validated by Python `json.load`) & `82/82` (`=0`) on both x64 & Win32 (including live Windows `DR0–DR3` VEH watchpoints).
    - `Coroutine`, `Collections`, `ModernTypes`, `Physics`/`Rendering`/`Services`: 22/22 TUs (`CORO=0` & `CORO=1`, verified zero `<coroutine>` when `0`), live runtime `335/335` (`CORO=1`) & `302/302` (`CORO=0`) on both x64 & Win32.
    - `tools/sx_cli.py`: `py_compile`, live `diff`, `sdkgen` (compiled generated C++20 headers under MSVC `/W4 /WX` on x64 & Win32), all 6 `export` targets, and live localhost `connect` passed.
    - **Final Verification Gate:** Programmatic 100% build audit (`77` public `.hpp` + `8` umbrellas = `85` headers, `64` `src/**/*.cpp`, `BUILD_AUDIT_MISSING=0`, `STALE_COUNT=0` across CMake, VS `.vcxproj*`, `Android.mk`, `SxIL2CPP_v2.theos.mk`); MSBuild 4-config rebuild (`Debug|x64`, `Debug|Win32`, `Release|x64`, `Release|Win32`, `/p:TreatWarningAsError=true`) all exit `0`; Per-Header Hygiene Gate `85/85` x64 & `85/85` Win32 exit `0`; CMake Default + 4-profile CTest (`4/4` x64 & Win32) exit `0`; MSBuild-linked `TestRunner.exe` (`Release|x64`: `820`/`820`/`814`/`825`, `Release|Win32`: `820`/`820`/`814`/`824`, 0 failures); CMake All-7-Opt-In (`DEVBRIDGE`/`PROFILES`/`CRASHGUARD`/`BINARY_ANALYSIS`/`COROUTINES`/`TRACER`/`WATCH` all `ON`) build + `4/4` CTest + `57/57` live 7-feature smoke test exit `0` on both x64 & Win32; `python -m py_compile tools/sx_cli.py` exit `0`.
- **Open issues:**
  - Native toolchain compilation and live hardware execution on **Linux** (GCC/Clang `x64`/`arm64`, ASan/UBSan/TSan), **Android NDK** (Root & Non-Root `arm64-v8a`/`armeabi-v7a`/`x86_64`, split-APK, BlueStacks native bridge, non-root `mprotect` watchpoints), and **iOS** (Xcode/Theos `arm64`/`arm64e`, Non-JB Titanox 6-HW-slot + `EngineHint::Page`, JB Dobby/ElleKit/Substrate, Mach `arm_debug_state64_t` watchpoints) are implemented, guarded, and CI-configured, but still require execution on native Linux/Android/iOS hosts/devices and real shipping Unity 2018–6000+ games.

---

### 2026-12-22 — Complete Obsidian Knowledge Vault (`obsidian_vault/`) & Full Cross-Referenced Reference Docs
- **When:** 2026-12-22
- **Request:** Create a complete, richly cross-referenced Obsidian vault in `obsidian_vault/` mapping out every function, type, overload, and feature of `SxIL2CPP_v2` with clear explanations, `[[wikilink]]` cross-references between related APIs (e.g., `String`, `Action`, `Delegate`, `MulticastDelegate`, `Func`, `ManagedCallback`, `EventSubscription`, etc.), and real-world C++20 examples, AND upgrade the repository documentation (`docs/*.md`, `docs/APIReference.md`, `README.md`) to match as complete, cross-referenced reference docs.
- **Why:** Provide both an interactive graph-navigable knowledge base for Obsidian (Graph View + JSON Canvas + MOCs + Concepts + Recipes) and standalone Git/web-readable reference documentation covering 100% of `SxIL2CPP_v2`'s 77 public headers, 9 root config/umbrella headers, and `tools/sx_cli.py` CLI without any unverified signatures.
- **What:**
  - **Created `obsidian_vault/` (105 files total):**
    - `.obsidian/{app,appearance,core-plugins,graph}.json` (4 pre-configured Obsidian config files with 9 color-coded Graph View groups).
    - `00 - Home.md` (Dashboard MOC) and `Architecture Map.canvas` (JSON Canvas 1.0 with 115 nodes — 100 file nodes covering 100% of `.md` notes, 10 layer groups, 5 architectural callouts — and 22 labeled dependency edges).
    - `01 - Concepts/` (7 deep conceptual guides: `ManagedHandle & GC Safety`, `C-Sharp Style Ergonomics`, `Obfuscation & Pattern Matching`, `Cross-Platform Architecture`, `Non-JB iOS 6-Hook Budget Strategy`, `Threading & Main-Thread Dispatch`, `Compile-Time & Opt-In Policy`).
    - `02 - Platform & Core/` (23 notes: `_Platform & Core MOC`, `Config & Umbrellas`, all 6 `Platform/*.hpp`, all 15 `Core/*.hpp`).
    - `03 - API & Reflection/` (16 notes: `_API & Reflection MOC` + all 15 `API/*.hpp`).
    - `04 - System Types/` (15 notes: `_System Types MOC` + all 13 `System/*.hpp`, with dedicated split notes for `Delegate & MulticastDelegate` and `Action Func & ManagedCallback` plus full C#-style initialization & pointer extraction docs).
    - `05 - Unity Engine/` (10 notes: `_Unity Engine MOC` + all 9 `Unity/*.hpp`).
    - `06 - Hooking & Memory/` (8 notes: `_Hooking & Memory MOC` + all 5 `Hooking/*.hpp` + `Memory/Patch.hpp` + `Titanox Non-JB iOS`).
    - `07 - Dumpers Binary & Tooling/` (14 notes: `_Dumpers & Tooling MOC`, `Dumper Pipeline`, `Offline CLI (sx_cli)`, `ObjectInspector`, `ObjectScanner`, `DevBridge`, `CrashGuard`, `Tracer & Perfetto`, `Watch & FieldWatcher`, and all 5 `Binary/*.hpp`).
    - `08 - Real-World Recipes/` (6 notes: `_Recipes MOC` + 5 end-to-end recipes covering ESP/Aimbot snapshots, BeeByte obfuscation survival, Non-JB iOS 6-hook budget, Non-Root Android/BlueStacks, and mobile live debugging with DevBridge/Watch).
  - **Created `docs/APIReference.md`:** Master cross-referenced API & symbol directory explicitly mapping 87/87 components (`77/77` `include/SxIL2CPP/**/*.hpp`, `9/9` root `.h`, `tools/sx_cli.py`), 5 feature-to-feature XRef clusters, macro/target matrices, and a 21-row task decision guide.
  - **Upgraded all 9 existing `docs/*.md` guides & `README.md`:** Enriched `GettingStarted.md`, `Platforms.md`, `ResolverAndPatterns.md`, `ManagedTypesAndGC.md`, `UnityHelpers.md`, `Hooking.md`, `Dumpers.md`, `DevBridgeAndTooling.md`, `BinaryAnalysis.md`, and `README.md` with full subsystem function coverage, cross-reference matrices, `[See also]` links to sibling guides and `obsidian_vault/` notes, C#-style initialization + `.Raw()`/`.Get()`/`ManagedArg` usage, and Obsidian vault quick-start instructions.
- **How:** Authored the Obsidian vault and public documentation in coordinated modular passes followed by an automated link, schema, and C++ header-parity audit. The audit caught and fixed 85 non-table escaped alias pipes (`[[Target\|Alias]]` → `[[Target|Alias]]` outside tables), 2 GFM table cell splits (`||` → `\|\|` inside inline code), and 28 header-mismatched C++ snippets across 16 vault notes and 2 docs guides before final re-verification.
- **Verification:**
  - Executed automated Python vault & documentation verification (link, anchor, YAML/JSON schema, header symbol parity, and repository hygiene checks) → exit code `0` (**0 errors, 0 warnings**):
    - Vault: `105/105` files (`100` `.md`, `1` `.canvas`, `4` `.obsidian/*.json`), `5/5` valid JSON, Canvas `115` nodes (`100/100` `.md` coverage) & `22` edges, `100/100` valid YAML frontmatter, `2,144` wikilinks (avg `21.44`/note), `0` broken wikilinks, `0` broken anchors, `0` orphan notes (`100/100` reachable from `00 - Home.md`), `22/22` Mermaid diagrams valid.
    - Docs & README (`11` files): `984` relative Markdown links, `0` raw-space URLs, `0` broken links, `0` broken anchors, `0` leaked wikilinks.
    - Coverage & Accuracy: `87/87` (`77` `.hpp` + `9` root `.h` + `tools/sx_cli.py`) in `obsidian_vault/`, `docs/`, and `docs/APIReference.md`; `25/25` critical symbols verified against headers; `0` unknown `Sx::*` identifiers.
    - Security & Git hygiene: `288` text files scanned (`0` secret/stray hits), `0` C++ source files modified, `git check-ignore` on `116` vault/docs files (`0` ignored).
- **Open issues:** No C++ code was changed in this documentation/vault pass; prior MSBuild/CMake/CTest verification remains valid.

---

### 2026-12-22 — Dedicated Per-OS Beginner Setup Guides & Release Hygiene
- **When:** 2026-12-22
- **Request:** Create 4 dedicated beginner-friendly per-OS setup guides (`docs/setup/{Windows,Linux,Android,iOS}.md`), wire clean navigation links into `README.md`, `docs/Platforms.md`, `docs/GettingStarted.md`, and `docs/APIReference.md`, finalize `.gitignore` / Titanox attribution / release hygiene, and run a full automated verification pass across the entire repository.
- **Why:** Provide copy-paste, OS-specific onboarding walkthroughs covering all 4 supported platforms (Windows `x64`/`Win32` VS 2022 & CMake + MinHook, Linux `x86_64`/`aarch64` CMake + prebuilt Dobby & `LD_PRELOAD`, Android Root & Non-Root multi-ABI + Gradle/CMake/`ndk-build` + BlueStacks/emulator native bridge & Split-APK, and iOS Non-JB Titanox 6-hook `.ipa` sideloading + JB Rootless/Rootful Theos) while guaranteeing link/anchor integrity, C++20 API accuracy, and clean repository hygiene.
- **What:**
  - Created `docs/setup/Windows.md`, `docs/setup/Linux.md`, `docs/setup/Android.md`, and `docs/setup/iOS.md`.
  - Updated `README.md` (Supported Platforms table + Documentation Map + Repository Layout), `docs/Platforms.md` (top & Section 3 beginner setup tables without altering existing `#heading` anchors), `docs/GettingStarted.md` (first-time OS setup callout), and `docs/APIReference.md` (`Per-OS Beginner Setup Guides (docs/setup/)` table).
  - Anchored Visual Studio output patterns in `.gitignore` so all 213 vendored Dobby files are tracked, added Obsidian local workspace ignores, added `third_party/titanox/NOTICE.txt`, and sanitized `third_party/titanox/CHANGES.md`, `README.md`, and `.ai/WORKLOG.md` for public release.
  - Fixed `docs/setup/Linux.md` (`Sx::CacheRegistry` → `Core/CacheRegistry.hpp` shutdown hooks) caught during independent C++ API ground-truth verification.
- **How:** Performed surgical navigation updates preserving all existing anchors and leaving all C++ source, header, and build files untouched, followed by automated link, anchor, C++ header-symbol parity, and repository hygiene checks.
- **Verification:**
  - Automated docs & setup verification → exit `0` (**0 errors, 0 warnings**): `15/15` public Markdown files (`README.md` + `10` `docs/*.md` + `4` `docs/setup/*.md`), `1,136` relative Markdown links (`0` broken, `0` case mismatches, `0` raw-space URLs, `0` broken anchors, `0` leaked wikilinks, `0` gitignored); `227` `Sx::*` chains in `docs/setup/*.md` (`1,323` across all `15` docs) verified against `86` public headers (`0` unknown identifiers, `0` unknown `SX_*` macros, `0` hallucinated APIs); `526` repo text files scanned excl. `.git/` (`0` hardcoded local paths/secrets, `0` stray scripts); `0` C++ source/header/build files modified.
  - Automated Obsidian vault verification → exit `0` (**0 errors, 0 warnings**): `105/105` Obsidian vault files (`100` `.md`, `1` `.canvas`, `4` `.obsidian/*.json`), `100/100` canvas coverage, `2,144` wikilinks (`0` broken, `0` orphans), `87/87` header/CLI coverage across vault, `docs/`, and `docs/APIReference.md`.
- **Open issues:** No C++ code or build definitions were changed; prior MSBuild/CMake/CTest verification remains valid.

---

### 2026-12-22 — Standalone Concise Human Documentation & AI-Only Vault Boundary
- **When:** 2026-12-22
- **Request:** Decouple all user-facing documentation (`README.md`, `docs/*.md`, `docs/setup/*.md`) from `obsidian_vault/` (keeping `obsidian_vault/` strictly as a deep AI-only knowledge base), and rewrite all human docs to be concise, easy to read in plain English, leading each feature with what it is and what it is mainly used for, backed by many short copy-paste examples while still covering 100% of features.
- **Why:** Human developers need fast, scannable, example-first standalone documentation with only the essential must-know details, while AI agents benefit separately from the deep cross-linked `obsidian_vault/` reference without cluttering human navigation.
- **What:**
  - Rewrote all 15 human documentation files (`README.md`, `docs/APIReference.md`, all 9 `docs/*.md` guides, and all 4 `docs/setup/*.md` guides), reducing total length from `7,616` lines to `3,534` lines (`-54%`) while removing all `484` `obsidian_vault/` links (`0` remaining) and providing `131` short code blocks (`85` C++20 snippets + `46` CLI/build snippets).
  - Preserved line 1 of `README.md` (`# SxIL2CPP_v2 (vibecoded)`) and kept `obsidian_vault/` (`105` files) completely intact on disk.
  - Updated `AI_GUIDELINES.md` to explicitly document the boundary: `obsidian_vault/` is strictly for AI agents, whereas `README.md` and `docs/` are standalone concise human documentation that must never link to `obsidian_vault/`.
- **How:** Rewrote each guide in plain developer English using a uniform pattern (what the feature is & main use -> short example -> compact API table & must-know rules), cross-linking strictly inside `docs/` and verifying every C++ symbol, macro, and CLI flag against the 89 source headers and `tools/sx_cli.py`.
- **Verification:**
  - Automated human-documentation verification -> exit code `0` (**0 errors, 0 warnings**): `0` `obsidian` hits across all 15 human docs, `obsidian_vault/` untouched (`105/105` files, `0` git diffs), `87/87` component coverage (`77` `.hpp` + `9` root `*.h` + `tools/sx_cli.py`) in both `docs/APIReference.md` and the 9 `docs/*.md` guides, `659` `Sx::*` chains / `312` `Type::Member` pairs / `288` `SX_*` macros verified against headers, `0` broken relative links/anchors, `0` privacy/secret hits, `0` C++/build files modified.
- **Open issues:** No C++ code or build files were changed; prior MSBuild/CMake/CTest verification remains valid.

---

### 2026-12-22 — 80 Dedicated Per-Feature Docs, Searchable Master Feature Index & AI Doc-Sync Rule
- **When:** 2026-12-22
- **Request:** Split the user documentation so every single feature has its own short, clean, plain-English `.md` file with multiple quick examples (e.g. `docs/features/system/String.md`), build one searchable master index (`docs/APIReference.md`) linking every feature to its own page, and add a mandatory rule to `AI_GUIDELINES.md` requiring per-feature docs and the master index to stay in sync whenever any feature is added, changed, or removed.
- **Why:** Let human users search one master file (`docs/APIReference.md`) and jump directly to a focused, fast-to-read guide for any individual feature without wading through multi-feature documents or internal AI reference material.
- **What:**
  - Created **80 dedicated per-feature `.md` pages** under `docs/features/` (`platform/` 7, `core/` 15, `api/` 15, `system/` 14, `unity/` 9, `hooking/` 7, `tooling/` 13), averaging `81.2` lines (`57–96` lines each) with `243` short multi-situation quick examples (`2–4` per page), compact `## Key APIs` tables, and `## Good to Know` / `## See Also` links.
  - Rebuilt `docs/APIReference.md` (`191` lines) as the single searchable **Master Feature Index** linking all `80/80` dedicated per-feature pages (`87/87` headers/CLI + `third_party/titanox`) directly to their own files.
  - Updated `README.md` (preserving line 1 `# SxIL2CPP_v2 (vibecoded)`) and all 9 subsystem overview guides (`docs/*.md`) to link directly to every per-feature page under `docs/features/`.
  - Added the mandatory per-feature documentation maintenance rule to `AI_GUIDELINES.md`.
- **How:** Verified every API name, method, overload, macro, and CLI flag across all 95 human docs against all 89 source headers and `tools/sx_cli.py`, catching and fixing 15 subtle symbol/shorthand mismatches (`MulticastDelegate::InvocationList`, `Sx::ClassQuery`, `Sx::Hook::SmartRouter`, `Sx::System::TypeMapTraits<T>`, expanded `SX_LOG_*` / `PlayerPrefs` / `titanox_orig_disarm` names).
- **Verification:**
  - Automated per-feature documentation verification -> exit code `0` (**0 errors, 0 warnings**): `80/80` feature pages created (`57–96` lines, `281` code fences), `80/80` linked in `docs/APIReference.md` & across the 9 overview guides, `87/87` component coverage + `third_party/titanox`, `0` `obsidian` hits across all `95` human docs (`obsidian_vault/` untouched `105/105`), `2,021` `Sx`/`titanox` chains / `680` `Type::Member` pairs / `547` macros / `993` member calls / `1,160` API table symbols verified against `89` headers, `963` links & `17` anchors (`0` broken), `0` privacy/secret hits, `0` C++/build files modified.
- **Open issues:** No C++ code or build files were changed; prior MSBuild/CMake/CTest verification remains valid.


---

### 2026-12-23 — Real BoehmGC `ObjectScanner` ABI Rewrite, Unity 6 64-Bit `Il2CppGCHandle`, `ObjectInspector` Hardening & Docs Sync
- **When:** 2026-12-23
- **Request:** Audit `ObjectScanner`, `ObjectInspector`, `GcHandle`, and all `Exports.hpp` signatures against real Unity `2022.3` and Unity 6 (`6000.3` / `6000.5`) `libil2cpp` + BoehmGC (`bdwgc`), fix all critical ABI/locking/safety bugs, expand mock + unit test coverage, and synchronize human docs, `obsidian_vault/`, and `.ai/` records.
- **Why:**
  - `ObjectScanner` treated `il2cpp_gc_foreach_heap`'s callback argument as `Il2CppObject*` instead of `const il2cpp_heap_chunk*` (`{ void* start; uint32_t size; }`), returning 0 objects on real Unity, called `il2cpp_gc_foreach_heap` without `il2cpp_stop_gc_world`/`il2cpp_start_gc_world` (`GC_ASSERT(I_HOLD_LOCK())` abort / data race), and invoked `ClassMatchesTarget` (`Class::Init`) reentrantly inside `il2cpp_class_for_each`.
  - Unity 6 (`6000.3+`) widened `Il2CppGCHandle` from `uint32_t` to `void*` (64-bit pointer), causing guaranteed truncation crashes in `GcHandle` and `Exports.hpp` on 64-bit Unity 6; `GcWeakRef(..., trackResurrection=true)` also triggered BoehmGC `NotSupported`/`IL2CPP_NOT_IMPLEMENTED` aborts; and `Exports.hpp` carried an unused phantom export `il2cpp_array_addr_with_size`.
  - `ObjectInspector` lacked `SafeMem` guards for live ImGui/render-thread reads, missed `FieldAttr::HasFieldRVA` and `il2cpp_class_get_data_size` bounds checks on static fields, and lacked depth-cap/cycle guards on class parent-chain walks.
- **What:**
  - **Code & Tests (9 files):**
    - `include/SxIL2CPP/Core/Types.hpp`, `include/SxIL2CPP/Core/Exports.hpp`, `include/SxIL2CPP/Core/GcHandle.hpp`, `src/Core/GcHandle.cpp`: Introduced `using Il2CppGCHandle = uintptr_t;`, migrated `il2cpp_gchandle_*` and `GcRoot`/`GcPinned`/`GcWeakRef` `.Handle()`/`.Release()` to `Il2CppGCHandle`, downgraded `GcWeakRef(obj, true)` with `SX_LOG_WARN`, and removed phantom `il2cpp_array_addr_with_size` (`165` exports total: `76` REQ + `89` OPT).
    - `include/SxIL2CPP/Inspector/ObjectScanner.hpp`, `src/Inspector/ObjectScanner.cpp`: Rewrote `FindHeapObjects` with two-phase `PopulateValidClasses`, `ScopedGcDisable` + `ScopedStopGcWorld` (zero allocs/locks/IL2CPP calls while stopped), single-pass BoehmGC 4 KB `hblk` 1-chunk lookbehind (`Il2CppHeapChunk`) + `SafeMem::IsReadable` + `monitor` sanity + automatic `il2cpp_gchandle_foreach_get_target` fallback; added zero-world-stop `FindGCHandleObjects`.
    - `src/Inspector/ObjectInspector.cpp`: Guarded live object/field/string/array/struct/static reads with `SafeMem::ReadNoFault`/`IsReadable`, added `<rva>` (`FieldAttr::HasFieldRVA`) & `<out-of-bounds>` (`il2cpp_class_get_data_size`) checks, added depth cap (`64`) + cycle guard on parent chains, added `il2cpp_type_is_byref` handling, and standardized init/export checks.
    - `tests/MockGameAssembly.cpp`, `tests/TestRunner.cpp`: Added 64-bit Unity 6 `Il2CppGCHandle` tests, `GcWeakRef` downgrade tests, realistic 4 KB `hblk` chunk emission (small/large/exact-page/free-block/interior-`klass`/bad-`monitor` traps + `StopWorld`/`GC_disable`/non-reentrant `class_for_each` assertions), `FindGCHandleObjects` tests, and `ObjectInspector` RVA/OOB/`SafeMem` tests.
  - **Docs, Vault & `.ai/` (15 files):**
    - Human docs: `docs/features/tooling/ObjectScanner.md`, `docs/features/tooling/ObjectInspector.md`, `docs/features/core/GcHandle.md`, `docs/features/core/Types.md`, `docs/APIReference.md`, `docs/DevBridgeAndTooling.md`, `docs/GettingStarted.md`.
    - AI vault: `obsidian_vault/07 - Dumpers Binary & Tooling/ObjectScanner.md`, `obsidian_vault/07 - Dumpers Binary & Tooling/ObjectInspector.md`, `obsidian_vault/07 - Dumpers Binary & Tooling/_Dumpers & Tooling MOC.md`, `obsidian_vault/02 - Platform & Core/GcHandle & WriteBarrier.md`, `obsidian_vault/02 - Platform & Core/Exports.md`, `obsidian_vault/02 - Platform & Core/Types & Handles.md`.
    - `.ai/`: `.ai/GOTCHAS.md`, `.ai/WORKLOG.md`.
- **How:** Preserved 100% source compatibility for `FindHeapObjects` while adding `FindGCHandleObjects`, using `uintptr_t` for `Il2CppGCHandle` so 32-bit Unity 2019–2022 zero-extends cleanly while 64-bit Unity 6 (`6000.3+`) pointer handles remain intact, and kept human docs strictly decoupled from `obsidian_vault/`.
- **Verification:**
  - MSVC x64 Release (`/W4 /WX` + `SX_HEADER_HYGIENE_TESTS=ON`): `4/4` CTest profiles passed (`default`, `unity2022_corefx`, `unity2019_mono`, `unity6_obfuscated`), 0 warnings.
  - MSVC x64 Release with all 7 opt-in modules enabled (`DEVBRIDGE`, `PROFILES`, `CRASHGUARD`, `BINARY_ANALYSIS`, `COROUTINES`, `TRACER`, `WATCH`) + `SX_HEADER_HYGIENE_TESTS=ON` + `/W4 /WX`: `4/4` CTest profiles passed, 0 warnings.
  - MSVC Win32 (32-bit) Release (`/W4 /WX`): `4/4` CTest profiles passed, 0 warnings.
  - Verified doc decoupling (`0` `obsidian_vault` references in `docs/` & `README.md`), `README.md` line 1 intact, zero stale `il2cpp_array_addr_with_size` / `166` export hits, relative link integrity across modified docs, and zero hardcoded local paths or secrets.
- **Open issues:** Live testing on shipping Unity `2022.3` and Unity 6 (`6000.3+`/`6000.5`) binaries (including `il2cpp_custom_attrs_construct` 2-arg signature on Unity `6000.5` if ever used in `src/`) remains a runtime follow-up.

---

### 2026-12-25 — Titanox Round 2 Hardening, `SxIL2CPP_v2` Hooking Integration Overhaul, Host Mach-Mock Tests & Full Docs Sync
- **When:** 2026-12-25
- **Request:** Deep-audit and harden `third_party/titanox/` (Track A) and its full `SxIL2CPP_v2` hooking/memory/build integration (Track B), add host-runnable Titanox unit test coverage, fix Apple Clang 14–18 / `iPhoneOS.sdk` portability blockers, and synchronize all human docs (`docs/`), AI vault notes (`obsidian_vault/`), and `.ai/` logs.
- **Why:**
  - Audit uncovered critical real-device iOS risks in `third_party/titanox/` (unhook/re-hook stepper races, HW+PAGE same-16KB-page livelock, missing `<mach/mach_vm.h>` in `iPhoneOS.sdk`, compound-literal `OS_UNFAIR_LOCK_INIT` Clang C11 error, FPAC `AUTIA` trap risk on `arm64e`, watchpoint `__wvr`/`__wcr` clobbering, missing exception-port chaining, unprefixed MIG symbol collisions, and zero test coverage).
  - Integration audit uncovered Clang 14–18 `std::atomic_ref` compile failures, Clang `-W#pragma-messages`/`-Wunused-function` `-Werror` errors, raw `Hook`/`ICallHook` original-call infinite loops on Titanox, `SmartRouter::InstallICall` double-attach UAF & default HW-slot waste, non-Windows pre-quiescence `originalSlot` clearing, `HookHub` `VTable`/`ICall` key collisions & LIFO shutdown inversion, `Patch` + `TITANOX_ENGINE_PAGE` status mismatch, and stale docs.
- **What:**
  - **Track A — `third_party/titanox/` & `tests/TestTitanox.cpp`:**
    - `third_party/titanox/include/{hook.h,titanox_orig.h,titanox_hook.h}`, `third_party/titanox/src/{hook.c,mach_excServer.h,mach_excServer.c}`, `third_party/titanox/CHANGES.md`: Implemented all 27 Round 2 hardening fixes + 8 audit follow-ups — `TITANOX_MAX_HOOKS = 256`, `titanox_error_t` / `titanox_last_error()`, `titanox_max_hooks()`, `titanox_shutdown()`, `titanox_hook_batch()`/`unhook_batch()`, opt-in `#ifdef TITANOX_LEGACY_API` aliases, token-based `titanox_orig_arm_token()`/`disarm_token()` + `titanox::OrigGuard` + variadic PAC-safe `OrigFn`, `TITANOX_CALL_ORIG0`/`_VOID0`, release-ordered pre-published PAC-signed `*out_orig`, HW+PAGE tombstones & `step_pc` matching, orthogonal HW+PAGE state, 2nd PAGE hook deferral, FPAC-safe `ptrauth_strip`, `EXC_ARM_BREAKPOINT` vs `EXC_ARM_DA_DEBUG` subcode filtering + non-`BRK` verification, `task_swap_exception_ports` + 6-behavior `forward_to_saved_port`, `TITANOX_ERR_SELF_PAGE` & `TITANOX_ERR_LLSC_PROLOGUE`, `g_owned_hw_mask` preserving `__wvr`/`__wcr` & foreign BVRs, growable `g_steps` (128->4096) + thread-exit cleanup retaining `g_tls_key`, `<mach/mach.h>` `vm_read_overwrite`/`vm_region_64` (no `<mach/mach_vm.h>`), direct `OS_UNFAIR_LOCK_INIT`, `pthread_once` 128-bit `ticks_to_ms()`, prefixed hidden MIG symbols, and `TITANOX_TEST_HOST_MOCK` seam.
    - Created standalone single-TU host Mach-mock test suite `tests/TestTitanox.cpp` (1,054 assertions) and wired `SxIL2CPP_v2_TitanoxTests` into CTest.
  - **Track B — `SxIL2CPP_v2` Hooking, Portability, Build & Tests (12 files):**
    - `include/SxIL2CPP/Hooking/Hook.hpp`, `src/Hooking/Hook.cpp`: Added `Sx::Hook::OriginalCallGuard`, `Sx::Hook::CallOriginal<Fn>(target, origFn, args...)`, `HookTelemetry` / `Telemetry::lastForeignPc`, token-based arm/disarm, PAC-stripped duplicate detection (even while disabled), `titanox_last_error()` -> `Status` mapping, all-platform 2-phase quiescence teardown, `PendingLog` unlocked logging, `titanox_shutdown()` in `Hook::Shutdown()`, `MaxHooks() == 0` when `titanox_hw_slots() <= 0`, and Clang `-Werror` / `SX_ENABLE_HOOKS == 0` warning fixes.
    - `include/SxIL2CPP/Hooking/HookHub.hpp`, `src/Hooking/HookHub.cpp`: Added distinct `HubBacking::VTable` and `HubBacking::ICall`, always-first `Hook::Init()` before `HookHub::Shutdown` registration, populated `HookContext::Target()` across `VTable`/`ICall`/`Native`, `OriginalCallGuard` + PAC + non-default-constructible `Ret` safety in `HookContext::Original` & `Dispatch`, `earlyOriginalSlotOut`, and target-level `onTargetTeardown`.
    - `include/SxIL2CPP/Hooking/SmartRouter.hpp`, `src/Hooking/SmartRouter.cpp`: Added `ICallHook::CallOriginal<Fn>`, `LastStatus()`, `NeedsTitanoxArm()`, canonical `icallName -> originalTarget` registry (fixing double-attach UAF), default 0-slot `il2cpp_add_internal_call` preference under `HookTier::Auto`, race-free in-place `SmartHookHandle::Install*` (`InstallMethod`, `InstallMethodDirect`, `InstallICall`, `Install`), RAII `~BudgetToken()` + target-level teardown preventing shared-slot budget double-counting, and `h.Target()` + `OriginalCallGuard` + PAC in `CallMethodOriginal`.
    - `src/Hooking/VTableHook.cpp`, `src/Memory/Patch.cpp`, `src/Diagnostics/Tracer.cpp`: Guarded `std::atomic_ref` on `__cpp_lib_atomic_ref >= 201806L` with Clang/GCC `__atomic_*` fallbacks (Apple Clang 14–18 compatible); moved `Restore()` before probing in 4-arg `VTableHook::Install` + added override/interface/null-`methodPointer` matching; checked `curProt`/`maxProt` execute & write in `Patch.cpp` on Non-JB iOS.
    - `CMakeLists.txt`, `build/SxIL2CPP_v2.theos.mk`, `tests/TestRunner.cpp`: Made `third_party/titanox/include` `PUBLIC` on `SxIL2CPP_Hooks` + added `SXIL2CPP_CCFLAGS` include + added `SX_DOBBY_LIB` error check in Theos; wired `SxIL2CPP_v2_TitanoxTests`; added comprehensive unit tests in `TestRunner.cpp`.
  - **Docs, AI Vault & `.ai/` Sync (18 files):**
    - Human docs (`docs/`): Updated `docs/features/hooking/{Titanox,Hook,SmartRouter,HookHub,Patch}.md`, `docs/Hooking.md`, `docs/setup/iOS.md`, and `docs/APIReference.md` (fixing all 4 doc issues from the audit and documenting every new API while staying 100% decoupled from `obsidian_vault/`).
    - AI vault (`obsidian_vault/`): Updated `Titanox Non-JB iOS.md`, `Hook & ScopedHook.md`, `HookHub.md`, `SmartRouter & ICallHook.md`, `VTableHook.md`, `Memory Patch.md`, `_Hooking & Memory MOC.md`, and `Non-JB iOS 6-Hook Budget Strategy.md`.
    - `.ai/`: Updated `.ai/GOTCHAS.md` and `.ai/WORKLOG.md`.
- **How:** Kept `third_party/titanox` self-contained and testable on Windows/host via a zero-overhead `TITANOX_TEST_HOST_MOCK` seam while eliminating all `iPhoneOS.sdk` and Apple Clang 14–18 portability traps, unified token-based single-step pass-through (`titanox_orig_arm_token` -> `OriginalCallGuard` -> `CallOriginal` / `ScopedHook::Original` / `HookContext::Original` / `ICallHook::CallOriginal`), and kept `README.md` line 1 (`# SxIL2CPP_v2 (vibecoded)`) intact.
- **Verification:**
  - **Track A (`TestTitanox`, MSVC v18 `/W4 /WX`):** x64 C++20 `PASSED=1054 FAILED=0`; x64 C++20 `TITANOX_TEST_PAC_MOCK` `PASSED=1054 FAILED=0`; Win32 x86 C++20 `PASSED=1052 FAILED=0`; pure C11 `/TC /std:c11 /W4 /WX` (`hook.c` + `mach_excServer.c` + C11 API/macro check) 0 warnings, 0 errors.
  - **Track B (CMake + CTest, MSVC v18 `/W4 /WX`):**
    - x64 Release (all 7 opt-in modules ON + `SX_HEADER_HYGIENE_TESTS=ON`): **5/5 CTests passed** (`default` 928, `unity2022_corefx` 928, `unity2019_mono` 922, `unity6_obfuscated` 936, `TitanoxTests` 1054; 0 failures).
    - Win32 Release (`SX_HEADER_HYGIENE_TESTS=ON`): **5/5 CTests passed** (`default` 954, `unity2022_corefx` 954, `unity2019_mono` 948, `unity6_obfuscated` 958, `TitanoxTests` 1052; 0 failures).
    - `SX_ENABLE_HOOKS=OFF` x64 Release (`/W4 /WX` + `SX_HEADER_HYGIENE_TESTS=ON`): all targets compiled cleanly with 0 warnings/errors.
  - **Docs & Hygiene Verification:** Automated checks confirmed `0` `obsidian` hits in `docs/` and `README.md`, `0` broken relative markdown links across all modified doc and vault files, `0` hardcoded local paths or secrets, and `README.md` line 1 intact.
- **Open issues:** Real hardware compilation and live execution on an Apple Silicon iOS device (`arm64` & `arm64e`, Theos Clang 14–18 + `iPhoneOS16.5.sdk` and Xcode/Apple Clang) for `TITANOX_ENGINE_HW`, `TITANOX_ENGINE_PAGE`, `task_swap_exception_ports` chaining, and `Sx::Watch` watchpoint coexistence remain a device-level follow-up.
