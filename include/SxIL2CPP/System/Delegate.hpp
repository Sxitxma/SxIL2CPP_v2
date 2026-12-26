#pragma once

#include "TypeMap.hpp"
#include "../API/Class.hpp"
#include "../API/Event.hpp"
#include "../API/Method.hpp"
#include "../API/Object.hpp"
#include "../Core/GcHandle.hpp"
#include "../Core/Marshal.hpp"
#include "../Core/RuntimeLayout.hpp"
#include "../Core/Types.hpp"

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace Sx::System {

namespace Detail {

inline constexpr size_t kMaxFabricatedMethodBytes = 128u;
inline constexpr size_t kMinFabricatedMethodBytes = sizeof(void*) * 8u;

// Zero-JIT closure state embedded directly after the fabricated MethodInfo bytes
// inside ClosureMethodBlock. Static templated trampolines recover this state via
// IL2CPP's hidden trailing `const MethodInfo*` argument (100% W^X & arm64e PAC safe).
struct ClosureState {
    void*                 state = nullptr;
    void                (*destroy)(void*) noexcept = nullptr;
    std::atomic<uint32_t> activeCalls{0u};
    std::atomic<bool>     alive{false};
    std::atomic<bool>     stateClaimed{false};
};

// Standard-layout prefix shared between templated trampolines in Delegate.hpp
// and full ClosureMethodBlock in Delegate.cpp.
struct ClosureMethodHeader {
    alignas(void*) uint8_t methodInfo[kMaxFabricatedMethodBytes]{};
    ClosureState           closure{};
};

static_assert(offsetof(ClosureMethodHeader, methodInfo) == 0u,
              "ClosureMethodHeader::methodInfo must sit at offset 0");
static_assert(alignof(ClosureMethodHeader) >= alignof(void*),
              "ClosureMethodHeader must be at least pointer-aligned");

struct ClosureMethodBlock;

template <typename FnPtr>
[[nodiscard]] inline void* CallbackFnToVoid(FnPtr fn) noexcept {
    return reinterpret_cast<void*>(reinterpret_cast<uintptr_t>(fn));
}

template <typename T>
struct ClosureAbiType {
    using Clean = std::remove_cvref_t<T>;
    static_assert(std::is_void_v<Clean> || Sx::ManagedHandle<Clean> || std::is_trivially_copyable_v<Clean>,
                  "ManagedCallback closure types must be void, Sx::ManagedHandle, or trivially copyable C ABI types.");
    static constexpr auto Deduce() noexcept {
        if constexpr (std::is_void_v<Clean>) {
            return static_cast<void*>(nullptr);
        } else if constexpr (Sx::ManagedHandle<Clean>) {
            return static_cast<decltype(std::declval<const Clean&>().Raw())*>(nullptr);
        } else {
            return static_cast<Clean*>(nullptr);
        }
    }
    using Type = std::conditional_t<
        std::is_void_v<Clean>,
        void,
        std::remove_pointer_t<decltype(Deduce())>>;
};

template <typename T>
using ClosureAbiTypeT = typename ClosureAbiType<T>::Type;

template <typename TargetT, typename RawT>
[[nodiscard]] inline TargetT UnmarshalClosureArg(RawT raw) noexcept {
    using Clean = std::remove_cvref_t<TargetT>;
    if constexpr (Sx::ManagedHandle<Clean>) {
        using NonConstPtr = std::remove_const_t<std::remove_pointer_t<RawT>>*;
        return Sx::Detail::FromRawHandle<Clean>(reinterpret_cast<void*>(const_cast<NonConstPtr>(raw)));
    } else {
        return static_cast<TargetT>(raw);
    }
}

template <typename RetT>
[[nodiscard]] inline ClosureAbiTypeT<RetT> MarshalClosureReturn(RetT&& val) noexcept {
    using Clean = std::remove_cvref_t<RetT>;
    if constexpr (Sx::ManagedHandle<Clean>) {
        return val.Raw();
    } else {
        return std::forward<RetT>(val);
    }
}

inline void TryDestroyClosureState(ClosureState& cs) noexcept {
    if (!cs.alive.load(std::memory_order_seq_cst) &&
        cs.activeCalls.load(std::memory_order_seq_cst) == 0u) {
        if (!cs.stateClaimed.exchange(true, std::memory_order_acq_rel)) {
            void* st = std::exchange(cs.state, nullptr);
            auto  fn = std::exchange(cs.destroy, nullptr);
            if (st && fn) {
                fn(st);
            }
        }
    }
}

struct ClosureCallGuard {
    ClosureState* cs = nullptr;

    explicit ClosureCallGuard(ClosureState* state) noexcept : cs(state) {
        if (cs) {
            cs->activeCalls.fetch_add(1u, std::memory_order_seq_cst);
        }
    }

    ~ClosureCallGuard() noexcept {
        if (cs) {
            const uint32_t prev = cs->activeCalls.fetch_sub(1u, std::memory_order_seq_cst);
            if (prev == 1u && !cs->alive.load(std::memory_order_seq_cst)) {
                TryDestroyClosureState(*cs);
            }
        }
    }

    ClosureCallGuard(const ClosureCallGuard&)            = delete;
    ClosureCallGuard& operator=(const ClosureCallGuard&) = delete;
};

template <typename Functor, typename Ret, typename... Args>
ClosureAbiTypeT<Ret> InvokeClosureFromMethod(const MethodInfo* method,
                                             ClosureAbiTypeT<Args>... rawArgs) noexcept {
    using AbiRet = ClosureAbiTypeT<Ret>;
    if (!method) {
        if constexpr (!std::is_void_v<AbiRet>) {
            return AbiRet{};
        } else {
            return;
        }
    }

    auto* hdr = reinterpret_cast<ClosureMethodHeader*>(const_cast<MethodInfo*>(method));
    ClosureState& cs = hdr->closure;
    ClosureCallGuard guard(&cs);

    if (!cs.alive.load(std::memory_order_seq_cst)) {
        if constexpr (!std::is_void_v<AbiRet>) {
            return AbiRet{};
        } else {
            return;
        }
    }

    auto* fn = static_cast<Functor*>(cs.state);
    if (!fn) {
        if constexpr (!std::is_void_v<AbiRet>) {
            return AbiRet{};
        } else {
            return;
        }
    }

#if SX_HAS_EXCEPTIONS
    try {
        if constexpr (std::is_void_v<Ret>) {
            (void)(*fn)(UnmarshalClosureArg<Args>(rawArgs)...);
            return;
        } else {
            return MarshalClosureReturn<Ret>((*fn)(UnmarshalClosureArg<Args>(rawArgs)...));
        }
    } catch (...) {
        if constexpr (!std::is_void_v<AbiRet>) {
            return AbiRet{};
        } else {
            return;
        }
    }
#else
    if constexpr (std::is_void_v<Ret>) {
        (void)(*fn)(UnmarshalClosureArg<Args>(rawArgs)...);
        return;
    } else {
        return MarshalClosureReturn<Ret>((*fn)(UnmarshalClosureArg<Args>(rawArgs)...));
    }
#endif
}

// Unity >= 2021.2 static delegate trampoline: (Args..., const MethodInfo*)
template <typename Functor, typename Ret, typename... Args>
ClosureAbiTypeT<Ret> ClosureTrampolineModern(ClosureAbiTypeT<Args>... args,
                                             const MethodInfo* method) noexcept {
    return InvokeClosureFromMethod<Functor, Ret, Args...>(method, args...);
}

// Unity < 2021.2 static delegate trampoline: (void* dummyThis, Args..., const MethodInfo*)
template <typename Functor, typename Ret, typename... Args>
ClosureAbiTypeT<Ret> ClosureTrampolineDummyThis(void*,
                                                ClosureAbiTypeT<Args>... args,
                                                const MethodInfo* method) noexcept {
    return InvokeClosureFromMethod<Functor, Ret, Args...>(method, args...);
}

// Delegate class resolution helpers (implemented in src/System/Delegate.cpp)
[[nodiscard]] Sx::Class ResolveActionClass(std::span<const Sx::Class> argClasses);
[[nodiscard]] Sx::Class ResolveFuncClass(Sx::Class retClass, std::span<const Sx::Class> argClasses);
[[nodiscard]] Sx::Class ResolveUnityActionClass(std::span<const Sx::Class> argClasses);

template <typename... Args>
[[nodiscard]] Sx::Class ResolveActionClassFor() {
    if constexpr (sizeof...(Args) == 0u) {
        return ResolveActionClass({});
    } else {
        const std::array<Sx::Class, sizeof...(Args)> args = { ToIl2CppClass<Args>()... };
        return ResolveActionClass(args);
    }
}

template <typename Ret, typename... Args>
[[nodiscard]] Sx::Class ResolveFuncClassFor() {
    const Sx::Class retCls = ToIl2CppClass<Ret>();
    if constexpr (sizeof...(Args) == 0u) {
        return ResolveFuncClass(retCls, {});
    } else {
        const std::array<Sx::Class, sizeof...(Args)> args = { ToIl2CppClass<Args>()... };
        return ResolveFuncClass(retCls, args);
    }
}

template <typename... Args>
[[nodiscard]] Sx::Class ResolveUnityActionClassFor() {
    if constexpr (sizeof...(Args) == 0u) {
        return ResolveUnityActionClass({});
    } else {
        const std::array<Sx::Class, sizeof...(Args)> args = { ToIl2CppClass<Args>()... };
        return ResolveUnityActionClass(args);
    }
}

} // namespace Detail

// -----------------------------------------------------------------------------
// Delegate: Trivially copyable non-owning handle wrapping System.Delegate
// -----------------------------------------------------------------------------
class Delegate : public Sx::ManagedHandleTag {
public:
    constexpr Delegate() noexcept = default;
    constexpr Delegate(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit Delegate(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit Delegate(Sx::Object obj) noexcept : raw_(obj.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Delegate& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    // Dynamically probed System.Delegate field accessors (via RuntimeLayout)
    [[nodiscard]] void* MethodPtr() const noexcept;
    [[nodiscard]] void* InvokeImpl() const noexcept;
    [[nodiscard]] Sx::Object Target() const noexcept;
    [[nodiscard]] Sx::Method GetMethod() const noexcept;

    // Null-safe static delegate composition helpers
    [[nodiscard]] static Delegate Combine(Delegate a, Delegate b);
    [[nodiscard]] static Delegate Remove(Delegate source, Delegate value);

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// MulticastDelegate: Trivially copyable non-owning handle wrapping System.MulticastDelegate
// -----------------------------------------------------------------------------
class MulticastDelegate : public Sx::ManagedHandleTag {
public:
    constexpr MulticastDelegate() noexcept = default;
    constexpr MulticastDelegate(std::nullptr_t) noexcept : raw_(nullptr) {}
    constexpr explicit MulticastDelegate(Il2CppObject* raw) noexcept : raw_(raw) {}
    constexpr explicit MulticastDelegate(Sx::Object obj) noexcept : raw_(obj.Raw()) {}
    constexpr explicit MulticastDelegate(Delegate del) noexcept : raw_(del.Raw()) {}

    [[nodiscard]] constexpr Il2CppObject* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const MulticastDelegate& other) const noexcept { return raw_ == other.raw_; }

    [[nodiscard]] Delegate AsDelegate() const noexcept { return Delegate(raw_); }
    [[nodiscard]] Sx::Object AsObject() const noexcept { return Sx::Object(raw_); }

    [[nodiscard]] void* MethodPtr() const noexcept { return AsDelegate().MethodPtr(); }
    [[nodiscard]] void* InvokeImpl() const noexcept { return AsDelegate().InvokeImpl(); }
    [[nodiscard]] Sx::Object Target() const noexcept { return AsDelegate().Target(); }
    [[nodiscard]] Sx::Method GetMethod() const noexcept { return AsDelegate().GetMethod(); }

    [[nodiscard]] std::vector<Delegate> InvocationList() const;

private:
    Il2CppObject* raw_ = nullptr;
};

// -----------------------------------------------------------------------------
// ManagedCallback: Move-only RAII owner for a native-backed managed delegate.
// Supports both stateless native pointers / existing Sx::Method bindings AND
// zero-JIT stateful C++20 lambdas (100% Apple W^X & arm64e PAC safe).
// Uses a dynamically sized ClosureMethodBlock (Unity 2018-6000+ safe) copied
// via SafeMem::ReadNoFault, with atomic tombstone & deferred retirement pool
// on Reset() so copied managed delegates never null-jump or UAF.
// -----------------------------------------------------------------------------
class ManagedCallback {
public:
    ManagedCallback() noexcept = default;
    ~ManagedCallback() noexcept;

    ManagedCallback(const ManagedCallback&)            = delete;
    ManagedCallback& operator=(const ManagedCallback&) = delete;

    ManagedCallback(ManagedCallback&& other) noexcept;
    ManagedCallback& operator=(ManagedCallback&& other) noexcept;

    // Low-level stateless delegate creation from a raw IL2CPP-ABI function pointer.
    [[nodiscard]] static ManagedCallback Create(Sx::Class delegateClass,
                                                void* nativeCallback,
                                                Il2CppObject* target = nullptr,
                                                std::string_view name = "SxManagedCallback");

    // Bind a managed delegate to an existing Sx::Method (clones MethodInfo safely).
    [[nodiscard]] static ManagedCallback CreateFromMethod(Sx::Class delegateClass,
                                                          Sx::Method method,
                                                          Il2CppObject* target = nullptr);
    [[nodiscard]] static ManagedCallback CreateFromMethod(Sx::Class delegateClass,
                                                          Sx::Method method,
                                                          Sx::Object target);

    // Zero-JIT stateful C++20 closure binding for any delegate class.
    // Automatically handles Unity >=2021.2 (Args..., MethodInfo*) and
    // Unity <2021.2 (void* dummyThis, Args..., MethodInfo*) ABIs via RuntimeLayout.
    template <typename Ret, typename... Args, typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, Sx::Class> &&
                  !std::is_same_v<std::remove_cvref_t<Functor>, void*> &&
                  std::is_invocable_r_v<Ret, std::decay_t<Functor>&, Args...>)
    [[nodiscard]] static ManagedCallback CreateClosure(Sx::Class delegateClass,
                                                       Functor&& fn,
                                                       std::string_view name = "SxManagedClosure") {
        using DecayedFn = std::decay_t<Functor>;
        if (!delegateClass.Valid()) {
            return {};
        }
        if constexpr (std::is_pointer_v<DecayedFn>) {
            if (fn == nullptr) {
                return {};
            }
        }

        void* invokeImplTrampoline =
            Detail::CallbackFnToVoid(&Detail::ClosureTrampolineDummyThis<DecayedFn, Ret, Args...>);
        void* methodPtrTrampoline = Sx::Layout().staticMethodHasDummyThis
            ? invokeImplTrampoline
            : Detail::CallbackFnToVoid(&Detail::ClosureTrampolineModern<DecayedFn, Ret, Args...>);

        auto* statePtr = new DecayedFn(std::forward<Functor>(fn));
        auto destroyFn = +[](void* p) noexcept {
            delete static_cast<DecayedFn*>(p);
        };
        return CreateWithClosure(delegateClass,
                                 methodPtrTrampoline,
                                 invokeImplTrampoline,
                                 statePtr,
                                 destroyFn,
                                 name);
    }

    // System.Action / System.Action<Args...> — stateful or stateless C++20 callable
    template <typename... Args, typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, Sx::Class> &&
                  !std::is_same_v<std::remove_cvref_t<Functor>, void*> &&
                  std::is_invocable_v<std::decay_t<Functor>&, Args...>)
    [[nodiscard]] static ManagedCallback CreateAction(Functor&& fn,
                                                      std::string_view name = "SxManagedAction") {
        const Sx::Class actionCls = Detail::ResolveActionClassFor<Args...>();
        if (!actionCls.Valid()) {
            return {};
        }
        return CreateClosure<void, Args...>(actionCls, std::forward<Functor>(fn), name);
    }

    // Explicit delegate class overload for Action-like void(Args...) closures
    template <typename... Args, typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, void*> &&
                  std::is_invocable_v<std::decay_t<Functor>&, Args...>)
    [[nodiscard]] static ManagedCallback CreateAction(Sx::Class delegateClass,
                                                      Functor&& fn,
                                                      std::string_view name = "SxManagedAction") {
        return CreateClosure<void, Args...>(delegateClass, std::forward<Functor>(fn), name);
    }

    // Stateless raw IL2CPP-ABI native pointer overload for System.Action<Args...>
    template <typename... Args>
    [[nodiscard]] static ManagedCallback CreateAction(void* nativeCallback,
                                                      Il2CppObject* target = nullptr,
                                                      std::string_view name = "SxManagedAction") {
        const Sx::Class actionCls = Detail::ResolveActionClassFor<Args...>();
        if (!actionCls.Valid()) {
            return {};
        }
        return Create(actionCls, nativeCallback, target, name);
    }

    // System.Func<Args..., Ret> — stateful or stateless C++20 callable
    template <typename Ret, typename... Args, typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, Sx::Class> &&
                  !std::is_same_v<std::remove_cvref_t<Functor>, void*> &&
                  std::is_invocable_r_v<Ret, std::decay_t<Functor>&, Args...>)
    [[nodiscard]] static ManagedCallback CreateFunc(Functor&& fn,
                                                    std::string_view name = "SxManagedFunc") {
        const Sx::Class funcCls = Detail::ResolveFuncClassFor<Ret, Args...>();
        if (!funcCls.Valid()) {
            return {};
        }
        return CreateClosure<Ret, Args...>(funcCls, std::forward<Functor>(fn), name);
    }

    // Explicit delegate class overload for Func-like Ret(Args...) closures
    template <typename Ret, typename... Args, typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, void*> &&
                  std::is_invocable_r_v<Ret, std::decay_t<Functor>&, Args...>)
    [[nodiscard]] static ManagedCallback CreateFunc(Sx::Class delegateClass,
                                                    Functor&& fn,
                                                    std::string_view name = "SxManagedFunc") {
        return CreateClosure<Ret, Args...>(delegateClass, std::forward<Functor>(fn), name);
    }

    // Stateless raw IL2CPP-ABI native pointer overload for System.Func<Args..., Ret>
    template <typename Ret, typename... Args>
    [[nodiscard]] static ManagedCallback CreateFunc(void* nativeCallback,
                                                    Il2CppObject* target = nullptr,
                                                    std::string_view name = "SxManagedFunc") {
        const Sx::Class funcCls = Detail::ResolveFuncClassFor<Ret, Args...>();
        if (!funcCls.Valid()) {
            return {};
        }
        return Create(funcCls, nativeCallback, target, name);
    }

    // UnityEngine.Events.UnityAction / UnityAction<Args...> — stateful or stateless C++20 callable
    template <typename... Args, typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, Sx::Class> &&
                  !std::is_same_v<std::remove_cvref_t<Functor>, void*> &&
                  std::is_invocable_v<std::decay_t<Functor>&, Args...>)
    [[nodiscard]] static ManagedCallback CreateUnityAction(Functor&& fn,
                                                           std::string_view name = "SxUnityAction") {
        const Sx::Class uaCls = Detail::ResolveUnityActionClassFor<Args...>();
        if (!uaCls.Valid()) {
            return {};
        }
        return CreateClosure<void, Args...>(uaCls, std::forward<Functor>(fn), name);
    }

    // Explicit delegate class overload for UnityAction-like void(Args...) closures
    template <typename... Args, typename Functor>
        requires (!std::is_same_v<std::remove_cvref_t<Functor>, void*> &&
                  std::is_invocable_v<std::decay_t<Functor>&, Args...>)
    [[nodiscard]] static ManagedCallback CreateUnityAction(Sx::Class delegateClass,
                                                           Functor&& fn,
                                                           std::string_view name = "SxUnityAction") {
        return CreateClosure<void, Args...>(delegateClass, std::forward<Functor>(fn), name);
    }

    // Stateless raw IL2CPP-ABI native pointer overload for UnityAction<Args...>
    template <typename... Args>
    [[nodiscard]] static ManagedCallback CreateUnityAction(void* nativeCallback,
                                                           Il2CppObject* target = nullptr,
                                                           std::string_view name = "SxUnityAction") {
        const Sx::Class uaCls = Detail::ResolveUnityActionClassFor<Args...>();
        if (!uaCls.Valid()) {
            return {};
        }
        return Create(uaCls, nativeCallback, target, name);
    }

    [[nodiscard]] Delegate GetDelegate() const noexcept { return Delegate(delegateRoot_.Get()); }
    [[nodiscard]] Il2CppObject* Raw() const noexcept { return delegateRoot_.Get(); }
    [[nodiscard]] bool Valid() const noexcept { return delegateRoot_.Get() != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    void Reset() noexcept;

private:
    [[nodiscard]] static ManagedCallback CreateWithClosure(Sx::Class delegateClass,
                                                           void* methodPtrTrampoline,
                                                           void* invokeImplTrampoline,
                                                           void* closureState,
                                                           void (*destroyFn)(void*) noexcept,
                                                           std::string_view name);

    Detail::ClosureMethodBlock* block_ = nullptr;
    Sx::GcRoot<Il2CppObject>    delegateRoot_;
};

// -----------------------------------------------------------------------------
// EventSubscription: Move-only RAII subscription handle for C# events and
// UnityEngine.Events.UnityEvent (AddListener / RemoveListener).
// Automatically unsubscribes on destruction (safely checking Sx::IsInitialized())
// and tombstones the owned ManagedCallback.
// -----------------------------------------------------------------------------
class EventSubscription {
public:
    EventSubscription() noexcept = default;
    ~EventSubscription() noexcept;

    EventSubscription(const EventSubscription&)            = delete;
    EventSubscription& operator=(const EventSubscription&) = delete;

    EventSubscription(EventSubscription&& other) noexcept;
    EventSubscription& operator=(EventSubscription&& other) noexcept;

    // Subscribe a ManagedCallback to an instance or static C# Event.
    [[nodiscard]] static EventSubscription Subscribe(Sx::Event ev,
                                                     Sx::Object instance,
                                                     ManagedCallback cb);

    // Convenience overload for static C# Events (no instance target).
    [[nodiscard]] static EventSubscription Subscribe(Sx::Event ev, ManagedCallback cb) {
        return Subscribe(ev, Sx::Object{}, std::move(cb));
    }

    // Subscribe a ManagedCallback (e.g. UnityAction) to a UnityEngine.Events.UnityEvent
    // (or UnityEvent<T...>) via AddListener / RemoveListener.
    [[nodiscard]] static EventSubscription SubscribeUnityEvent(Sx::Object unityEvent,
                                                               ManagedCallback cb);

    // Unsubscribe from the managed event (if Sx::IsInitialized()) and tombstone callback.
    void Unsubscribe() noexcept;
    void Reset() noexcept { Unsubscribe(); }

    [[nodiscard]] bool Active() const noexcept { return active_; }
    [[nodiscard]] bool Valid() const noexcept { return active_; }
    [[nodiscard]] explicit operator bool() const noexcept { return active_; }

    [[nodiscard]] Delegate GetDelegate() const noexcept { return callback_.GetDelegate(); }

private:
    enum class Kind : uint8_t {
        None       = 0,
        ClrEvent   = 1,
        UnityEvent = 2,
    };

    Kind                     kind_ = Kind::None;
    Sx::Event                event_{};
    Sx::Method               removeMethod_{};
    Sx::GcRoot<Il2CppObject> targetRoot_{};
    ManagedCallback          callback_{};
    bool                     active_ = false;
};

static_assert(std::is_trivially_copyable_v<Delegate>, "Delegate must be trivially copyable");
static_assert(sizeof(Delegate) == sizeof(void*), "Delegate must be pointer-sized");
static_assert(Sx::ManagedHandle<Delegate>, "Delegate must satisfy Sx::ManagedHandle");
static_assert(std::is_trivially_copyable_v<MulticastDelegate>, "MulticastDelegate must be trivially copyable");
static_assert(sizeof(MulticastDelegate) == sizeof(void*), "MulticastDelegate must be pointer-sized");
static_assert(Sx::ManagedHandle<MulticastDelegate>, "MulticastDelegate must satisfy Sx::ManagedHandle");

} // namespace Sx::System
