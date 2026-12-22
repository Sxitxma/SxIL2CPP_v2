#pragma once

#include "GcHandle.hpp"
#include "Log.hpp"
#include "Marshal.hpp"
#include "RuntimeLayout.hpp"
#include "Types.hpp"
#include "../API/Exception.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace Sx {

// Forward declarations for seamless API/ integration without circular includes
class Class;
class Field;
class Method;
class BoundClass;

// -----------------------------------------------------------------------------
// 3-State Atomic Binding Resolution State (Positive & Negative Caching)
// -----------------------------------------------------------------------------
enum class BindState : uint8_t {
    Unresolved = 0,
    Resolved   = 1,
    Failed     = 2,
};

namespace Detail {

template <typename T>
[[nodiscard]] Il2CppClass* UnwrapClass(T&& value) noexcept {
    using Decayed = std::decay_t<T>;
    if constexpr (std::is_same_v<Decayed, Il2CppClass*>) {
        return value;
    } else if constexpr (std::is_same_v<Decayed, const Il2CppClass*>) {
        return const_cast<Il2CppClass*>(value);
    } else if constexpr (std::is_pointer_v<Decayed>) {
        return value ? value->Raw() : nullptr;
    } else {
        return value.Raw();
    }
}

template <typename T>
[[nodiscard]] FieldInfo* UnwrapField(T&& value) noexcept {
    using Decayed = std::decay_t<T>;
    if constexpr (std::is_same_v<Decayed, FieldInfo*>) {
        return value;
    } else if constexpr (std::is_same_v<Decayed, const FieldInfo*>) {
        return const_cast<FieldInfo*>(value);
    } else if constexpr (std::is_pointer_v<Decayed>) {
        return value ? value->Raw() : nullptr;
    } else {
        return value.Raw();
    }
}

template <typename T>
[[nodiscard]] const MethodInfo* UnwrapMethod(T&& value) noexcept {
    using Decayed = std::decay_t<T>;
    if constexpr (std::is_same_v<Decayed, const MethodInfo*> || std::is_same_v<Decayed, MethodInfo*>) {
        return value;
    } else if constexpr (std::is_pointer_v<Decayed>) {
        return value ? value->Raw() : nullptr;
    } else {
        return value.Raw();
    }
}

// -----------------------------------------------------------------------------
// TinyResolver<R>: <functional>-Free Lightweight Non-Allocating Callable Holder
//   - Plain function pointers & stateless lambdas: stored directly (0 heap alloc)
//   - Small capturing lambdas (<= 32 bytes): inline SBO (0 heap alloc)
//   - Large captures (> 32 bytes): heap fallback (still 0 <functional>)
// -----------------------------------------------------------------------------
template <typename R>
class TinyResolver {
public:
    using PlainFn = R (*)();

    static constexpr size_t kInlineSize  = 32u;
    static constexpr size_t kInlineAlign = alignof(std::max_align_t);

    TinyResolver() noexcept = default;
    TinyResolver(std::nullptr_t) noexcept {}
    TinyResolver(PlainFn fn) noexcept : plainFn_(fn) {}

    template <typename Fn,
              typename Decayed = std::decay_t<Fn>,
              typename = std::enable_if_t<
                  !std::is_same_v<Decayed, TinyResolver> &&
                  !std::is_same_v<Decayed, std::nullptr_t> &&
                  !std::is_same_v<Decayed, PlainFn> &&
                  std::is_invocable_r_v<R, Decayed&>>>
    TinyResolver(Fn&& fn) {
        if constexpr (std::is_convertible_v<Decayed, PlainFn>) {
            plainFn_ = static_cast<PlainFn>(fn);
        } else if constexpr (sizeof(Decayed) <= kInlineSize &&
                             alignof(Decayed) <= kInlineAlign &&
                             std::is_nothrow_move_constructible_v<Decayed>) {
            ::new (static_cast<void*>(storage_)) Decayed(std::forward<Fn>(fn));
            ops_ = &InlineOps<Decayed>::kOps;
        } else {
            auto* heapObj = new Decayed(std::forward<Fn>(fn));
            std::memcpy(storage_, &heapObj, sizeof(heapObj));
            ops_ = &HeapOps<Decayed>::kOps;
        }
    }

    TinyResolver(TinyResolver&& other) noexcept {
        MoveFrom(other);
    }

    TinyResolver& operator=(TinyResolver&& other) noexcept {
        if (this != &other) {
            Reset();
            MoveFrom(other);
        }
        return *this;
    }

    TinyResolver(const TinyResolver&)            = delete;
    TinyResolver& operator=(const TinyResolver&) = delete;

    ~TinyResolver() noexcept {
        Reset();
    }

    void Reset() noexcept {
        if (ops_) {
            ops_->destroy(storage_);
            ops_ = nullptr;
        }
        plainFn_ = nullptr;
    }

    [[nodiscard]] bool Valid() const noexcept {
        return plainFn_ != nullptr || ops_ != nullptr;
    }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    [[nodiscard]] R Invoke() const noexcept {
        if (plainFn_) {
            try {
                return plainFn_();
            } catch (...) {
                return R{};
            }
        }
        if (ops_) {
            try {
                return ops_->invoke(storage_);
            } catch (...) {
                return R{};
            }
        }
        return R{};
    }

    [[nodiscard]] R operator()() const noexcept { return Invoke(); }

private:
    struct Ops {
        R    (*invoke)(const void* storage);
        void (*destroy)(void* storage) noexcept;
        void (*move)(void* dst, void* src) noexcept;
    };

    template <typename F>
    struct InlineOps {
        static R Invoke(const void* storage) {
            return (*std::launder(reinterpret_cast<F*>(const_cast<void*>(storage))))();
        }
        static void Destroy(void* storage) noexcept {
            std::launder(reinterpret_cast<F*>(storage))->~F();
        }
        static void Move(void* dst, void* src) noexcept {
            F* srcObj = std::launder(reinterpret_cast<F*>(src));
            ::new (dst) F(std::move(*srcObj));
            srcObj->~F();
        }
        static inline constexpr Ops kOps{&Invoke, &Destroy, &Move};
    };

    template <typename F>
    struct HeapOps {
        static R Invoke(const void* storage) {
            F* obj = nullptr;
            std::memcpy(&obj, storage, sizeof(obj));
            return (*obj)();
        }
        static void Destroy(void* storage) noexcept {
            F* obj = nullptr;
            std::memcpy(&obj, storage, sizeof(obj));
            delete obj;
        }
        static void Move(void* dst, void* src) noexcept {
            std::memcpy(dst, src, sizeof(F*));
            F* nullObj = nullptr;
            std::memcpy(src, &nullObj, sizeof(F*));
        }
        static inline constexpr Ops kOps{&Invoke, &Destroy, &Move};
    };

    void MoveFrom(TinyResolver& other) noexcept {
        plainFn_ = std::exchange(other.plainFn_, nullptr);
        if (other.ops_) {
            ops_ = std::exchange(other.ops_, nullptr);
            ops_->move(storage_, other.storage_);
        }
    }

    // Two pointers = 8B on 32-bit, 16B on 64-bit: natural alignment before storage_ (zero C4324 padding).
    PlainFn    plainFn_ = nullptr;
    const Ops* ops_     = nullptr;
    alignas(kInlineAlign) unsigned char storage_[kInlineSize]{};
};

// Resolver factory helpers: stateless lambdas returning Sx::Class/Field/Method become plain function pointers!
template <typename Fn>
[[nodiscard]] TinyResolver<Il2CppClass*> MakeClassResolver(Fn&& fn) {
    using Decayed = std::decay_t<Fn>;
    using RetT    = std::invoke_result_t<Decayed&>;
    if constexpr (std::is_convertible_v<Decayed, Il2CppClass* (*)()>) {
        return TinyResolver<Il2CppClass*>(static_cast<Il2CppClass* (*)()>(fn));
    } else if constexpr (std::is_same_v<std::decay_t<RetT>, Il2CppClass*>) {
        return TinyResolver<Il2CppClass*>(std::forward<Fn>(fn));
    } else if constexpr (std::is_empty_v<Decayed> && std::is_default_constructible_v<Decayed>) {
        return TinyResolver<Il2CppClass*>(+[]() -> Il2CppClass* {
            Decayed inst{};
            return UnwrapClass(inst());
        });
    } else {
        return TinyResolver<Il2CppClass*>([f = std::forward<Fn>(fn)]() mutable -> Il2CppClass* {
            return UnwrapClass(f());
        });
    }
}

template <typename Fn>
[[nodiscard]] TinyResolver<FieldInfo*> MakeFieldResolver(Fn&& fn) {
    using Decayed = std::decay_t<Fn>;
    using RetT    = std::invoke_result_t<Decayed&>;
    if constexpr (std::is_convertible_v<Decayed, FieldInfo* (*)()>) {
        return TinyResolver<FieldInfo*>(static_cast<FieldInfo* (*)()>(fn));
    } else if constexpr (std::is_same_v<std::decay_t<RetT>, FieldInfo*>) {
        return TinyResolver<FieldInfo*>(std::forward<Fn>(fn));
    } else if constexpr (std::is_empty_v<Decayed> && std::is_default_constructible_v<Decayed>) {
        return TinyResolver<FieldInfo*>(+[]() -> FieldInfo* {
            Decayed inst{};
            return UnwrapField(inst());
        });
    } else {
        return TinyResolver<FieldInfo*>([f = std::forward<Fn>(fn)]() mutable -> FieldInfo* {
            return UnwrapField(f());
        });
    }
}

template <typename Fn>
[[nodiscard]] TinyResolver<const MethodInfo*> MakeMethodResolver(Fn&& fn) {
    using Decayed = std::decay_t<Fn>;
    using RetT    = std::invoke_result_t<Decayed&>;
    if constexpr (std::is_convertible_v<Decayed, const MethodInfo* (*)()>) {
        return TinyResolver<const MethodInfo*>(static_cast<const MethodInfo* (*)()>(fn));
    } else if constexpr (std::is_same_v<std::decay_t<RetT>, const MethodInfo*>) {
        return TinyResolver<const MethodInfo*>(std::forward<Fn>(fn));
    } else if constexpr (std::is_empty_v<Decayed> && std::is_default_constructible_v<Decayed>) {
        return TinyResolver<const MethodInfo*>(+[]() -> const MethodInfo* {
            Decayed inst{};
            return UnwrapMethod(inst());
        });
    } else {
        return TinyResolver<const MethodInfo*>([f = std::forward<Fn>(fn)]() mutable -> const MethodInfo* {
            return UnwrapMethod(f());
        });
    }
}

// -----------------------------------------------------------------------------
// Intrusive Auto-Reset Registry Node (unlinks cleanly on destruction & Shutdown)
// -----------------------------------------------------------------------------
struct BindingNode {
    using ResetFn = void (*)(void*) noexcept;

    BindingNode*      prev    = nullptr;
    BindingNode*      next    = nullptr;
    ResetFn           resetFn = nullptr;
    void*             owner   = nullptr;
    std::atomic<bool> registered{false};

    constexpr BindingNode(ResetFn fn, void* ownerPtr) noexcept
        : resetFn(fn), owner(ownerPtr) {}
    ~BindingNode() noexcept;

    BindingNode(const BindingNode&)            = delete;
    BindingNode& operator=(const BindingNode&) = delete;
    BindingNode(BindingNode&&)                 = delete;
    BindingNode& operator=(BindingNode&&)      = delete;
};

void RegisterBindingNode(BindingNode* node) noexcept;
void UnregisterBindingNode(BindingNode* node) noexcept;

// Runtime export bridges (implemented in src/Core/Bindings.cpp to keep Bindings.hpp thin)
[[nodiscard]] Il2CppClass* FindClassByName(const char* assemblyName,
                                           const char* ns,
                                           const char* className) noexcept;
[[nodiscard]] Il2CppClass* FindClassByTwoArgs(const char* nsOrAssembly,
                                              const char* classNameOrFullName) noexcept;
[[nodiscard]] Il2CppClass* FindClassByFullName(const char* fullName) noexcept;
[[nodiscard]] FieldInfo* FindFieldOnClass(Il2CppClass* klass, const char* fieldName) noexcept;
[[nodiscard]] const MethodInfo* FindMethodOnClass(Il2CppClass* klass,
                                                  const char* methodName,
                                                  int argCount) noexcept;

[[nodiscard]] bool BindingFieldStaticGetRaw(FieldInfo* field, void* outBuffer) noexcept;
[[nodiscard]] bool BindingFieldStaticSetRaw(FieldInfo* field, const void* inBuffer) noexcept;
[[nodiscard]] Il2CppObject* BindingRuntimeInvokeRaw(const MethodInfo* method,
                                                    void* instance,
                                                    void** params,
                                                    Il2CppException** exc,
                                                    bool& outInvoked) noexcept;
[[nodiscard]] const MethodInfo* BindingResolveVirtualMethod(Il2CppObject* instance,
                                                            const MethodInfo* method) noexcept;
[[nodiscard]] void* BindingUnboxRaw(Il2CppObject* obj) noexcept;

// Lightweight C++ type ABI descriptor for bind-time verification in BindingSet
enum class CppAbiKind : uint8_t {
    Unknown      = 0,
    Void         = 1,
    Bool         = 2,
    SignedInt    = 3,
    UnsignedInt  = 4,
    Float        = 5,
    Double       = 6,
    PointerOrRef = 7,
    ValueStruct  = 8,
};

struct ProfileBindingAccess;

struct CppTypeAbi {
    CppAbiKind kind = CppAbiKind::Unknown;
    size_t     size = 0;
};

[[nodiscard]] bool BindingVerifyTypeAbi(CppTypeAbi cpp,
                                        const Il2CppType* ilType,
                                        std::string_view context,
                                        std::string& outReason);

template <typename T>
[[nodiscard]] constexpr CppTypeAbi DescribeCppType() noexcept {
    using D = std::remove_cvref_t<T>;
    if constexpr (std::is_void_v<D>) {
        return {CppAbiKind::Void, 0u};
    } else if constexpr (std::is_same_v<D, bool>) {
        return {CppAbiKind::Bool, sizeof(bool)};
    } else if constexpr (ManagedHandle<D> || IsGcSmartHandleV<D> ||
                         std::is_pointer_v<D> || std::is_same_v<D, std::nullptr_t> ||
                         std::is_same_v<D, std::string> || std::is_same_v<D, std::string_view>) {
        return {CppAbiKind::PointerOrRef, sizeof(void*)};
    } else if constexpr (std::is_same_v<D, float>) {
        return {CppAbiKind::Float, sizeof(float)};
    } else if constexpr (std::is_same_v<D, double>) {
        return {CppAbiKind::Double, sizeof(double)};
    } else if constexpr (std::is_enum_v<D>) {
        using U = std::underlying_type_t<D>;
        return {std::is_signed_v<U> ? CppAbiKind::SignedInt : CppAbiKind::UnsignedInt, sizeof(D)};
    } else if constexpr (std::is_integral_v<D>) {
        return {std::is_signed_v<D> ? CppAbiKind::SignedInt : CppAbiKind::UnsignedInt, sizeof(D)};
    } else {
        return {CppAbiKind::ValueStruct, sizeof(D)};
    }
}

} // namespace Detail

// -----------------------------------------------------------------------------
// ResolveChain<PtrT>: Ordered Fallback Resolution Chain (Zero <functional>)
// -----------------------------------------------------------------------------
template <typename PtrT>
class ResolveChain {
public:
    ResolveChain() = default;
    ResolveChain(ResolveChain&&) noexcept = default;
    ResolveChain& operator=(ResolveChain&&) noexcept = default;
    ResolveChain(const ResolveChain&) = delete;
    ResolveChain& operator=(const ResolveChain&) = delete;

    template <typename Fn,
              typename = std::enable_if_t<
                  !std::is_same_v<std::decay_t<Fn>, ResolveChain> &&
                  std::is_invocable_v<std::decay_t<Fn>&>>>
    ResolveChain& Then(Fn&& fn) {
        if constexpr (std::is_same_v<PtrT, Il2CppClass*>) {
            steps_.push_back(Detail::MakeClassResolver(std::forward<Fn>(fn)));
        } else if constexpr (std::is_same_v<PtrT, FieldInfo*>) {
            steps_.push_back(Detail::MakeFieldResolver(std::forward<Fn>(fn)));
        } else if constexpr (std::is_same_v<PtrT, const MethodInfo*>) {
            steps_.push_back(Detail::MakeMethodResolver(std::forward<Fn>(fn)));
        } else {
            steps_.emplace_back(std::forward<Fn>(fn));
        }
        return *this;
    }

    ResolveChain& ThenResolver(Detail::TinyResolver<PtrT> resolver) {
        if (resolver.Valid()) {
            steps_.push_back(std::move(resolver));
        }
        return *this;
    }

    // Convenience typed fallback builders
    template <typename P = PtrT, typename = std::enable_if_t<std::is_same_v<P, Il2CppClass*>>>
    ResolveChain& ThenName(const char* assemblyName, const char* ns, const char* className) {
        steps_.emplace_back([assemblyName, ns, className]() noexcept -> Il2CppClass* {
            return Detail::FindClassByName(assemblyName, ns, className);
        });
        return *this;
    }

    template <typename P = PtrT, typename = std::enable_if_t<std::is_same_v<P, Il2CppClass*>>>
    ResolveChain& ThenName(const char* nsOrAssembly, const char* classNameOrFullName) {
        steps_.emplace_back([nsOrAssembly, classNameOrFullName]() noexcept -> Il2CppClass* {
            return Detail::FindClassByTwoArgs(nsOrAssembly, classNameOrFullName);
        });
        return *this;
    }

    template <typename P = PtrT, typename = std::enable_if_t<std::is_same_v<P, FieldInfo*>>>
    ResolveChain& ThenField(const BoundClass& owner, const char* fieldName);

    template <typename P = PtrT, typename = std::enable_if_t<std::is_same_v<P, const MethodInfo*>>>
    ResolveChain& ThenMethod(const BoundClass& owner, const char* methodName, int argCount = -1);

    [[nodiscard]] PtrT Resolve() const noexcept {
        for (const auto& step : steps_) {
            if (PtrT p = step.Invoke()) {
                return p;
            }
        }
        return nullptr;
    }

    [[nodiscard]] bool Empty() const noexcept { return steps_.empty(); }
    [[nodiscard]] size_t Size() const noexcept { return steps_.size(); }

    [[nodiscard]] std::vector<Detail::TinyResolver<PtrT>> TakeSteps() noexcept {
        return std::move(steps_);
    }

private:
    std::vector<Detail::TinyResolver<PtrT>> steps_;
};

// -----------------------------------------------------------------------------
// BoundClass: 3-State Atomic Lazily-Resolved Il2CppClass* Handle
// -----------------------------------------------------------------------------
class BoundClass {
public:
    BoundClass() noexcept = default;

    BoundClass(const char* assemblyName, const char* ns, const char* className) noexcept
        : hintAssembly_(assemblyName),
          hintNamespace_(ns),
          hintName_(className),
          twoArgMode_(false) {}

    // Supports both ("UnityEngine", "Transform") AND ("Assembly-CSharp.dll", "Game.Player")
    BoundClass(const char* nsOrAssembly, const char* classNameOrFullName) noexcept
        : hintAssembly_(nullptr),
          hintNamespace_(nsOrAssembly),
          hintName_(classNameOrFullName),
          twoArgMode_(true) {}

    explicit BoundClass(const char* fullName) noexcept
        : hintAssembly_(nullptr),
          hintNamespace_(nullptr),
          hintName_(fullName),
          twoArgMode_(false) {}

    explicit BoundClass(ResolveChain<Il2CppClass*> chain) {
        AppendFallbacks(std::move(chain));
    }

    template <typename Fn,
              typename = std::enable_if_t<
                  !std::is_same_v<std::decay_t<Fn>, BoundClass> &&
                  !std::is_same_v<std::decay_t<Fn>, ResolveChain<Il2CppClass*>> &&
                  !std::is_convertible_v<Fn, const char*> &&
                  std::is_invocable_v<std::decay_t<Fn>&>>>
    explicit BoundClass(Fn&& resolver)
        : resolver_(Detail::MakeClassResolver(std::forward<Fn>(resolver))) {}

    BoundClass(const BoundClass&)            = delete;
    BoundClass& operator=(const BoundClass&) = delete;
    BoundClass(BoundClass&&)                 = delete;
    BoundClass& operator=(BoundClass&&)      = delete;
    ~BoundClass() noexcept                   = default;

    // Attach fallback resolvers (chainable)
    BoundClass& Or(const char* assemblyName, const char* ns, const char* className);
    BoundClass& Or(const char* nsOrAssembly, const char* classNameOrFullName);
    BoundClass& Or(ResolveChain<Il2CppClass*> chain);

    template <typename Fn,
              typename = std::enable_if_t<
                  !std::is_same_v<std::decay_t<Fn>, ResolveChain<Il2CppClass*>> &&
                  !std::is_convertible_v<Fn, const char*> &&
                  std::is_invocable_v<std::decay_t<Fn>&>>>
    BoundClass& Or(Fn&& resolver) {
        AddFallback(Detail::MakeClassResolver(std::forward<Fn>(resolver)));
        return *this;
    }

    [[nodiscard]] BindState State() const noexcept {
        return static_cast<BindState>(state_.load(std::memory_order_acquire));
    }

    [[nodiscard]] Il2CppClass* Raw() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == static_cast<uint8_t>(BindState::Resolved)) {
            return cached_.load(std::memory_order_relaxed);
        }
        if (st == static_cast<uint8_t>(BindState::Failed)) {
            return nullptr;
        }
        return ResolveSlow();
    }

    [[nodiscard]] bool Valid() const noexcept { return Raw() != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    void Reset() noexcept;

    // Diagnostic metadata hints (used by BindingSet / BindingHealthReport)
    [[nodiscard]] const char* HintAssembly() const noexcept { return hintAssembly_; }
    [[nodiscard]] const char* HintNamespace() const noexcept { return hintNamespace_; }
    [[nodiscard]] const char* HintName() const noexcept { return hintName_; }
    [[nodiscard]] bool IsTwoArgHint() const noexcept { return twoArgMode_; }

private:
    friend struct Detail::ProfileBindingAccess;

    static void ResetFromNode(void* self) noexcept;
    void AddFallback(Detail::TinyResolver<Il2CppClass*> resolver);
    void AppendFallbacks(ResolveChain<Il2CppClass*> chain);
    Il2CppClass* ResolveSlow() const noexcept;

    Detail::TinyResolver<Il2CppClass*>                              resolver_{};
    std::unique_ptr<std::vector<Detail::TinyResolver<Il2CppClass*>>> fallbacks_{};
    const char*                                                     hintAssembly_  = nullptr;
    const char*                                                     hintNamespace_ = nullptr;
    const char*                                                     hintName_      = nullptr;
    bool                                                            twoArgMode_    = false;
    mutable std::atomic<Il2CppClass*>                               cached_{nullptr};
    mutable std::atomic<uint8_t>                                    state_{static_cast<uint8_t>(BindState::Unresolved)};
    mutable Detail::BindingNode                                     node_{&BoundClass::ResetFromNode, this};
};

// -----------------------------------------------------------------------------
// Detail::BoundFieldBase: Non-template base for BoundField<T>
// -----------------------------------------------------------------------------
namespace Detail {

class BoundFieldBase {
public:
    static constexpr size_t kUnresolved = static_cast<size_t>(-1);

    BoundFieldBase() noexcept = default;
    BoundFieldBase(const BoundClass& owner, const char* fieldName) noexcept
        : hintOwner_(&owner), hintName_(fieldName) {}

    BoundFieldBase(const BoundFieldBase&)            = delete;
    BoundFieldBase& operator=(const BoundFieldBase&) = delete;
    BoundFieldBase(BoundFieldBase&&)                 = delete;
    BoundFieldBase& operator=(BoundFieldBase&&)      = delete;
    ~BoundFieldBase() noexcept                       = default;

    [[nodiscard]] BindState State() const noexcept {
        return static_cast<BindState>(state_.load(std::memory_order_acquire));
    }

    [[nodiscard]] FieldInfo* Raw() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == static_cast<uint8_t>(BindState::Resolved)) {
            return field_.load(std::memory_order_relaxed);
        }
        if (st == static_cast<uint8_t>(BindState::Failed)) {
            return nullptr;
        }
        return ResolveSlow();
    }

    [[nodiscard]] size_t Offset() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == static_cast<uint8_t>(BindState::Resolved)) {
            return offset_.load(std::memory_order_relaxed);
        }
        if (st == static_cast<uint8_t>(BindState::Failed)) {
            return kUnresolved;
        }
        (void)ResolveSlow();
        return offset_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool IsStatic() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == static_cast<uint8_t>(BindState::Resolved)) {
            return isStatic_.load(std::memory_order_relaxed);
        }
        if (st == static_cast<uint8_t>(BindState::Failed)) {
            return false;
        }
        (void)ResolveSlow();
        return isStatic_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool Valid() const noexcept { return Raw() != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    void Reset() noexcept;

    void AddFallback(TinyResolver<FieldInfo*> resolver);
    void AppendFallbacks(ResolveChain<FieldInfo*> chain);

    [[nodiscard]] const BoundClass* HintOwner() const noexcept { return hintOwner_; }
    [[nodiscard]] const char* HintName() const noexcept { return hintName_; }

protected:
    void SetPrimaryResolver(TinyResolver<FieldInfo*> resolver) noexcept {
        resolver_ = std::move(resolver);
    }
    void SetOwnerHint(const BoundClass* owner) noexcept {
        hintOwner_ = owner;
    }

private:
    friend struct ProfileBindingAccess;

    static void ResetFromNode(void* self) noexcept;
    FieldInfo* ResolveSlow() const noexcept;

    TinyResolver<FieldInfo*>                               resolver_{};
    std::unique_ptr<std::vector<TinyResolver<FieldInfo*>>> fallbacks_{};
    const BoundClass*                                      hintOwner_ = nullptr;
    const char*                                            hintName_  = nullptr;
    mutable std::atomic<FieldInfo*>                        field_{nullptr};
    mutable std::atomic<size_t>                            offset_{kUnresolved};
    mutable std::atomic<bool>                              isStatic_{false};
    mutable std::atomic<uint8_t>                           state_{static_cast<uint8_t>(BindState::Unresolved)};
    mutable BindingNode                                    node_{&BoundFieldBase::ResetFromNode, this};
};

// -----------------------------------------------------------------------------
// Detail::BoundMethodBase: Non-template base for BoundMethod<Ret(Args...)>
// -----------------------------------------------------------------------------
class BoundMethodBase {
public:
    BoundMethodBase() noexcept = default;
    BoundMethodBase(const BoundClass& owner, const char* methodName, int argCount) noexcept
        : hintOwner_(&owner), hintName_(methodName), hintArgCount_(argCount) {}

    BoundMethodBase(const BoundMethodBase&)            = delete;
    BoundMethodBase& operator=(const BoundMethodBase&) = delete;
    BoundMethodBase(BoundMethodBase&&)                 = delete;
    BoundMethodBase& operator=(BoundMethodBase&&)      = delete;
    ~BoundMethodBase() noexcept                        = default;

    [[nodiscard]] BindState State() const noexcept {
        return static_cast<BindState>(state_.load(std::memory_order_acquire));
    }

    [[nodiscard]] const MethodInfo* Raw() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == static_cast<uint8_t>(BindState::Resolved)) {
            return method_.load(std::memory_order_relaxed);
        }
        if (st == static_cast<uint8_t>(BindState::Failed)) {
            return nullptr;
        }
        return ResolveSlow();
    }

    [[nodiscard]] bool Valid() const noexcept { return Raw() != nullptr; }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    void Reset() noexcept;

    void AddFallback(TinyResolver<const MethodInfo*> resolver);
    void AppendFallbacks(ResolveChain<const MethodInfo*> chain);

    [[nodiscard]] const BoundClass* HintOwner() const noexcept { return hintOwner_; }
    [[nodiscard]] const char* HintName() const noexcept { return hintName_; }
    [[nodiscard]] int HintArgCount() const noexcept { return hintArgCount_; }

protected:
    void SetPrimaryResolver(TinyResolver<const MethodInfo*> resolver) noexcept {
        resolver_ = std::move(resolver);
    }
    void SetOwnerHint(const BoundClass* owner) noexcept {
        hintOwner_ = owner;
    }

private:
    friend struct ProfileBindingAccess;

    static void ResetFromNode(void* self) noexcept;
    const MethodInfo* ResolveSlow() const noexcept;

    TinyResolver<const MethodInfo*>                               resolver_{};
    std::unique_ptr<std::vector<TinyResolver<const MethodInfo*>>> fallbacks_{};
    const BoundClass*                                             hintOwner_    = nullptr;
    const char*                                                   hintName_     = nullptr;
    int                                                           hintArgCount_ = -1;
    mutable std::atomic<const MethodInfo*>                        method_{nullptr};
    mutable std::atomic<uint8_t>                                  state_{static_cast<uint8_t>(BindState::Unresolved)};
    mutable BindingNode                                           node_{&BoundMethodBase::ResetFromNode, this};
};

} // namespace Detail

// Inline definitions of ResolveChain::ThenField / ThenMethod now that BoundClass is complete
template <typename PtrT>
template <typename P, typename>
inline ResolveChain<PtrT>& ResolveChain<PtrT>::ThenField(const BoundClass& owner, const char* fieldName) {
    steps_.emplace_back([&owner, fieldName]() noexcept -> FieldInfo* {
        return Detail::FindFieldOnClass(owner.Raw(), fieldName);
    });
    return *this;
}

template <typename PtrT>
template <typename P, typename>
inline ResolveChain<PtrT>& ResolveChain<PtrT>::ThenMethod(const BoundClass& owner,
                                                          const char* methodName,
                                                          int argCount) {
    steps_.emplace_back([&owner, methodName, argCount]() noexcept -> const MethodInfo* {
        return Detail::FindMethodOnClass(owner.Raw(), methodName, argCount);
    });
    return *this;
}

// -----------------------------------------------------------------------------
// BoundField<T>: 3-State Atomic Lazily-Resolved Field Offset & Accessor
// -----------------------------------------------------------------------------
template <typename T>
class BoundField : public Detail::BoundFieldBase {
public:
    using Detail::BoundFieldBase::kUnresolved;

    BoundField() noexcept = default;

    BoundField(const BoundClass& owner, const char* fieldName) noexcept
        : Detail::BoundFieldBase(owner, fieldName) {}

    explicit BoundField(ResolveChain<FieldInfo*> chain) {
        AppendFallbacks(std::move(chain));
    }

    template <typename Fn,
              typename = std::enable_if_t<
                  !std::is_same_v<std::decay_t<Fn>, BoundField> &&
                  !std::is_same_v<std::decay_t<Fn>, ResolveChain<FieldInfo*>> &&
                  std::is_invocable_v<std::decay_t<Fn>&>>>
    explicit BoundField(Fn&& resolver) {
        SetPrimaryResolver(Detail::MakeFieldResolver(std::forward<Fn>(resolver)));
    }

    template <typename Fn,
              typename Decayed = std::decay_t<Fn>,
              typename = std::enable_if_t<
                  !std::is_convertible_v<Fn, const char*> &&
                  (std::is_invocable_v<Decayed&, Il2CppClass*> ||
                   std::is_invocable_v<Decayed&, const BoundClass&> ||
                   std::is_invocable_v<Decayed&>)>>
    BoundField(const BoundClass& owner, Fn&& resolver) {
        SetOwnerHint(&owner);
        if constexpr (std::is_invocable_v<Decayed&, Il2CppClass*>) {
            SetPrimaryResolver(Detail::TinyResolver<FieldInfo*>(
                [ownerPtr = &owner, f = std::forward<Fn>(resolver)]() mutable -> FieldInfo* {
                    Il2CppClass* k = ownerPtr ? ownerPtr->Raw() : nullptr;
                    return k ? Detail::UnwrapField(f(k)) : nullptr;
                }));
        } else if constexpr (std::is_invocable_v<Decayed&, const BoundClass&>) {
            SetPrimaryResolver(Detail::TinyResolver<FieldInfo*>(
                [ownerPtr = &owner, f = std::forward<Fn>(resolver)]() mutable -> FieldInfo* {
                    return ownerPtr ? Detail::UnwrapField(f(*ownerPtr)) : nullptr;
                }));
        } else {
            SetPrimaryResolver(Detail::MakeFieldResolver(std::forward<Fn>(resolver)));
        }
    }

    BoundField& Or(const char* altFieldName) {
        const BoundClass* ownerPtr = HintOwner();
        AddFallback(Detail::TinyResolver<FieldInfo*>([ownerPtr, altFieldName]() noexcept -> FieldInfo* {
            return ownerPtr ? Detail::FindFieldOnClass(ownerPtr->Raw(), altFieldName) : nullptr;
        }));
        return *this;
    }

    BoundField& Or(const BoundClass& altOwner, const char* altFieldName) {
        AddFallback(Detail::TinyResolver<FieldInfo*>([&altOwner, altFieldName]() noexcept -> FieldInfo* {
            return Detail::FindFieldOnClass(altOwner.Raw(), altFieldName);
        }));
        return *this;
    }

    BoundField& Or(ResolveChain<FieldInfo*> chain) {
        AppendFallbacks(std::move(chain));
        return *this;
    }

    template <typename Fn,
              typename = std::enable_if_t<
                  !std::is_same_v<std::decay_t<Fn>, ResolveChain<FieldInfo*>> &&
                  !std::is_convertible_v<Fn, const char*> &&
                  std::is_invocable_v<std::decay_t<Fn>&>>>
    BoundField& Or(Fn&& resolver) {
        AddFallback(Detail::MakeFieldResolver(std::forward<Fn>(resolver)));
        return *this;
    }

    [[nodiscard]] T* Ptr(void* instance) const noexcept {
        if (!instance) return nullptr;
        if (IsStatic()) {
            SX_LOG_ERROR("BoundField", "Ptr() called on static field; use GetStatic()/SetStatic() instead.");
            return nullptr;
        }
        const size_t off = Offset();
        if (off == kUnresolved) return nullptr;
        return reinterpret_cast<T*>(static_cast<uint8_t*>(instance) + off);
    }

    [[nodiscard]] const T* Ptr(const void* instance) const noexcept {
        if (!instance) return nullptr;
        if (IsStatic()) {
            SX_LOG_ERROR("BoundField", "Ptr() called on static field; use GetStatic()/SetStatic() instead.");
            return nullptr;
        }
        const size_t off = Offset();
        if (off == kUnresolved) return nullptr;
        return reinterpret_cast<const T*>(static_cast<const uint8_t*>(instance) + off);
    }

    template <ManagedHandle H>
    [[nodiscard]] T* Ptr(const H& instance) const noexcept {
        return Ptr(static_cast<void*>(Detail::ToRawHandle(instance)));
    }

    template <typename Obj>
    [[nodiscard]] T Get(const Obj& instance) const
        noexcept(!std::is_same_v<std::remove_cvref_t<T>, std::string>) {
        if (IsStatic()) {
            SX_LOG_ERROR("BoundField", "Get() called on static field; use GetStatic() instead.");
            return T{};
        }
        Il2CppObject* obj = Detail::UnwrapObject(instance);
        if (!obj) return T{};
        const size_t off = Offset();
        if (off == kUnresolved) return T{};

        const uint8_t* addr = reinterpret_cast<const uint8_t*>(obj) + off;
        using Decayed = std::decay_t<T>;
        if constexpr (ManagedHandle<Decayed>) {
            void* rawPtr = nullptr;
            std::memcpy(&rawPtr, addr, sizeof(void*));
            return Detail::FromRawHandle<Decayed>(rawPtr);
        } else if constexpr (std::is_same_v<Decayed, std::string>) {
            Il2CppString* rawStr = nullptr;
            std::memcpy(&rawStr, addr, sizeof(void*));
            return Detail::ManagedStringToUtf8(rawStr);
        } else {
            T value{};
            std::memcpy(&value, addr, sizeof(T));
            return value;
        }
    }

    template <typename Obj>
    bool Set(const Obj& instance, const T& value) const noexcept {
        if (IsStatic()) {
            SX_LOG_ERROR("BoundField", "Set() called on static field; use SetStatic() instead.");
            return false;
        }
        Il2CppObject* obj = Detail::UnwrapObject(instance);
        if (!obj) return false;
        const size_t off = Offset();
        if (off == kUnresolved) return false;

        uint8_t* addr = reinterpret_cast<uint8_t*>(obj) + off;
        using Decayed = std::decay_t<T>;
        if constexpr (ManagedHandle<Decayed>) {
            GcWriteField(obj, reinterpret_cast<void**>(addr), Detail::ToRawHandle(value));
        } else if constexpr (Detail::IsGcSmartHandleV<Decayed>) {
            GcWriteField(obj, reinterpret_cast<void**>(addr), reinterpret_cast<void*>(value.Get()));
        } else if constexpr (std::is_same_v<Decayed, std::nullptr_t>) {
            GcWriteField(obj, reinterpret_cast<void**>(addr), nullptr);
        } else if constexpr (std::is_same_v<Decayed, const char*> || std::is_same_v<Decayed, char*>) {
            const char* cstr = value;
            Il2CppString* str = cstr ? Detail::AllocManagedString(cstr, std::strlen(cstr)) : nullptr;
            GcWriteField(obj, reinterpret_cast<void**>(addr), str);
        } else if constexpr (std::is_same_v<Decayed, std::string_view> ||
                             std::is_same_v<Decayed, std::string>) {
            Il2CppString* str = Detail::AllocManagedString(value.data(), value.size());
            GcWriteField(obj, reinterpret_cast<void**>(addr), str);
        } else if constexpr (std::is_pointer_v<Decayed>) {
            GcWriteField(obj,
                         reinterpret_cast<void**>(addr),
                         reinterpret_cast<void*>(
                             const_cast<std::remove_const_t<std::remove_pointer_t<Decayed>>*>(value)));
        } else {
            std::memcpy(addr, &value, sizeof(T));
        }
        return true;
    }

    template <typename U = T>
    [[nodiscard]] U GetStatic() const
        noexcept(!std::is_same_v<std::remove_cvref_t<U>, std::string>) {
        FieldInfo* f = Raw();
        if (!f) return U{};

        using Decayed = std::decay_t<U>;
        if constexpr (ManagedHandle<Decayed>) {
            void* out = nullptr;
            if (!Detail::BindingFieldStaticGetRaw(f, &out)) return U{};
            return Detail::FromRawHandle<Decayed>(out);
        } else if constexpr (std::is_same_v<Decayed, std::string>) {
            Il2CppString* out = nullptr;
            if (!Detail::BindingFieldStaticGetRaw(f, &out)) return {};
            return Detail::ManagedStringToUtf8(out);
        } else {
            U out{};
            if (!Detail::BindingFieldStaticGetRaw(f, &out)) return U{};
            return out;
        }
    }

    template <typename U = T>
    bool SetStatic(const U& value) const noexcept {
        FieldInfo* f = Raw();
        if (!f) return false;

        using Decayed = std::decay_t<U>;
        if constexpr (ManagedHandle<Decayed>) {
            void* rawVal = Detail::ToRawHandle(value);
            return Detail::BindingFieldStaticSetRaw(f, &rawVal);
        } else if constexpr (Detail::IsGcSmartHandleV<Decayed>) {
            void* rawVal = reinterpret_cast<void*>(value.Get());
            return Detail::BindingFieldStaticSetRaw(f, &rawVal);
        } else if constexpr (std::is_same_v<Decayed, std::nullptr_t>) {
            void* rawVal = nullptr;
            return Detail::BindingFieldStaticSetRaw(f, &rawVal);
        } else if constexpr (std::is_same_v<Decayed, const char*> || std::is_same_v<Decayed, char*>) {
            const char* cstr = value;
            Il2CppString* rawStr = cstr ? Detail::AllocManagedString(cstr, std::strlen(cstr)) : nullptr;
            return Detail::BindingFieldStaticSetRaw(f, &rawStr);
        } else if constexpr (std::is_same_v<Decayed, std::string_view> ||
                             std::is_same_v<Decayed, std::string>) {
            Il2CppString* rawStr = Detail::AllocManagedString(value.data(), value.size());
            return Detail::BindingFieldStaticSetRaw(f, &rawStr);
        } else {
            U copy = value;
            return Detail::BindingFieldStaticSetRaw(f, &copy);
        }
    }
};

// -----------------------------------------------------------------------------
// BoundMethod<Ret(Args...)>: Dual-Path 3-State Atomic Method Handle
//   - Direct path (CallDirect / CallDirectStatic / CallVirtual): zero GC boxing!
//   - Managed path (TryInvoke / TryInvokeStatic / Invoke / InvokeEx / InvokeStatic):
//     full managed exception capture via il2cpp_runtime_invoke!
// -----------------------------------------------------------------------------
template <typename Signature>
class BoundMethod;

template <typename Ret, typename... Args>
class BoundMethod<Ret(Args...)> : public Detail::BoundMethodBase {
public:
    BoundMethod() noexcept = default;

    BoundMethod(const BoundClass& owner,
                const char* methodName,
                int argCount = static_cast<int>(sizeof...(Args))) noexcept
        : Detail::BoundMethodBase(owner, methodName, argCount) {}

    explicit BoundMethod(ResolveChain<const MethodInfo*> chain) {
        AppendFallbacks(std::move(chain));
    }

    template <typename Fn,
              typename = std::enable_if_t<
                  !std::is_same_v<std::decay_t<Fn>, BoundMethod> &&
                  !std::is_same_v<std::decay_t<Fn>, ResolveChain<const MethodInfo*>> &&
                  std::is_invocable_v<std::decay_t<Fn>&>>>
    explicit BoundMethod(Fn&& resolver) {
        SetPrimaryResolver(Detail::MakeMethodResolver(std::forward<Fn>(resolver)));
    }

    template <typename Fn,
              typename Decayed = std::decay_t<Fn>,
              typename = std::enable_if_t<
                  !std::is_convertible_v<Fn, const char*> &&
                  (std::is_invocable_v<Decayed&, Il2CppClass*> ||
                   std::is_invocable_v<Decayed&, const BoundClass&> ||
                   std::is_invocable_v<Decayed&>)>>
    BoundMethod(const BoundClass& owner, Fn&& resolver) {
        SetOwnerHint(&owner);
        if constexpr (std::is_invocable_v<Decayed&, Il2CppClass*>) {
            SetPrimaryResolver(Detail::TinyResolver<const MethodInfo*>(
                [ownerPtr = &owner, f = std::forward<Fn>(resolver)]() mutable -> const MethodInfo* {
                    Il2CppClass* k = ownerPtr ? ownerPtr->Raw() : nullptr;
                    return k ? Detail::UnwrapMethod(f(k)) : nullptr;
                }));
        } else if constexpr (std::is_invocable_v<Decayed&, const BoundClass&>) {
            SetPrimaryResolver(Detail::TinyResolver<const MethodInfo*>(
                [ownerPtr = &owner, f = std::forward<Fn>(resolver)]() mutable -> const MethodInfo* {
                    return ownerPtr ? Detail::UnwrapMethod(f(*ownerPtr)) : nullptr;
                }));
        } else {
            SetPrimaryResolver(Detail::MakeMethodResolver(std::forward<Fn>(resolver)));
        }
    }

    BoundMethod& Or(const char* altMethodName, int argCount = static_cast<int>(sizeof...(Args))) {
        const BoundClass* ownerPtr = HintOwner();
        AddFallback(Detail::TinyResolver<const MethodInfo*>(
            [ownerPtr, altMethodName, argCount]() noexcept -> const MethodInfo* {
                return ownerPtr ? Detail::FindMethodOnClass(ownerPtr->Raw(), altMethodName, argCount) : nullptr;
            }));
        return *this;
    }

    BoundMethod& Or(const BoundClass& altOwner,
                    const char* altMethodName,
                    int argCount = static_cast<int>(sizeof...(Args))) {
        AddFallback(Detail::TinyResolver<const MethodInfo*>(
            [&altOwner, altMethodName, argCount]() noexcept -> const MethodInfo* {
                return Detail::FindMethodOnClass(altOwner.Raw(), altMethodName, argCount);
            }));
        return *this;
    }

    BoundMethod& Or(ResolveChain<const MethodInfo*> chain) {
        AppendFallbacks(std::move(chain));
        return *this;
    }

    template <typename Fn,
              typename = std::enable_if_t<
                  !std::is_same_v<std::decay_t<Fn>, ResolveChain<const MethodInfo*>> &&
                  !std::is_convertible_v<Fn, const char*> &&
                  std::is_invocable_v<std::decay_t<Fn>&>>>
    BoundMethod& Or(Fn&& resolver) {
        AddFallback(Detail::MakeMethodResolver(std::forward<Fn>(resolver)));
        return *this;
    }

    // -------------------------------------------------------------------------
    // Managed Path: il2cpp_runtime_invoke with full exception capture
    // -------------------------------------------------------------------------
    template <typename Obj>
    [[nodiscard]] InvokeResult<Ret> TryInvoke(const Obj& instance, Args... args) const {
        const MethodInfo* m = Raw();
        if (!m) {
            return InvokeResult<Ret>::Failure();
        }

        void* instPtr = Detail::UnwrapObject(instance);
        Il2CppException* exc = nullptr;
        Il2CppObject* resultObj = nullptr;
        bool invoked = false;

        if constexpr (sizeof...(Args) == 0) {
            resultObj = Detail::BindingRuntimeInvokeRaw(m, instPtr, nullptr, &exc, invoked);
        } else {
            constexpr size_t kStrCount =
                (size_t{0} + ... + (Detail::IsStringLikeArgV<Args> ? size_t{1} : size_t{0}));
            Detail::MarshalScope<kStrCount> scope;
            (void)scope;
            void* params[sizeof...(Args)] = { Detail::MarshalRuntimeArg(args, scope)... };
            resultObj = Detail::BindingRuntimeInvokeRaw(m, instPtr, params, &exc, invoked);
        }

        if (!invoked) {
            return InvokeResult<Ret>::Failure();
        }
        if (exc != nullptr) {
            return InvokeResult<Ret>::Failure(Sx::Exception(exc));
        }

        using DecayedR = std::remove_cvref_t<Ret>;
        if constexpr (std::is_void_v<DecayedR>) {
            return InvokeResult<void>::Success();
        } else if constexpr (ManagedHandle<DecayedR> ||
                             std::is_same_v<DecayedR, std::string> ||
                             std::is_pointer_v<DecayedR>) {
            return InvokeResult<Ret>::Success(Detail::UnwrapRuntimeReturn<Ret>(resultObj));
        } else {
            if (!resultObj) {
                return InvokeResult<Ret>::Success(Ret{});
            }
            void* unboxed = Detail::BindingUnboxRaw(resultObj);
            if (!unboxed) {
                return InvokeResult<Ret>::Failure();
            }
            Ret value{};
            std::memcpy(&value, unboxed, sizeof(Ret));
            return InvokeResult<Ret>::Success(std::move(value));
        }
    }

    [[nodiscard]] InvokeResult<Ret> TryInvokeStatic(Args... args) const {
        return TryInvoke(nullptr, std::forward<Args>(args)...);
    }

    template <typename Obj>
    Ret InvokeEx(const Obj& instance, Il2CppException** outException, Args... args) const
        noexcept(!std::is_same_v<std::remove_cvref_t<Ret>, std::string>) {
        if (outException) *outException = nullptr;
        const MethodInfo* m = Raw();
        if (!m) {
            if constexpr (!std::is_void_v<Ret>) {
                return Ret{};
            } else {
                return;
            }
        }

        void* instPtr = Detail::UnwrapObject(instance);
        Il2CppException* exc = nullptr;
        Il2CppObject* resultObj = nullptr;
        bool invoked = false;

        if constexpr (sizeof...(Args) == 0) {
            resultObj = Detail::BindingRuntimeInvokeRaw(m, instPtr, nullptr, &exc, invoked);
        } else {
            constexpr size_t kStrCount =
                (size_t{0} + ... + (Detail::IsStringLikeArgV<Args> ? size_t{1} : size_t{0}));
            Detail::MarshalScope<kStrCount> scope;
            (void)scope;
            void* params[sizeof...(Args)] = { Detail::MarshalRuntimeArg(args, scope)... };
            resultObj = Detail::BindingRuntimeInvokeRaw(m, instPtr, params, &exc, invoked);
        }

        if (outException) *outException = exc;
        if (!invoked || exc != nullptr) {
            if constexpr (!std::is_void_v<Ret>) {
                return Ret{};
            } else {
                return;
            }
        }

        if constexpr (std::is_void_v<Ret>) {
            return;
        } else {
            return Detail::UnwrapRuntimeReturn<Ret>(resultObj);
        }
    }

    template <typename Obj>
    Ret Invoke(const Obj& instance, Args... args) const
        noexcept(!std::is_same_v<std::remove_cvref_t<Ret>, std::string>) {
        return InvokeEx(instance, nullptr, std::forward<Args>(args)...);
    }

    Ret InvokeStatic(Args... args) const
        noexcept(!std::is_same_v<std::remove_cvref_t<Ret>, std::string>) {
        return InvokeEx(nullptr, nullptr, std::forward<Args>(args)...);
    }

    // -------------------------------------------------------------------------
    // Direct Native Path: Zero GC Boxing via MethodInfo::methodPointer
    // -------------------------------------------------------------------------
    template <typename Obj>
    Ret CallDirect(const Obj& instance, Args... args) const
        noexcept(!std::is_same_v<std::remove_cvref_t<Ret>, std::string>) {
        const MethodInfo* m = Raw();
        if (!m) {
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }
        Il2CppMethodPointer ptr = *reinterpret_cast<const Il2CppMethodPointer*>(m);
        if (!ptr) {
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }

        constexpr size_t kStrCount =
            (size_t{0} + ... + (Detail::IsStringLikeArgV<Args> ? size_t{1} : size_t{0}));
        Detail::MarshalScope<kStrCount> scope;
        (void)scope;
        using NativeRet = Detail::DirectReturnTypeT<Ret>;
        using Fn = NativeRet (*)(void*,
                                 decltype(Detail::MarshalDirectArg(std::forward<Args>(args), scope))...,
                                 const MethodInfo*);
        auto fn = reinterpret_cast<Fn>(ptr);
        void* instPtr = Detail::UnwrapObject(instance);
        if constexpr (std::is_void_v<Ret>) {
            fn(instPtr, Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., m);
            return;
        } else {
            return Detail::UnwrapDirectReturn<Ret>(
                fn(instPtr, Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., m));
        }
    }

    Ret CallDirectStatic(Args... args) const
        noexcept(!std::is_same_v<std::remove_cvref_t<Ret>, std::string>) {
        const MethodInfo* m = Raw();
        if (!m) {
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }
        Il2CppMethodPointer ptr = *reinterpret_cast<const Il2CppMethodPointer*>(m);
        if (!ptr) {
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }

        constexpr size_t kStrCount =
            (size_t{0} + ... + (Detail::IsStringLikeArgV<Args> ? size_t{1} : size_t{0}));
        Detail::MarshalScope<kStrCount> scope;
        (void)scope;
        using NativeRet = Detail::DirectReturnTypeT<Ret>;

        if (Layout().staticMethodHasDummyThis) {
            using Fn = NativeRet (*)(void*,
                                     decltype(Detail::MarshalDirectArg(std::forward<Args>(args), scope))...,
                                     const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(ptr);
            if constexpr (std::is_void_v<Ret>) {
                fn(nullptr, Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., m);
                return;
            } else {
                return Detail::UnwrapDirectReturn<Ret>(
                    fn(nullptr, Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., m));
            }
        } else {
            using Fn = NativeRet (*)(decltype(Detail::MarshalDirectArg(std::forward<Args>(args), scope))...,
                                     const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(ptr);
            if constexpr (std::is_void_v<Ret>) {
                fn(Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., m);
                return;
            } else {
                return Detail::UnwrapDirectReturn<Ret>(
                    fn(Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., m));
            }
        }
    }

    // Virtual dispatch via il2cpp_object_get_virtual_method -> direct native call (zero boxing)
    template <typename Obj>
    Ret CallVirtual(const Obj& instance, Args... args) const
        noexcept(!std::is_same_v<std::remove_cvref_t<Ret>, std::string>) {
        const MethodInfo* baseMethod = Raw();
        Il2CppObject* instPtr = Detail::UnwrapObject(instance);
        if (!baseMethod || !instPtr) {
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }

        const MethodInfo* resolved = Detail::BindingResolveVirtualMethod(instPtr, baseMethod);
        if (!resolved) resolved = baseMethod;

        Il2CppMethodPointer ptr = *reinterpret_cast<const Il2CppMethodPointer*>(resolved);
        if (!ptr) {
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }

        constexpr size_t kStrCount =
            (size_t{0} + ... + (Detail::IsStringLikeArgV<Args> ? size_t{1} : size_t{0}));
        Detail::MarshalScope<kStrCount> scope;
        (void)scope;
        using NativeRet = Detail::DirectReturnTypeT<Ret>;
        using Fn = NativeRet (*)(void*,
                                 decltype(Detail::MarshalDirectArg(std::forward<Args>(args), scope))...,
                                 const MethodInfo*);
        auto fn = reinterpret_cast<Fn>(ptr);
        if constexpr (std::is_void_v<Ret>) {
            fn(instPtr, Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., resolved);
            return;
        } else {
            return Detail::UnwrapDirectReturn<Ret>(
                fn(instPtr, Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., resolved));
        }
    }
};

// -----------------------------------------------------------------------------
// BindingSet & BindingHealthReport: Patch-Day Diagnostics & Bind-Time ABI Checks
// -----------------------------------------------------------------------------
enum class BindingKind : uint8_t {
    Class  = 0,
    Field  = 1,
    Method = 2,
};

enum class ExpectedStatic : uint8_t {
    Any      = 0,
    Instance = 1,
    Static   = 2,
};

struct BindingFailure {
    BindingKind              kind = BindingKind::Class;
    std::string              label;
    std::string              reason;
    std::vector<std::string> candidates; // top-3 closest candidate classes/fields/methods
};

struct BindingHealthReport {
    size_t                      total    = 0;
    size_t                      resolved = 0;
    size_t                      failed   = 0;
    std::vector<BindingFailure> failures;

    [[nodiscard]] bool AllOk() const noexcept { return failed == 0; }
    [[nodiscard]] explicit operator bool() const noexcept { return AllOk(); }
    [[nodiscard]] std::string Format() const;
};

class BindingSet {
public:
    BindingSet() = default;

    // Register BoundClass
    BindingSet& Add(BoundClass& binding, std::string_view label = {});
    BindingSet& Add(BoundClass& binding, std::string_view label, ResolveChain<Il2CppClass*> fallbacks);

    // Register BoundField<T>
    template <typename T>
    BindingSet& Add(BoundField<T>& binding,
                    std::string_view label = {},
                    ExpectedStatic expectedStatic = ExpectedStatic::Any) {
        Entry e{};
        e.kind             = BindingKind::Field;
        e.label            = label.empty() ? DefaultFieldLabel(binding) : std::string(label);
        e.fieldBinding     = &binding;
        e.expectedStatic   = expectedStatic;
        e.returnOrFieldAbi = Detail::DescribeCppType<T>();
        entries_.push_back(std::move(e));
        return *this;
    }

    template <typename T>
    BindingSet& Add(BoundField<T>& binding,
                    std::string_view label,
                    ResolveChain<FieldInfo*> fallbacks,
                    ExpectedStatic expectedStatic = ExpectedStatic::Any) {
        binding.Or(std::move(fallbacks));
        return Add(binding, label, expectedStatic);
    }

    // Register BoundMethod<Ret(Args...)>
    template <typename Ret, typename... Args>
    BindingSet& Add(BoundMethod<Ret(Args...)>& binding,
                    std::string_view label = {},
                    ExpectedStatic expectedStatic = ExpectedStatic::Any) {
        Entry e{};
        e.kind             = BindingKind::Method;
        e.label            = label.empty() ? DefaultMethodLabel(binding) : std::string(label);
        e.methodBinding    = &binding;
        e.expectedStatic   = expectedStatic;
        e.returnOrFieldAbi = Detail::DescribeCppType<Ret>();
        e.expectedArgCount = sizeof...(Args);
        if constexpr (sizeof...(Args) > 0) {
            e.paramAbis = { Detail::DescribeCppType<Args>()... };
        }
        entries_.push_back(std::move(e));
        return *this;
    }

    template <typename Ret, typename... Args>
    BindingSet& Add(BoundMethod<Ret(Args...)>& binding,
                    std::string_view label,
                    ResolveChain<const MethodInfo*> fallbacks,
                    ExpectedStatic expectedStatic = ExpectedStatic::Any) {
        binding.Or(std::move(fallbacks));
        return Add(binding, label, expectedStatic);
    }

    // Resolve all registered bindings, verify bind-time ABI (sizeof / param-count / static),
    // and collect top-3 closest candidates for every failure.
    [[nodiscard]] BindingHealthReport ResolveAll() const;

    // Reset all registered bindings back to BindState::Unresolved.
    void ResetAll() noexcept;

    [[nodiscard]] size_t Size() const noexcept { return entries_.size(); }
    [[nodiscard]] bool Empty() const noexcept { return entries_.empty(); }
    void Clear() noexcept { entries_.clear(); }

private:
    friend struct Detail::ProfileBindingAccess;

    struct Entry {
        BindingKind                     kind             = BindingKind::Class;
        std::string                     label;
        BoundClass*                     classBinding     = nullptr;
        Detail::BoundFieldBase*         fieldBinding     = nullptr;
        Detail::BoundMethodBase*        methodBinding    = nullptr;
        ExpectedStatic                  expectedStatic   = ExpectedStatic::Any;
        Detail::CppTypeAbi              returnOrFieldAbi{};
        std::vector<Detail::CppTypeAbi> paramAbis;
        size_t                          expectedArgCount = 0;
    };

    static std::string DefaultFieldLabel(const Detail::BoundFieldBase& b);
    static std::string DefaultMethodLabel(const Detail::BoundMethodBase& b);

    std::vector<Entry> entries_;
};

} // namespace Sx
