# Hooking & Atomic Memory Patching Reference (`Sx::Hook` & `Sx::Memory`)

Complete reference for all **5 hooking headers** under `include/SxIL2CPP/Hooking/*.hpp` (`Hook.hpp`, `VTableHook.hpp`, `Quiescence.hpp`, `HookHub.hpp`, `SmartRouter.hpp`), **atomic memory patching** (`include/SxIL2CPP/Memory/Patch.hpp`), and all **4 platform hooking backends** — including the audited & optimized **Non-Jailbroken iOS Titanox** engine (`third_party/titanox/`).

> **See also:** [APIReference.md](APIReference.md) · [GettingStarted.md](GettingStarted.md) · [Platforms.md](Platforms.md) · [UnityHelpers.md](UnityHelpers.md) · [BinaryAnalysis.md](BinaryAnalysis.md) · [DevBridgeAndTooling.md](DevBridgeAndTooling.md) · [Obsidian Vault — Hooking & Memory MOC](../obsidian_vault/06%20-%20Hooking%20&%20Memory/_Hooking%20&%20Memory%20MOC.md)

---

## Table of Contents

1. [Umbrella, Build Toggles & Platform Backend Matrix](#1-umbrella-build-toggles--platform-backend-matrix)
2. [Hooking & Memory Cross-Reference Matrix](#2-hooking--memory-cross-reference-matrix)
3. [Zero-Slot-First `SmartRouter` & `ICallHook` (`Hooking/SmartRouter.hpp`)](#3-zero-slot-first-smartrouter--icallhook-hookingsmartrouterhpp)
4. [RCU Priority Hook Chains & Slot Sharing (`Hooking/HookHub.hpp`)](#4-rcu-priority-hook-chains--slot-sharing-hookinghookhubhpp)
5. [Native-Patch-Free `VTableHook` (`Hooking/VTableHook.hpp`)](#5-native-patch-free-vtablehook-hookingvtablehookhpp)
6. [Lock-Free Unhooking & Unload Draining (`Hooking/Quiescence.hpp`)](#6-lock-free-unhooking--unload-draining-hookingquiescencehpp)
7. [Low-Level Registry & `ScopedHook<Ret(Args...)>` (`Hooking/Hook.hpp`)](#7-low-level-registry--scopedhookretargs-hookinghookhpp)
8. [Atomic Cross-Architecture `Patch` (`Memory/Patch.hpp`)](#8-atomic-cross-architecture-patch-memorypatchhpp)
9. [Non-Jailbroken iOS Titanox Engine (`third_party/titanox/`)](#9-non-jailbroken-ios-titanox-engine-third_partytitanox)
10. [Real-World C++20 Examples](#10-real-world-c20-examples)

---

## 1. Umbrella, Build Toggles & Platform Backend Matrix

Include `./SxIL2CPP_v2/hooks.h` (which includes `core.h` + all 5 `Hooking/*.hpp` headers) or `./SxIL2CPP_v2/include.h`.

- **`SX_ENABLE_HOOKS` (`config.h`, default `1`):** Enables native hooking backends (`SxIL2CPP::Hooks`). When set to `0`, `ActiveBackend()` returns `Backend::None`, `MaxHooks()` returns `0`, and native installs return `Status::Unsupported` — while **`VTableHook`** and **`Memory::Patch`** remain **always compiled inside `SxIL2CPP::Core`** (powering `Unity::Lifecycle` with zero native `.text` patches).
- **`SX_IOS_JAILBROKEN` (`config.h`, default `0`):** `0` selects **Titanox** (sideloaded/jailed iOS, 6 HW breakpoint slots); `1` selects **Dobby** (or **ElleKit / Cydia Substrate** when `SX_IOS_USE_SUBSTRATE == 1`).

### 4-Platform Hooking Backends

| Platform & Arch | Configuration | `ActiveBackend()` | `MaxHooks()` | Mechanism & Key Notes |
| --- | --- | --- | --- | --- |
| **Windows** (`x64` / `x86`) | Default | `Backend::MinHook` | `SIZE_MAX` | Vendored static MinHook (`third_party/minhook/`). Safe 3-phase teardown: disable → unlock & drain quiescence → `MH_RemoveHook`. |
| **Linux** (`x64` / `arm64`) | Default | `Backend::Dobby` | `SIZE_MAX` | Static/prebuilt Dobby (`third_party/dobby/`). Atomically clears shared `OriginalSlot` on `Disable()` to prevent stale-trampoline UAF. |
| **Android** (Root, Non-Root & BlueStacks `arm64`/`arm32`/`x64`/`x86`) | Default | `Backend::Dobby` | `SIZE_MAX` | 100% in-process inline hooking — zero root required on stock phones (Gadget/LSPatch/repackaged APK) and BlueStacks `x86_64`/ARM translation layers. |
| **iOS Jailbroken** (`arm64` / `arm64e`) | `SX_IOS_JAILBROKEN == 1` | `Backend::Dobby` or `Backend::Substrate` | `SIZE_MAX` | Uses Dobby by default; `SX_IOS_USE_SUBSTRATE == 1` resolves `MSHookFunction` via `dlsym` (`Disable()` returns `Status::Unsupported` on Substrate). |
| **iOS Non-Jailbroken** (`arm64` / `arm64e`) | `SX_IOS_JAILBROKEN == 0` | `Backend::Titanox` | **6** HW slots (`titanox::MaxHooks()`) | Audited & optimized Mach exception engine (`third_party/titanox/`): **ARM64 HW breakpoints** (`EngineHint::Hardware`, strict 6-slot CPU limit) + **NX page faults** (`EngineHint::Page`, **0 HW slots**, up to 256 combined hooks). Zero JIT, zero entitlements, zero `.text` writes. |
| **Hooks Disabled** | `SX_ENABLE_HOOKS == 0` | `Backend::None` | `0` | Native hooks return `Status::Unsupported`; `VTableHook` and `Memory::Patch` remain active in `SxIL2CPP::Core`. |

---

## 2. Hooking & Memory Cross-Reference Matrix

| Component | Header | Primary Collaborators | Role in Stack | Vault Deep-Dive |
| --- | --- | --- | --- | --- |
| `SmartRouter`, `SmartHookHandle`, `ICallHook`, `CallMethodOriginal<Ret>` | `Hooking/SmartRouter.hpp` | `HookHub`, `VTableHook`, `Hook`, `Sx::Method`, `Sx::Layout()` | Recommended entry point: automatic zero-slot-first tier routing (`ICall` → `VTable` → `PageFault` → `Hardware`/`Inline`) + Unity ABI & Titanox bridging | [SmartRouter & ICallHook](../obsidian_vault/06%20-%20Hooking%20&%20Memory/SmartRouter%20&%20ICallHook.md) |
| `HookHub`, `HookContext<Sig>`, `ChainHandle` | `Hooking/HookHub.hpp` | `Hook`, `Quiescence`, `SmartRouter` | Zero-JIT 32-stub-per-signature RCU priority chains; subscribers #2..#N spend **0 extra slots** | [HookHub](../obsidian_vault/06%20-%20Hooking%20&%20Memory/HookHub.md) |
| `VTableHook` | `Hooking/VTableHook.hpp` | `SafeMem`, `Sx::Exports`, `Unity::Lifecycle`, `SmartRouter` | Zero-`.text`-patch `MethodInfo` + `Il2CppClass::vtable` + subclass propagation; always in `Core` | [VTableHook](../obsidian_vault/06%20-%20Hooking%20&%20Memory/VTableHook.md) |
| `QuiescenceSlot`, `QuiescenceGuard`, `WaitForQuiescence` | `Hooking/Quiescence.hpp` | `Hook`, `HookHub`, `ScopedHook` | 16×64 B cache-line-striped lock-free active-detour tracking for crash-free unhooking & DLL unload | [Quiescence](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Quiescence.md) |
| `Hook` registry & `ScopedHook<Ret(Args...)>` | `Hooking/Hook.hpp` | `Quiescence`, `CacheRegistry`, MinHook / Dobby / Titanox / Substrate | Single-owner native hook registry, shared atomic `OriginalSlot`, telemetry | [Hook & ScopedHook](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md) |
| `Sx::Memory::Patch` | `Memory/Patch.hpp` | `SafeMem`, `Platform`, `Binary/Pattern.hpp` | Move-only RAII atomic `<= 8 B` byte/code patcher across x64/x86/ARM64/ARM32 with exact perm restore; always in `Core` | [Memory Patch](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Memory%20Patch.md) |
| Titanox C / C++ Engine (`titanox::*`, `titanox_*`) | `third_party/titanox/include/titanox_hook.h` | `Hook`, `SmartRouter`, `HookHub`, `CrashGuard`, `DevBridge` | Non-JB iOS ARM64 HW breakpoint + NX page-fault engine with 2-phase single-step original calls | [Titanox Non-JB iOS](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md) · [6-Hook Budget Strategy](../obsidian_vault/01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md) |

---

## 3. Zero-Slot-First `SmartRouter` & `ICallHook` (`Hooking/SmartRouter.hpp`)

`Sx::Hook::SmartRouter` is the recommended API for hooking managed IL2CPP methods, internal calls, and raw native addresses. Under `HookTier::Auto`, it runs a **zero-slot-first waterfall**:

1. **Already hooked in `HookHub`?** Multiplexes onto the existing target with **0 additional slots** (priority-ordered RCU chain).
2. **`HookTier::ICall` (0 HW slots, 0 `.text` patches):** Chosen automatically when `Method::ImplFlags() & kMethodImplInternalCall` (`0x1000u`). Swaps `MethodInfo::methodPointer` (or `il2cpp_add_internal_call` for `InstallICall` when `ZeroSlotOnly`/`ICall` is requested).
3. **`HookTier::VTable` (0 HW slots, 0 `.text` patches):** Chosen automatically when the method is virtual or an interface method. Patches `MethodInfo` + `Il2CppClass` vtable + derived subclasses (`propagateSubclasses = true`).
   - **Safety Guarantee:** `SmartRouter` **never** silently routes a non-virtual AOT method to `VTableHook` because direct AOT C#-to-C# calls bypass `MethodInfo::methodPointer`. Force explicit `HookTier::VTable` only for runtime-invoked methods (e.g., Unity messages like `Update`, `Awake`, `Start`).
4. **`HookTier::PageFault` (0 HW slots on Non-JB iOS):** Chosen automatically on Non-JB iOS when `HookFreq::Cold` or `HookFreq::OneShot` is specified (uses Titanox `EngineHint::Page`).
5. **`HookTier::Hardware` / `HookTier::Inline`:** Falls back to Titanox HW breakpoint (Non-JB iOS `Hot`/`Normal`) or MinHook/Dobby/Substrate inline hook (all other platforms), multiplexed via `HookHub` with automatic `OneShot` teardown across all tiers.

### Constants, Enums & Structs

| Symbol | Definition / Fields |
| --- | --- |
| `kMethodImplInternalCall` | `inline constexpr uint32_t = 0x1000u` (ECMA-335 `MethodImplAttributes.InternalCall`). |
| `enum class HookTier : uint8_t` | `Auto = 0`, `ZeroSlotOnly = 1`, `ICall = 2`, `VTable = 3`, `PageFault = 4`, `Hardware = 5`, `Inline = 6`. Helper: `const char* HookTierName(HookTier tier) noexcept`. |
| `enum class HookFreq : uint8_t` | `Hot = 0`, `Normal = 1`, `Cold = 2`, `OneShot = 3`. |
| `struct SmartHookOptions` | `HookTier tier = HookTier::Auto`, `HookFreq freq = HookFreq::Normal`, `bool propagateSubclasses = true`, `int32_t priority = 0`. |
| `struct TierBudget` | `activeICall`, `activeVTable`, `activePageFault`, `activeHardware`, `activeInline`, `totalSmartHooks`, `zeroSlotHooks`, `hubTargets`, `hubSubscribers`, `slotsSavedByHub`, `activeHwSlots`, `maxHwSlots`, `remainingHwSlots` (all `size_t`). |

### `Sx::Hook::ICallHook`

Move-only RAII zero-slot internal-call hooker (`copy` deleted; destructor calls `Restore()`).

| Method | Description |
| --- | --- |
| `bool Install(const MethodInfo* method, void* detour) noexcept` | Zero-slot, zero-`.text`-patch hook swapping `MethodInfo::methodPointer`. |
| `bool Install(std::string_view icallName, void* detour, EngineHint fallbackEngine = EngineHint::Auto, bool zeroSlotOnly = false)` | Resolves `icallName` via `il2cpp_resolve_icall`. When `zeroSlotOnly == true`, uses `il2cpp_add_internal_call` (or Titanox `Page` on Non-JB iOS) and fails rather than spending a HW/inline slot; otherwise falls back to native hooking. |
| `void Restore() noexcept` | Restores original `MethodInfo` / ICall table / native hook cleanly. |
| `IsInstalled()`, `ActiveTier()`, `Target()`, `OriginalPtr()`, `Original<FnPtr>()`, `explicit operator bool()` | State and original-function accessors. |

### `Sx::Hook::SmartHookHandle` & `CallMethodOriginal<Ret>`

Move-only RAII handle returned by all `SmartRouter` install methods (`~SmartHookHandle()` calls `Reset()`).

| Method / Free Function | Description |
| --- | --- |
| `void Reset() noexcept` | Detaches subscription, releases budget token, and unhooks target when last subscriber leaves. |
| `IsActive()`, `explicit operator bool()`, `GetStatus()`, `ActiveTier()`, `RequestedTier()`, `Target()`, `OriginalRaw()`, `MethodInfoPtr()`, `IsStaticMethod()`, `ParamCount()`, `NeedsTitanoxArm()` | Full hook metadata & tier diagnostics. |
| `template <typename Ret, typename... Args> Ret CallOriginal(Args&&... args) const`<br>`template <typename Ret, typename... Args> Ret CallMethodOriginal(const SmartHookHandle& h, Args&&... args)` | **ABI-aware original invoker:** automatically (1) appends trailing `const MethodInfo*` when omitted, (2) injects Unity `<2021.2` static dummy `this` when `Sx::Layout().staticMethodHasDummyThis` is true, (3) unwraps/wraps `Sx::ManagedHandle` args & return types, and (4) invokes Titanox `ArmOriginalCall` strictly **after** all arguments are evaluated. |

### `Sx::Hook::SmartRouter` Static Methods

| Method Group | Signatures |
| --- | --- |
| Tier Prediction | `static HookTier ResolveTier(const Sx::Method& method, const SmartHookOptions& opts = {}) noexcept`<br>`static HookTier ResolveTier(const MethodInfo* method, const SmartHookOptions& opts = {}) noexcept` |
| Raw Detour Method Hooking | `static SmartHookHandle HookMethod(const Sx::Method& method, void* detour, const SmartHookOptions& opts = {})`<br>`static SmartHookHandle HookMethod(const MethodInfo* method, void* detour, const SmartHookOptions& opts = {})`<br>`static SmartHookHandle HookMethod(Il2CppClass* klass, const MethodInfo* method, void* detour, const SmartHookOptions& opts = {})` |
| Typed `HookHub`-Integrated Method Hooking | `template <typename Signature> static SmartHookHandle HookMethod(const Sx::Method& method, CallbackFn cb, void* userData = nullptr, const SmartHookOptions& opts = {})`<br>*(plus `const MethodInfo*` and `(Il2CppClass*, const MethodInfo*)` overloads)* |
| Typed Direct Detour (`Ret(*)(Args...)` via `HookHub`) | `template <typename Signature> static SmartHookHandle HookMethodDirect(const Sx::Method& method, FnPtr detour, const SmartHookOptions& opts = {})`<br>*(plus `const MethodInfo*` overload)* — shares `HookHub` slots, supports `OneShot` & automatic `Quiescence`. |
| ICall Hooking by Name | `static SmartHookHandle InstallICall(std::string_view icallName, void* detour, const SmartHookOptions& opts = {})`<br>`template <typename Signature> static SmartHookHandle InstallICall(std::string_view icallName, CallbackFn cb, void* userData = nullptr, const SmartHookOptions& opts = {})` |
| Raw Target Address Hooking | `static SmartHookHandle Install(void* target, void* detour, const SmartHookOptions& opts = {})`<br>`template <typename Signature> static SmartHookHandle Install(void* target, CallbackFn cb, void* userData = nullptr, const SmartHookOptions& opts = {})` |
| Budget & Telemetry | `static TierBudget GetBudget() noexcept`<br>`static std::string BudgetSummary()` |

---

## 4. RCU Priority Hook Chains & Slot Sharing (`Hooking/HookHub.hpp`)

`Sx::Hook::HookHub` multiplexes multiple independent subscribers onto the same target address with deterministic priority ordering (`int32_t`, **lower runs first**, FIFO tie-break) while spending **only 1 backend/Titanox slot total**:

- **Zero Runtime JIT:** Uses a compile-time pool of `inline constexpr size_t kHookHubSlotsPerSignature = 32u` static stubs in `__TEXT` per unique `Ret(Args...)` signature — 100% Apple W^X and `arm64e` PAC safe.
- **Lock-Free RCU Hot Path:** Acquires `QuiescenceGuard` and atomically loads an immutable `const ChainSnapshot*` — zero mutexes per call.
- **Zero-RTTI Signature Guard:** Per-signature static tag prevents attaching mismatched C++ signatures to the same target.
- **Re-Entrant Self-Detach & `AttachOneShot`:** Safe to call `handle.Reset()` inside your own callback; tearing down the last subscriber automatically unhooks the target after quiescence drains.

> **See also:** [HookHub Vault Note](../obsidian_vault/06%20-%20Hooking%20&%20Memory/HookHub.md)

### `CallbackTraits<Ret(Args...)>` & `HookContext<Ret(Args...)>`

`CallbackTraits<Ret(Args...)>` defines `Context = HookContext<Ret(Args...)>`, `CallbackFn = void (*)(Context&, Args...)`, and `FnPtr = Ret (*)(Args...)`.

| `HookContext<Ret(Args...)>` Method | Description |
| --- | --- |
| `void SkipOriginal() noexcept` | Suppresses automatic original invocation after the subscriber chain completes. |
| `void SkipOriginal(U&& value)` *(non-void `Ret`)* | Sets return value and skips automatic original invocation. |
| `void SetReturnValue(U&& value)` *(non-void `Ret`)* | Overrides the return value without implicitly calling `SkipOriginal()`. |
| `HasReturnValue()`, `ReturnValue()` *(const & mutable, non-void `Ret`)* | Inspects or modifies the staged return value. |
| `bool IsSkipped() const noexcept` | Whether any subscriber called `SkipOriginal`. |
| `void StopPropagation() noexcept` / `bool IsStopped() const noexcept` | Prevents lower-priority subscribers from running. |
| `void* Target() const noexcept` | Original target function pointer. |
| `void* UserData() const noexcept` / `template <typename T> T UserDataAs() const noexcept` | Per-subscriber opaque context pointer passed to `Attach` / `AttachOneShot`. |
| `void* OriginalRaw() const noexcept` | Raw trampoline/target pointer (never call directly on Non-JB iOS — use `Original()`). |
| `Ret Original(Args... args) const` | Invokes original function safely (automatically arms Titanox single-step after evaluating all arguments). |

### `ChainHandle` & `HookHub` Static API

| Type | Member / Method | Description |
| --- | --- | --- |
| `ChainHandle` | Move-only RAII (`~ChainHandle()` calls `Reset()`), `Reset()`, `IsActive()`, `explicit operator bool()`, `GetStatus()`, `Target()`, `Priority()`, `SharedExistingSlot()`, `OriginalRaw()`, `OriginalSlotRef()` | Owns one subscriber slot; `SharedExistingSlot()` is `true` when 0 new backend slots were consumed. |
| `HookHub` | `template <typename Sig> static ChainHandle Attach(void* target, int32_t priority, CallbackFn<Sig> cb, void* userData = nullptr, InstallOptions opts = {})` | Attaches a persistent subscriber to `target`. |
| `HookHub` | `template <typename Sig> static ChainHandle AttachOneShot(void* target, int32_t priority, CallbackFn<Sig> cb, void* userData = nullptr, InstallOptions opts = {})` | Fires at most once (atomic `exchange(true)` guard) and auto-detaches cleanly after the call exits its `QuiescenceGuard`. |
| `HookHub` | `ActiveTargetCount()`, `ActiveSubscriberCount()`, `SlotsSaved()`, `IsTargetHooked(void*)`, `SubscriberCount(void*)` | Live multiplexing telemetry. |
| `HookHub` | `static void Shutdown() noexcept` | Detaches and unhooks all `HookHub`-managed targets (auto-hooked into `Sx::Shutdown()`). |

---

## 5. Native-Patch-Free `VTableHook` (`Hooking/VTableHook.hpp`)

`Sx::Hook::VTableHook` is a move-only RAII hooker (always compiled in `SxIL2CPP::Core`, even when `SX_ENABLE_HOOKS == 0`) that swaps writable function pointers inside `MethodInfo` (`methodPointer` plus Unity 2021.2+ `virtualMethodPointer`) and matching `Il2CppClass` vtable slots (`VirtualInvokeData::methodPtr`) with **zero executable `.text` modifications**:

- Probes vtable layout safely via kernel non-signaling `Platform::SafeMem::ReadNoFault`.
- **Automatic subclass propagation (`propagateSubclasses = true`):** Walks `il2cpp_class_for_each` to patch inherited vtable slots across all initialized subclasses, atomically restoring every patched slot on `Restore()` or destruction.
- Full `arm64e` PAC normalization (`SX_STRIP_PAC` / `SX_SIGN_PAC_FN`).

> **See also:** [VTableHook Vault Note](../obsidian_vault/06%20-%20Hooking%20&%20Memory/VTableHook.md)

| `VTableHook` Method | Description |
| --- | --- |
| `constexpr VTableHook() noexcept = default` / `~VTableHook() noexcept` / move-only | Empty construction, move transfer, and automatic `Restore()` on destruction. |
| `bool Install(const MethodInfo* method, void* detour) noexcept` | Swaps `MethodInfo::methodPointer` (and Unity 2021.2+ `virtualMethodPointer`). |
| `bool Install(Il2CppClass* klass, const MethodInfo* method, void* detour, bool propagateSubclasses = true) noexcept` | Swaps `MethodInfo` pointers AND patches matching `Il2CppClass` vtable slot(s), propagating to initialized derived subclasses when `propagateSubclasses == true`. |
| `bool Install(Il2CppObject* instance, const MethodInfo* virtualMethod, void* detour, bool propagateSubclasses = true) noexcept` | Resolves concrete virtual `MethodInfo` on `instance` via `il2cpp_object_get_virtual_method` and installs. |
| `void Restore() noexcept` | Atomically restores all patched `MethodInfo` and vtable pointer slots. |
| `IsInstalled()` / `explicit operator bool()` | Returns `true` while installed. |
| `HasVTablePatch()` / `PatchedVTableSlotCount()` | Inspects whether any class/subclass vtable slots were patched and how many. |
| `OriginalPtr()` / `OriginalVirtualPtr()` / `template <typename FnPtr> FnPtr Original() const noexcept` | Retrieves original direct or virtual function pointer. |

---

## 6. Lock-Free Unhooking & Unload Draining (`Hooking/Quiescence.hpp`)

Unhooking a function or unloading a DLL/dylib while another thread is inside a detour causes crashes and trampoline UAFs. `Quiescence.hpp` implements a lock-free, epoch-free striped in-flight counter with **zero mutexes and zero false sharing**:

- **Constants:** `kQuiescenceStripes = 16u`, `kQuiescenceCacheLine = 64u`, `kDefaultQuiescenceTimeoutMs = 2000u`.
- Each OS thread is assigned once (via constant-initialized `thread_local` state — zero dynamic TLS init guard or destructor) to one of **16 `alignas(64)` cache-line-aligned stripes**.
- Tracks per-thread nesting depth (`SelfActiveCount()`, up to 16 distinct simultaneously entered slots per thread) so **self-unhooking from inside a detour never deadlocks**.

> **See also:** [Quiescence Vault Note](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Quiescence.md)

| Symbol | Signature / Description |
| --- | --- |
| `QuiescenceSlot` | Non-copyable, non-movable tracker with `SX_FORCEINLINE size_t Enter() noexcept`, `SX_FORCEINLINE void Leave(size_t stripe) noexcept`, `int64_t ActiveCount() const noexcept`, `int64_t SelfActiveCount() const noexcept`, `bool IsQuiescentForCaller() const noexcept` (`ActiveCount() <= SelfActiveCount()`), `bool IsIdle() const noexcept`. |
| `QuiescenceGuard` | Non-copyable, non-movable RAII guard (`explicit QuiescenceGuard(QuiescenceSlot&)` / `explicit QuiescenceGuard(QuiescenceSlot*)`); enters on construction and leaves on destruction. Supported via C++20 guaranteed copy elision (`auto q = g_hook.EnterQuiescence();`). |
| `WaitForQuiescence` | `[[nodiscard]] bool WaitForQuiescence(QuiescenceSlot& slot, uint32_t timeoutMs = kDefaultQuiescenceTimeoutMs) noexcept;` — waits until `slot.IsQuiescentForCaller()` or deadline expires. |
| `WaitForQuiescenceBatch` | `[[nodiscard]] bool WaitForQuiescenceBatch(QuiescenceSlot* const* slots, size_t count, uint32_t timeoutMs = kDefaultQuiescenceTimeoutMs) noexcept;` — drains an entire array of slots within one shared timeout budget. |

---

## 7. Low-Level Registry & `ScopedHook<Ret(Args...)>` (`Hooking/Hook.hpp`)

For direct single-owner native hooks (e.g., DX11 `Present`, `eglSwapBuffers`, or native engine exports) without `HookHub` multiplexing.

> **See also:** [Hook & ScopedHook Vault Note](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Hook%20&%20ScopedHook.md)

### Enums & Structs

| Type | Values / Fields |
| --- | --- |
| `enum class Backend : uint8_t` | `None = 0`, `MinHook = 1`, `Dobby = 2`, `Titanox = 3`, `Substrate = 4`. |
| `enum class Status : uint8_t` | `Ok = 0`, `AlreadyHooked = 1`, `NotFound = 2`, `LimitReached = 3`, `BackendFailed = 4`, `InvalidArgument = 5`, `Unsupported = 6`. |
| `enum class EngineHint : uint8_t` | `Auto = 0` (platform default; Titanox HW on Non-JB iOS), `Hardware = 1` (ARM64 HW breakpoint, 6-slot cap), `Page = 2` (Non-JB iOS NX page fault, 0 HW slots). |
| `struct InstallOptions` | `EngineHint engine = EngineHint::Auto`. |
| `struct HookInfo` | `std::string name`, `void* target`, `void* detour`, `void* original`, `bool enabled`. |
| `struct Telemetry` | `size_t activeHooks`, `size_t activeHwHooks`, `size_t maxHwHooks`, `uint64_t exceptionsHandled`, `uint64_t strayBreakpoints`, `uint64_t foreignBreakpoints`, `uint64_t handlerBusyMs`. |

### Imperative Registry Functions (`namespace Sx::Hook`)

| Function | Description |
| --- | --- |
| `ActiveBackend()`, `MaxHooks()`, `ActiveHookCount()`, `GetTelemetry()` | Lock-free / snapshot backend & exception telemetry queries. |
| `Status Init()` / `void Shutdown()` | Initializes backend (auto-called on first `Install()`, registers `Shutdown` with `CacheRegistry`) and drains quiescence + tears down all hooks on shutdown. |
| `Status Install(name, target, detour, void** originalOut = nullptr, EngineHint engine = EngineHint::Auto)`<br>`Status Install(name, target, detour, EngineHint engine)`<br>`Status Install(name, target, detour, const InstallOptions& options, void** originalOut = nullptr)` | Installs and enables a named hook. Rejects duplicate names or duplicate target addresses with `Status::AlreadyHooked`; returns `Status::LimitReached` if Non-JB iOS HW slots are exhausted. |
| `Enable(name)` / `Disable(name)` / `Remove(name)` / `RemoveAll()` | Toggles or drains-and-removes hooks (`Disable` returns `Status::Unsupported` on `Backend::Substrate`). |
| `IsHooked(name)` / `Original(name)` / `GetInfo(name)` / `ListHooks()` | Registry introspection. |
| `GlobalQuiescenceSlot()` / `GetQuiescenceSlot(name)` / `SetQuiescenceTimeoutMs(uint32_t)` / `GetQuiescenceTimeoutMs()` | Quiescence integration & timeout configuration (default `2000` ms). |

### `Sx::Hook::ScopedHook<Ret(Args...)>`

Move-only RAII wrapper binding to a shared atomic `OriginalSlot` (eliminating stale-trampoline UAFs across `Disable()` → `Enable()` and install activation races) plus a dedicated `QuiescenceSlot`.

| Method | Description |
| --- | --- |
| `ScopedHook()`<br>`ScopedHook(name, target, FnPtr detour, EngineHint = Auto)`<br>`ScopedHook(name, target, void* detour, EngineHint = Auto)` | Default inactive or immediate install constructors (`~ScopedHook()` calls `Reset()`). |
| `Status InstallHook(name, target, void* detour, EngineHint = Auto)` / `void Reset()` | Installs (resetting any prior hook) or removes & drains quiescence. |
| `Ret Original(Args... args) const` | Atomically loads trampoline (with `ResolveOriginalSlow` fallback during Dobby/Substrate install windows), calls `Detail::ArmOriginalCall(target_)` on Non-JB iOS **after** argument evaluation, and calls original. **Never** call `OriginalFn()(args...)` directly on Non-JB iOS! |
| `IsActive()`, `explicit operator bool()`, `GetStatus()`, `Name()`, `Target()`, `OriginalPtr()`, `OriginalFn()` | Hook state and pointer inspection. |
| `QuiescenceGuard EnterQuiescence() const noexcept` / `QuiescenceSlot* GetQuiescenceSlot() const noexcept` | Place `auto q = g_hook.EnterQuiescence();` as the first line of every manual `ScopedHook` detour. |

---

## 8. Atomic Cross-Architecture `Patch` (`Memory/Patch.hpp`)

`Sx::Memory::Patch` lives in `SxIL2CPP::Core` (`core.h` / `include.h`) — **always available even when `SX_ENABLE_HOOKS == 0`**. It is a move-only RAII object that captures exact original bytes via `SafeMem::ReadNoFault`, applies tear-free atomic `<= 8 B` `std::atomic_ref` exchanges (including sub-word RMW CAS when a patch lies inside a single aligned 1/2/4/8-byte word), flushes the CPU I-cache, **restores exact original OS memory protections** (never leaving pages `RWX`), and automatically restores original bytes on `Disable()` or destruction.

> **See also:** [BinaryAnalysis.md](BinaryAnalysis.md) · [Memory Patch Vault Note](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Memory%20Patch.md)

### Platform Protection Semantics

| Platform | Protection Mechanism |
| --- | --- |
| **Windows** | `VirtualQuery` across multi-region spans + per-region `VirtualProtect` + exact `oldProt` restore + `FlushInstructionCache`. |
| **Linux / Android** (Root & Non-Root / BlueStacks) | Parses exact original `rwx` perms per page from `/proc/self/maps` before `mprotect`, restores exact original perms afterward, and calls `__builtin___clear_cache`. |
| **iOS Jailbroken** (`SX_IOS_JAILBROKEN == 1`) | `vm_protect(..., VM_PROT_COPY)` with automatic fallback to atomic `mach_vm_remap` Copy-on-Write scratch-page replacement + `sys_icache_invalidate`. |
| **iOS Non-Jailbroken** (`SX_IOS_JAILBROKEN == 0`) | Detects `VM_PROT_EXECUTE` regions and cleanly returns **`PatchStatus::CodesignForbidden`** without crashing (data pages remain patchable). Use `SmartRouter` / `VTableHook` for executable code on Non-JB iOS. |

### `PatchStatus`, `PatchStatusName` & `Patch` API

`enum class PatchStatus : uint8_t`: `Ok = 0`, `InvalidArgument`, `ProtectFailed`, `CodesignForbidden`, `AlreadyActive`, `NotActive`. Helper: `constexpr const char* PatchStatusName(PatchStatus) noexcept`.

| Method / Factory | Behavior & Cross-Arch Machine Code |
| --- | --- |
| `Patch()` / `~Patch()` / move-only | Empty construction, move transfer, automatic `Disable()` on destruction. |
| `PatchStatus Enable() noexcept` / `PatchStatus Disable() noexcept` | Atomically applies/re-applies or restores exact original bytes. |
| `IsActive()`, `explicit operator bool()`, `Valid()`, `Address()`, `OriginalBytes()`, `PatchedBytes()`, `LastStatus()` | Patch state, PAC-stripped address, byte spans, and status inspection. |
| `static Patch Create(void* addr, std::span<const uint8_t> bytes, bool autoEnable = true)` | Arbitrary raw byte sequence. |
| `static Patch Nop(void* addr, size_t byteCount, bool autoEnable = true)` | `x64`/`x86`: `0x90` × `N`; `ARM64`: `0xD503201F` × `N/4`; `ARM32`: `0xE320F000` × `N/4` (ARM requires 4 B alignment & multiple). |
| `static Patch ReturnVoid(void* addr, bool autoEnable = true)` | `x64`/`x86`: `C3` (`ret`); `ARM64`: `D65F03C0` (`RET`); `ARM32`: `E12FFF1E` (`BX LR`). |
| `static Patch ReturnBool(void* addr, bool val, bool autoEnable = true)` | `x64`/`x86`: `B0 01 C3` / `30 C0 C3`; `ARM64`: `MOV W0, #1/#0; RET`; `ARM32`: `MOV R0, #1/#0; BX LR`. |
| `static Patch ReturnInt(void* addr, int32_t val, bool autoEnable = true)` | `x64`/`x86`: `B8 <imm32> C3`; `ARM64`: `MOVZ`/`MOVN` (+ `MOVK LSL #16`) + `RET` (up to 12 B); `ARM32`: `MOV`/`MOVW` (+ `MOVT`) + `BX LR` (up to 12 B). |

---

## 9. Non-Jailbroken iOS Titanox Engine (`third_party/titanox/`)

On stock (sideloaded/jailed) iOS (`SX_IOS_JAILBROKEN == 0`), Apple's kernel enforces W^X code signing (`CS_KILL` on executable writes). `SxIL2CPP_v2` vendors a deeply audited, self-contained **Titanox** ARM64 Mach exception hooking engine (`third_party/titanox/include/{hook.h, titanox_orig.h, titanox_hook.h}`) requiring **zero JIT, zero entitlements, zero `.text` writes, and zero Foundation/ObjC dependencies**.

> **See also:** [Platforms.md](Platforms.md) · [Titanox Non-JB iOS Vault Note](../obsidian_vault/06%20-%20Hooking%20&%20Memory/Titanox%20Non-JB%20iOS.md) · [Non-JB iOS 6-Hook Budget Strategy](../obsidian_vault/01%20-%20Concepts/Non-JB%20iOS%206-Hook%20Budget%20Strategy.md)

### Dual Engines & Hardware Slot Budget

| Engine | Enum / `EngineHint` | Capacity | Characteristics |
| --- | --- | --- | --- |
| **Hardware Breakpoint** | `TITANOX_ENGINE_HW` / `EngineHint::Hardware` | **6** typical Apple Silicon comparators (`sysctlbyname("hw.optional.breakpoint")`, clamped `[1, 16]`) | Programs `DBGBVR_EL1`/`DBGBCR_EL1` across all threads + task template. Zero-syscall hot path. Reserve for hot non-virtual AOT functions. |
| **NX Page-Fault** | `TITANOX_ENGINE_PAGE` / `EngineHint::Page` | **0 HW slots** (up to `TITANOX_MAX_HOOKS = 256` combined) | Strips `VM_PROT_EXECUTE` on target 16 KB page via `vm_protect`; redirects hook PC and single-steps non-hook instructions on that page. Ideal for **cold** or **one-shot** functions (`HookFreq::Cold` / `OneShot`). |

### Two-Phase Single-Step Original-Call Protocol

Because Titanox never patches instructions, calling the original needs no executable trampoline:
1. **Phase 1 (Arm):** `HookContext::Original`, `SmartHookHandle::CallOriginal`, `ScopedHook::Original`, or `titanox::OrigFn` evaluates all call arguments first, then calls `titanox_orig_arm(target)` — pushing `target` onto the current thread's **8-deep `arm_stack[8]`**.
2. **Phase 2 (Single-Step):** Jumping to `target` traps into the Mach handler, which matches the armed frame, temporarily disables `BCR[idx]` (or restores `VM_PROT_EXECUTE` on the page), and sets `MDSCR_EL1.SS = 1`. After the CPU executes **1 original instruction**, the single-step `EXC_BREAKPOINT` clears `MDSCR_EL1.SS`, re-arms `BCR[idx]` (or re-strips NX once the last stepper on that page finishes), and resumes cleanly at `PC + 4`. If the stepped instruction raises a real `EXC_BAD_ACCESS` (e.g., IL2CPP `NullReferenceException`), Phase 2 cleans up `MDSCR_EL1.SS`, re-arms, and returns `KERN_FAILURE` so IL2CPP's handler receives the real fault!

### Public C & C++ Titanox API (`hook.h`, `titanox_orig.h`, `titanox_hook.h`)

- **C API (`hook.h`, `titanox_orig.h`):** `titanox_engine_t` (`TITANOX_ENGINE_HW`, `TITANOX_ENGINE_PAGE`), `titanox_stats_t` (`exceptions_handled`, `stray_breakpoints`, `foreign_breakpoints`, `last_foreign_pc`, `handler_busy_ms`), `titanox_hook`, `titanox_hook_install`, `titanox_unhook`, legacy batch `hook`/`unhook`, `titanox_hw_slots`, `titanox_active_hooks`, `titanox_active_hw_hooks`, `titanox_orig_arm`, `titanox_orig_disarm`, `titanox_stats`, and macros `TITANOX_CALL_ORIG(RET, SIG, TARGET, ...)` / `TITANOX_CALL_ORIG_VOID(SIG, TARGET, ...)`.
- **C++ Wrapper (`titanox_hook.h`, `namespace titanox`):** `InstallHook`, `RemoveHook`, `MaxHooks`, `ActiveHookCount`, `ActiveHwHookCount`, `ArmOrig`, `DisarmOrig`, `Stats`, and `titanox::OrigFn<R(Args...)>` (evaluates arguments before arming).

### 12 Audited Bugfixes & 5 Performance Optimizations (`third_party/titanox/CHANGES.md`)

| Category | Summary of Improvements Over Upstream `libtitanox` |
| --- | --- |
| **12 Bugfixes** | **(1)** Fixed `+1` Mach `thread`/`task` port `urefs` leak on every `KERN_SUCCESS` exception reply (plus removed unused `task_get_exception_ports` leak). **(2)** Excluded `g_exc_tid` from `program_hw_all_threads_locked()` to eliminate exception-thread self-deadlock. **(3)** Preserved active Phase 2 `MDSCR_SS` + disabled `bcr[idx]` across concurrent `titanox_hook`/`unhook`. **(4)** Purged matching `arm_stack` frames & cleared `rearm_hw`/`rearm_page` when unhooking mid-step. **(5)** Added 8-deep per-thread `arm_stack[8]`, `titanox_orig_disarm()`, no-op arming for unhooked targets, and `titanox::OrigFn` to fix nested-argument clobbering. **(6)** Validated `EXC_BREAKPOINT` in Phase 2 and `is_exec_fault(code[0] == KERN_PROTECTION_FAILURE && strip_pac(code[1]) == pc)` in PAGE mode so real IL2CPP `NullReferenceException` / data faults are never swallowed. **(7)** Full `arm64e` PAC normalization (`strip_pac`) + 4-byte alignment checks on all entry points. **(8)** Added `page_has_other_stepper_locked()` refcount so concurrent threads stepping the same 16 KB NX page never strip execute out from under each other. **(9)** Validated `*flavor == ARM_THREAD_STATE64`, `old_stateCnt`, and clamped `g_hw_slots` to `[1, 16]`. **(10)** Checked all Mach/`pthread`/`vm_protect` return codes with clean port release & dead-port server exit. **(11)** Made `titanox_hw_slots()` pure read-only `sysctlbyname` without spawning the exception thread. **(12)** Added `now >= since` underflow guard on `handler_busy_ms`. |
| **5 Optimizations** | **(1)** **Zero-syscall hot path** when `g_step_count == 0 && exception == EXC_BREAKPOINT` (skips `thread_info()` completely). **(2)** Replaced `pthread_mutex_t` with priority-inheriting Darwin `os_unfair_lock`. **(3)** Compact swap-remove `g_steps[0..g_step_count-1]` instead of sparse 128-slot scan. **(4)** Dense `g_hw_fast[16]` lookup cache (1–2 cache lines for `<= 6` HW hooks). **(5)** Stripped all unused `<CoreFoundation>`, `<dlfcn.h>`, `<mach-o/dyld_images.h>`, `<sys/mman.h>`, and Objective-C dependencies. |

---

## 10. Real-World C++20 Examples

### Example 1: Complete Non-JB iOS Mod Under the 6-Hook Budget (`SmartRouter` + `HookHub` + `Unity::Lifecycle`)

Demonstrates hooking **10+ game features** on stock sideloaded iOS while spending only **1 of 6** ARM64 hardware breakpoint slots:

```cpp
#include "./SxIL2CPP_v2/include.h"

struct ModHooks {
    Sx::Unity::Lifecycle::LifecycleToken frameTok; // 0 HW slots (VTableHook on ExecuteTasks)
    Sx::Hook::SmartHookHandle            timeHook; // 0 HW slots (HookTier::ICall)
    Sx::Hook::SmartHookHandle            virtDmg;  // 0 HW slots (HookTier::VTable + subclasses)
    Sx::Hook::SmartHookHandle            loginOne; // 0 HW slots (HookTier::PageFault + OneShot)
    Sx::Hook::SmartHookHandle            aimSubA;  // 1 HW slot  (HookTier::Hardware on hot non-virtual AOT)
    Sx::Hook::SmartHookHandle            aimSubB;  // 0 extra HW slots! (HookHub RCU sharing on same target)

    void InstallAll(Sx::Method virtualOnDamage, Sx::Method coldOnLogin, Sx::Method hotCalcSpread) {
        using namespace Sx::Hook;

        // 1. Frame loop & scene events: 0 HW slots
        Sx::Unity::Lifecycle::Start();
        frameTok = Sx::Unity::Lifecycle::OnFrame([](float /*dt*/) { /* ESP snapshot */ });

        // 2. InternalCall: 0 HW slots (strict ZeroSlotOnly guard)
        timeHook = SmartRouter::InstallICall<float()>(
            "UnityEngine.Time::get_timeScale",
            [](HookContext<float()>& ctx) { ctx.SkipOriginal(ctx.Original() * 1.25f); },
            nullptr,
            SmartHookOptions{ .tier = HookTier::ZeroSlotOnly });

        // 3. Virtual method: Auto -> HookTier::VTable (+ subclass propagation, 0 HW slots)
        using DmgSig = void(Il2CppObject*, float, const MethodInfo*);
        virtDmg = SmartRouter::HookMethod<DmgSig>(
            virtualOnDamage,
            [](HookContext<DmgSig>& ctx, Il2CppObject* self, float dmg, const MethodInfo* mi) {
                ctx.SkipOriginal();
                ctx.Original(self, dmg * 0.25f, mi);
            },
            nullptr,
            SmartHookOptions{ .tier = HookTier::Auto, .propagateSubclasses = true });

        // 4. Cold one-shot non-virtual AOT method: Auto + OneShot -> Titanox PageFault (0 HW slots, auto-unhooks!)
        using VoidSig = void(Il2CppObject*, const MethodInfo*);
        loginOne = SmartRouter::HookMethod<VoidSig>(
            coldOnLogin,
            [](HookContext<VoidSig>& /*ctx*/, Il2CppObject*, const MethodInfo*) {
                SX_LOG_INFO("Mod", "Session initialized (OneShot auto-detaching now)");
            },
            nullptr,
            SmartHookOptions{ .tier = HookTier::Auto, .freq = HookFreq::OneShot });

        // 5. Two independent modules hooking the SAME hot non-virtual AOT method -> only 1 HW slot total!
        using SpreadSig = float(Il2CppObject*, float, const MethodInfo*);
        aimSubA = SmartRouter::HookMethod<SpreadSig>(
            hotCalcSpread,
            [](HookContext<SpreadSig>& ctx, Il2CppObject*, float /*baseSpread*/, const MethodInfo*) {
                ctx.SkipOriginal(0.0f); // Lower priority (10) zeroes weapon spread
            },
            nullptr,
            SmartHookOptions{ .tier = HookTier::Auto, .freq = HookFreq::Hot, .priority = 10 });

        aimSubB = SmartRouter::HookMethod<SpreadSig>(
            hotCalcSpread,
            [](HookContext<SpreadSig>& ctx, Il2CppObject*, float baseSpread, const MethodInfo*) {
                SX_LOG_TRACE("Telemetry", "Spread query base=%.3f skipped=%d", baseSpread, ctx.IsSkipped() ? 1 : 0);
            },
            nullptr,
            SmartHookOptions{ .tier = HookTier::Auto, .freq = HookFreq::Hot, .priority = 20 });

        // Verify exact slot accounting across all tiers
        TierBudget b = SmartRouter::GetBudget();
        SX_LOG_INFO("Hooks", "Budget: %s (remaining HW slots: %zu/%zu)",
                    SmartRouter::BudgetSummary().c_str(), b.remainingHwSlots, b.maxHwSlots);
    }
};
```

### Example 2: Cross-Platform `Memory::Patch` with Graceful Non-JB iOS Fallback

```cpp
#include "./SxIL2CPP_v2/hooks.h"

static Sx::Memory::Patch            g_staminaPatch;
static Sx::Hook::SmartHookHandle    g_staminaHook;

void EnableInfiniteStamina(const Sx::Method& consumeStamina) {
    void* addr = reinterpret_cast<void*>(consumeStamina.MethodPointer());

    // Emits arch-accurate `ret` / `RET` / `BX LR` on Win/Linux/Android/JB-iOS
    g_staminaPatch = Sx::Memory::Patch::ReturnVoid(addr, /*autoEnable=*/true);
    if (g_staminaPatch.LastStatus() == Sx::Memory::PatchStatus::CodesignForbidden) {
        // On Non-JB iOS, executable pages cannot be patched -> fall back cleanly to SmartRouter!
        using Sig = void(Il2CppObject*, float, const MethodInfo*);
        g_staminaHook = Sx::Hook::SmartRouter::HookMethod<Sig>(
            consumeStamina,
            [](Sx::Hook::HookContext<Sig>& ctx, Il2CppObject*, float, const MethodInfo*) {
                ctx.SkipOriginal();
            });
    }
}
```
