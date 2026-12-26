#pragma once

#include "Class.hpp"
#include "Exception.hpp"
#include "Field.hpp"
#include "Image.hpp"
#include "Method.hpp"
#include "Object.hpp"
#include "Property.hpp"
#include "Query.hpp"
#include "../Core/DebugChecks.hpp"
#include "../Core/Exports.hpp"
#include "../Core/GcHandle.hpp"
#include "../Core/Log.hpp"
#include "../Core/Marshal.hpp"
#include "../Core/RuntimeLayout.hpp"
#include "../Core/Types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#define SX_MIRROR_TRY       SX_TRY
#define SX_MIRROR_CATCH_ALL SX_CATCH_ALL

namespace Sx {

// Forward declarations from Core/CacheRegistry.hpp & Core/Initializer.hpp
// (keeps Mirror.hpp free of <functional> & <mutex>).
using ShutdownHookFn = void (*)();
void RegisterShutdownHook(ShutdownHookFn fn) noexcept;
[[nodiscard]] bool IsInitialized() noexcept;

namespace Detail {

// -----------------------------------------------------------------------------
// Intrusive Auto-Reset Registry for Mirror Metadata Caches
// - Hot path is 100% lock-free (single atomic load).
// - Cold path registers each cache node once and resets all nodes on Sx::Shutdown().
// - Doubly-linked unlink on destruction prevents stack/heap UAF and teardown fiascos.
// -----------------------------------------------------------------------------
struct MirrorCacheNode {
    using ResetFn = void (*)(void*) noexcept;

    ResetFn           resetFn = nullptr;
    void*             owner   = nullptr;
    MirrorCacheNode*  prev    = nullptr;
    MirrorCacheNode*  next    = nullptr;
    std::atomic<bool> linked{false};
};

struct MirrorSpinLock {
    std::atomic_flag flag{};

    void Lock() noexcept {
        while (flag.test_and_set(std::memory_order_acquire)) {
            while (flag.test(std::memory_order_relaxed)) {
                // Spin-wait on cold metadata registration/teardown only
            }
        }
    }

    void Unlock() noexcept {
        flag.clear(std::memory_order_release);
    }
};

struct MirrorSpinGuard {
    MirrorSpinLock& lock;

    explicit MirrorSpinGuard(MirrorSpinLock& l) noexcept : lock(l) { lock.Lock(); }
    ~MirrorSpinGuard() noexcept { lock.Unlock(); }

    MirrorSpinGuard(const MirrorSpinGuard&)            = delete;
    MirrorSpinGuard& operator=(const MirrorSpinGuard&) = delete;
};

class MirrorCacheRegistry {
public:
    static MirrorCacheRegistry& Instance() noexcept {
        static MirrorCacheRegistry registry;
        return registry;
    }

    ~MirrorCacheRegistry() noexcept {
        MirrorSpinGuard lock(lock_);
        destroyed_ = true;
        MirrorCacheNode* cur = head_;
        while (cur) {
            MirrorCacheNode* next = cur->next;
            cur->prev = nullptr;
            cur->next = nullptr;
            cur->linked.store(false, std::memory_order_release);
            cur = next;
        }
        head_ = nullptr;
        tail_ = nullptr;
    }

    void Register(MirrorCacheNode* node) noexcept {
        if (!node) return;
        if (node->linked.load(std::memory_order_acquire)) return;

        bool needShutdownHook = false;
        {
            MirrorSpinGuard lock(lock_);
            if (destroyed_ || node->linked.load(std::memory_order_relaxed)) return;

            node->prev = tail_;
            node->next = nullptr;
            if (tail_) {
                tail_->next = node;
            } else {
                head_ = node;
            }
            tail_ = node;
            node->linked.store(true, std::memory_order_release);

            if (!shutdownHookRegistered_) {
                shutdownHookRegistered_ = true;
                needShutdownHook = true;
            }
        }

        if (needShutdownHook) {
            ::Sx::RegisterShutdownHook(&OnShutdown);
        }
    }

    void Unregister(MirrorCacheNode* node) noexcept {
        if (!node) return;
        if (!node->linked.load(std::memory_order_acquire)) return;

        MirrorSpinGuard lock(lock_);
        if (destroyed_ || !node->linked.load(std::memory_order_relaxed)) return;

        if (node->prev) {
            node->prev->next = node->next;
        } else {
            head_ = node->next;
        }
        if (node->next) {
            node->next->prev = node->prev;
        } else {
            tail_ = node->prev;
        }
        node->prev = nullptr;
        node->next = nullptr;
        node->linked.store(false, std::memory_order_release);
    }

    void ResetAll() noexcept {
        MirrorSpinGuard lock(lock_);
        epoch_.fetch_add(1u, std::memory_order_acq_rel);
        for (MirrorCacheNode* cur = head_; cur != nullptr; cur = cur->next) {
            if (cur->resetFn) {
                cur->resetFn(cur->owner);
            }
        }
    }

    [[nodiscard]] uint64_t CurrentEpoch() const noexcept {
        return epoch_.load(std::memory_order_acquire);
    }

    template <typename Fn>
    bool CommitIfEpoch(uint64_t expectedEpoch, Fn&& publishFn) noexcept {
        MirrorSpinGuard lock(lock_);
        if (destroyed_ || !::Sx::IsInitialized() ||
            epoch_.load(std::memory_order_relaxed) != expectedEpoch) {
            return false;
        }
        publishFn();
        return true;
    }

private:
    MirrorCacheRegistry() noexcept = default;

    static void OnShutdown() {
        Instance().ResetAll();
    }

    MirrorSpinLock        lock_{};
    MirrorCacheNode*      head_                   = nullptr;
    MirrorCacheNode*      tail_                   = nullptr;
    std::atomic<uint64_t> epoch_{1u};
    bool                  shutdownHookRegistered_ = false;
    bool                  destroyed_              = false;
};

inline constexpr uint8_t kMirrorUnresolved = 0u;
inline constexpr uint8_t kMirrorResolved   = 1u;
inline constexpr uint8_t kMirrorFailed     = 2u;

[[nodiscard]] inline bool IsRuntimeReadyForMirror() noexcept {
    return ::Sx::IsInitialized() && GetExports().il2cpp_domain_get != nullptr;
}

template <typename RawPtrType>
[[nodiscard]] constexpr RawPtrType CastRawHandle(Il2CppObject* raw) noexcept {
    if constexpr (std::is_same_v<RawPtrType, Il2CppObject*>) {
        return raw;
    } else {
        return reinterpret_cast<RawPtrType>(raw);
    }
}

template <typename RawPtrType>
[[nodiscard]] constexpr Il2CppObject* ToIl2CppObjectRaw(RawPtrType raw) noexcept {
    if constexpr (std::is_same_v<RawPtrType, Il2CppObject*>) {
        return raw;
    } else {
        return reinterpret_cast<Il2CppObject*>(raw);
    }
}

// Self-contained ByRef (T&, ManagedHandle&, and std::string& out/ref writeback) direct-call argument stager.
// - Mutable ManagedHandle& (e.g. String&, Object&, PlayerMirror&): stages RawPtrType on stack,
//   passes RawPtrType* to native methodPointer, and writes back into caller's handle via Commit().
// - Mutable std::string&: stages temp Il2CppString* on stack, passes Il2CppString**, and writes back UTF-8 via Commit().
// - Non-handle lvalue references (e.g. int32_t&, Vector3&, const Vector3&): passes std::addressof(arg).
// - All other types: delegates to Core/Marshal.hpp's MarshalDirectArg.
template <typename DeclaredArg, size_t N, typename Enable = void>
struct MirrorDirectArgStage {
    using Decayed = std::decay_t<DeclaredArg>;
    static constexpr bool kIsValueByRef =
        std::is_lvalue_reference_v<DeclaredArg> &&
        !ManagedHandle<Decayed> &&
        !IsGcSmartHandleV<Decayed> &&
        !IsStringLikeArgV<DeclaredArg>;

    static auto MarshalImpl(DeclaredArg arg, MarshalScope<N>& storage) noexcept {
        if constexpr (kIsValueByRef) {
            (void)storage;
            return std::addressof(arg);
        } else {
            return MarshalDirectArg(std::forward<DeclaredArg>(arg), storage);
        }
    }

    using NativeArgT = decltype(MarshalImpl(std::declval<DeclaredArg>(), std::declval<MarshalScope<N>&>()));
    NativeArgT value;

    MirrorDirectArgStage(DeclaredArg arg, MarshalScope<N>& storage) noexcept
        : value(MarshalImpl(std::forward<DeclaredArg>(arg), storage)) {}

    [[nodiscard]] NativeArgT Get() noexcept { return value; }
    constexpr void Commit() noexcept {}
};

template <typename DeclaredArg, size_t N>
struct MirrorDirectArgStage<
    DeclaredArg,
    N,
    std::enable_if_t<std::is_lvalue_reference_v<DeclaredArg> &&
                     !std::is_const_v<std::remove_reference_t<DeclaredArg>> &&
                     ManagedHandle<std::decay_t<DeclaredArg>>>> {
    using HandleT = std::decay_t<DeclaredArg>;
    using RawPtrT = decltype(std::declval<const HandleT&>().Raw());

    HandleT* target  = nullptr;
    RawPtrT  rawSlot = nullptr;

    MirrorDirectArgStage(DeclaredArg arg, MarshalScope<N>&) noexcept
        : target(std::addressof(arg)), rawSlot(arg.Raw()) {}

    MirrorDirectArgStage(const MirrorDirectArgStage&)            = delete;
    MirrorDirectArgStage& operator=(const MirrorDirectArgStage&) = delete;

    MirrorDirectArgStage(MirrorDirectArgStage&& other) noexcept
        : target(std::exchange(other.target, nullptr)), rawSlot(other.rawSlot) {}

    MirrorDirectArgStage& operator=(MirrorDirectArgStage&&) = delete;

    [[nodiscard]] RawPtrT* Get() noexcept { return &rawSlot; }

    void Commit() noexcept {
        if (target) {
            using NonConstPointee = std::remove_const_t<std::remove_pointer_t<RawPtrT>>;
            *target = FromRawHandle<HandleT>(
                reinterpret_cast<void*>(const_cast<NonConstPointee*>(rawSlot)));
        }
    }
};

template <size_t N>
struct MirrorDirectArgStage<std::string&, N, void> {
    std::string*  target  = nullptr;
    Il2CppString* rawSlot = nullptr;

    MirrorDirectArgStage(std::string& arg, MarshalScope<N>& scope) noexcept
        : target(std::addressof(arg)),
          rawSlot(scope.AllocTempString(arg.data(), arg.size())) {}

    MirrorDirectArgStage(const MirrorDirectArgStage&)            = delete;
    MirrorDirectArgStage& operator=(const MirrorDirectArgStage&) = delete;

    MirrorDirectArgStage(MirrorDirectArgStage&& other) noexcept
        : target(std::exchange(other.target, nullptr)), rawSlot(other.rawSlot) {}

    MirrorDirectArgStage& operator=(MirrorDirectArgStage&&) = delete;

    [[nodiscard]] Il2CppString** Get() noexcept { return &rawSlot; }

    void Commit() {
        if (target) {
            *target = ManagedStringToUtf8(rawSlot);
        }
    }
};

template <typename Signature>
struct SignatureTag {};

template <typename Signature, typename... CallArgs>
struct IsMirrorCallable : std::false_type {};

template <typename Ret, typename... Params, typename... CallArgs>
struct IsMirrorCallable<Ret(Params...), CallArgs...>
    : std::bool_constant<sizeof...(Params) == sizeof...(CallArgs) &&
                         (std::is_convertible_v<CallArgs, Params> && ...)> {};

template <typename Signature, typename... CallArgs>
concept MirrorMethodCallable = IsMirrorCallable<Signature, CallArgs...>::value;

[[nodiscard]] inline Class ResolveClassByName(std::string_view imageName,
                                              std::string_view fullClassName) {
    if (fullClassName.empty()) return {};
    if (!imageName.empty()) {
        const Image img = Image::Find(imageName);
        return img.Valid() ? img.Class(fullClassName) : Class{};
    }
    for (const Image& img : Image::All()) {
        if (Class cls = img.Class(fullClassName); cls.Valid()) {
            return cls;
        }
    }
    return {};
}

[[nodiscard]] inline Class ResolveClassByQuery(std::string_view imageName,
                                               const ClassQuery& query) {
    if (!imageName.empty()) {
        const Image img = Image::Find(imageName);
        return img.Valid() ? img.FindClass(query) : Class{};
    }
    for (const Image& img : Image::All()) {
        if (Class cls = img.FindClass(query); cls.Valid()) {
            return cls;
        }
    }
    return {};
}

[[nodiscard]] inline Field ResolveFieldWithQuery(Class cls, const FieldQuery& query) {
    Class cur = cls;
    for (int depth = 0; cur.Valid() && depth < 64; ++depth) {
        if (Field f = cur.FindField(query); f.Valid()) {
            return f;
        }
        Class next = cur.Parent();
        if (!next.Valid() || next == cur) break;
        cur = next;
    }
    return {};
}

[[nodiscard]] inline Method ResolveMethodWithQuery(Class cls, const MethodQuery& query) {
    Class cur = cls;
    for (int depth = 0; cur.Valid() && depth < 64; ++depth) {
        if (Method m = cur.FindMethod(query); m.Valid()) {
            return m;
        }
        Class next = cur.Parent();
        if (!next.Valid() || next == cur) break;
        cur = next;
    }
    return {};
}

} // namespace Detail

// -----------------------------------------------------------------------------
// Mirror<Derived, Base>: Zero-overhead declarative C++20 class mirror base
//
// Single-inheritance design over Base (default Sx::Object; also supports another
// Mirror<Parent> or Sx::Unity::Component / UnityObject) guarantees:
//   - sizeof(Derived) == sizeof(void*)
//   - std::is_trivially_copyable_v<Derived> == true
//   - Sx::ManagedHandle<Derived> == true
//   - Implicit upcast to Base and Sx::Object
//   - Seamless interop with List<Derived>, Array<Derived>, Dictionary<K, Derived>,
//     Field::Get/Set (with GcWriteField), Method::Invoke, Object::Call, TypeMap!
// -----------------------------------------------------------------------------
template <typename Derived, ManagedHandle Base = Object>
class Mirror : public Base {
public:
    static constexpr bool kIsSxMirror = true;

    using MirrorBase  = Mirror<Derived, Base>;
    using BaseHandle  = Base;
    using DerivedType = Derived;
    using RawPtrType  = decltype(std::declval<const Base&>().Raw());

    constexpr Mirror() noexcept = default;
    constexpr Mirror(std::nullptr_t) noexcept : Base() {}

    constexpr explicit Mirror(Il2CppObject* raw) noexcept
        : Base(Detail::CastRawHandle<RawPtrType>(raw)) {}

    template <typename O>
        requires std::is_same_v<std::remove_cvref_t<O>, Object>
    constexpr explicit Mirror(O obj) noexcept
        : Base(Detail::CastRawHandle<RawPtrType>(obj.Raw())) {}

    template <typename B>
        requires (!std::is_same_v<Base, Object> && std::is_same_v<std::remove_cvref_t<B>, Base>)
    constexpr explicit Mirror(B base) noexcept
        : Base(base) {}

    // Implicit conversion to Sx::Object when Base does not already derive from Sx::Object
    // (e.g. Base = Sx::Unity::Component). When Base derives from Sx::Object, standard
    // derived-to-base conversion applies automatically with zero ambiguity.
    [[nodiscard]] constexpr operator Object() const noexcept
        requires (!std::is_base_of_v<Object, Base>)
    {
        return Object(Detail::ToIl2CppObjectRaw(this->Raw()));
    }

    [[nodiscard]] constexpr Object AsObject() const noexcept {
        return Object(Detail::ToIl2CppObjectRaw(this->Raw()));
    }

    [[nodiscard]] constexpr Base AsBase() const noexcept {
        return static_cast<const Base&>(*this);
    }

    [[nodiscard]] constexpr bool operator==(const Mirror& other) const noexcept {
        return this->Raw() == other.Raw();
    }

    [[nodiscard]] constexpr bool operator==(std::nullptr_t) const noexcept {
        return this->Raw() == nullptr;
    }

    // Runtime C#-style type check & safe downcast helpers
    [[nodiscard]] bool IsInstance() const noexcept {
        const Class cls = Derived::StaticClass();
        return this->Raw() != nullptr && cls.Valid() && AsObject().Is(cls);
    }

    template <typename Other>
        requires requires { requires std::is_same_v<decltype(Other::StaticClass()), Class>; }
    [[nodiscard]] bool Is() const noexcept {
        const Class cls = Other::StaticClass();
        return this->Raw() != nullptr && cls.Valid() && AsObject().Is(cls);
    }

    template <typename Other>
        requires (ManagedHandle<Other> && requires { requires std::is_same_v<decltype(Other::StaticClass()), Class>; })
    [[nodiscard]] Other As() const noexcept {
        return Is<Other>()
            ? Detail::FromRawHandle<Other>(reinterpret_cast<void*>(Detail::ToIl2CppObjectRaw(this->Raw())))
            : Other{};
    }

    template <ManagedHandle Other>
    [[nodiscard]] Other CastUnchecked() const noexcept {
        return Detail::FromRawHandle<Other>(reinterpret_cast<void*>(Detail::ToIl2CppObjectRaw(this->Raw())));
    }

    [[nodiscard]] static Derived Cast(Object obj) noexcept {
        if (!obj.Valid()) return {};
        const Class cls = Derived::StaticClass();
        if (!cls.Valid() || !obj.Is(cls)) return {};
        return Derived(obj.Raw());
    }

    [[nodiscard]] static Derived Cast(Il2CppObject* raw) noexcept {
        return Cast(Object(raw));
    }

    [[nodiscard]] static Derived CastUnchecked(Object obj) noexcept {
        return Derived(obj.Raw());
    }

    [[nodiscard]] static Derived New(bool callCtor = true) {
        const Class cls = Derived::StaticClass();
        if (!cls.Valid()) return {};
        return Derived(cls.Instantiate(callCtor).Raw());
    }
};

// Concept matching any user type derived from Sx::Mirror<Derived, Base> with StaticClass()
template <typename T>
concept MirrorHandle =
    ManagedHandle<T> &&
    requires {
        requires std::is_convertible_v<decltype(std::remove_cvref_t<T>::kIsSxMirror), bool>;
        requires std::is_same_v<decltype(std::remove_cvref_t<T>::StaticClass()), Class>;
    } &&
    static_cast<bool>(std::remove_cvref_t<T>::kIsSxMirror);

// -----------------------------------------------------------------------------
// MirrorClassBase & MirrorClass<Derived>: Atomic cached class descriptor
// Zero <functional>; auto-resets on Sx::Shutdown() via CacheRegistry.
// -----------------------------------------------------------------------------
class MirrorClassBase {
public:
    using CustomResolverFn = Class (*)();

    MirrorClassBase(const char* imageName, const char* fullClassName)
        : imageName_(imageName ? imageName : ""),
          className_(fullClassName ? fullClassName : "") {
        InitResetNode();
    }

    MirrorClassBase(std::string_view imageName, std::string_view fullClassName)
        : imageName_(imageName),
          className_(fullClassName) {
        InitResetNode();
    }

    MirrorClassBase(const char* imageName, ClassQuery query)
        : imageName_(imageName ? imageName : ""),
          query_(std::move(query)) {
        InitResetNode();
    }

    MirrorClassBase(std::string_view imageName, ClassQuery query)
        : imageName_(imageName),
          query_(std::move(query)) {
        InitResetNode();
    }

    explicit MirrorClassBase(ClassQuery query)
        : query_(std::move(query)) {
        InitResetNode();
    }

    explicit MirrorClassBase(CustomResolverFn resolver) noexcept
        : customResolver_(resolver) {
        InitResetNode();
    }

    ~MirrorClassBase() noexcept {
        Detail::MirrorCacheRegistry::Instance().Unregister(&resetNode_);
    }

    MirrorClassBase(const MirrorClassBase&)            = delete;
    MirrorClassBase& operator=(const MirrorClassBase&) = delete;
    MirrorClassBase(MirrorClassBase&&)                 = delete;
    MirrorClassBase& operator=(MirrorClassBase&&)      = delete;

    [[nodiscard]] Class Get() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == Detail::kMirrorResolved) {
            return Class(cached_.load(std::memory_order_acquire));
        }
        if (st == Detail::kMirrorFailed) {
            return {};
        }
        return ResolveSlow();
    }

    [[nodiscard]] Il2CppClass* Raw() const noexcept { return Get().Raw(); }
    [[nodiscard]] bool Valid() const noexcept { return Get().Valid(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    void Reset() noexcept {
        cached_.store(nullptr, std::memory_order_release);
        state_.store(Detail::kMirrorUnresolved, std::memory_order_release);
    }

private:
    void InitResetNode() noexcept {
        // Ensure MirrorCacheRegistry singleton constructs before (and destroys after) every Mirror static.
        (void)Detail::MirrorCacheRegistry::Instance();
        resetNode_.owner   = this;
        resetNode_.resetFn = &ResetThunk;
    }

    static void ResetThunk(void* self) noexcept {
        if (self) {
            static_cast<MirrorClassBase*>(self)->Reset();
        }
    }

    Class ResolveSlow() const noexcept {
        if (!Detail::IsRuntimeReadyForMirror()) {
            return {};
        }

        SX_MIRROR_TRY {
            auto& reg = Detail::MirrorCacheRegistry::Instance();
            reg.Register(&resetNode_);
            const uint64_t ep = reg.CurrentEpoch();

            Class cls{};
            if (customResolver_) {
                cls = customResolver_();
            } else if (query_.has_value()) {
                cls = Detail::ResolveClassByQuery(imageName_, *query_);
            } else {
                cls = Detail::ResolveClassByName(imageName_, className_);
            }

            if (cls.Valid()) {
                if (reg.CommitIfEpoch(ep, [&]() noexcept {
                        cached_.store(cls.Raw(), std::memory_order_release);
                        state_.store(Detail::kMirrorResolved, std::memory_order_release);
                    })) {
                    return cls;
                }
                return {};
            }

            (void)reg.CommitIfEpoch(ep, [&]() noexcept {
                state_.store(Detail::kMirrorFailed, std::memory_order_release);
            });
            return {};
        } SX_MIRROR_CATCH_ALL {
            return {};
        }
    }

    std::string                       imageName_;
    std::string                       className_;
    std::optional<ClassQuery>         query_;
    CustomResolverFn                  customResolver_ = nullptr;
    mutable std::atomic<Il2CppClass*> cached_{nullptr};
    mutable std::atomic<uint8_t>      state_{Detail::kMirrorUnresolved};
    mutable Detail::MirrorCacheNode   resetNode_{};
};

template <typename Derived>
class MirrorClass : public MirrorClassBase {
public:
    using MirrorClassBase::MirrorClassBase;

    [[nodiscard]] Class Get() const noexcept {
        static_assert(sizeof(Derived) == sizeof(void*) && std::is_trivially_copyable_v<Derived>,
                      "Sx::Mirror subclass must be pointer-sized and trivially copyable (no extra data members)");
        static_assert(ManagedHandle<Derived>, "Sx::Mirror subclass must satisfy Sx::ManagedHandle");
        return MirrorClassBase::Get();
    }
};

// -----------------------------------------------------------------------------
// MirrorField<T>: Atomic cached instance field offset + GC-barrier accessor
// -----------------------------------------------------------------------------
template <typename T>
class MirrorField {
    static_assert(!std::is_reference_v<T>,
                  "SxIL2CPP: MirrorField<T> cannot be instantiated with a reference type.");
    static_assert(!std::is_same_v<std::remove_cvref_t<T>, std::string_view> &&
                      !std::is_same_v<std::decay_t<T>, const char*> &&
                      !std::is_same_v<std::decay_t<T>, char*>,
                  "SxIL2CPP: MirrorField<T> cannot store std::string_view or char* (use std::string, "
                  "Sx::System::String, or Il2CppString*).");

public:
    static constexpr size_t kUnresolvedOffset = static_cast<size_t>(-1);
    using OwnerClassFn     = Class (*)();
    using CustomResolverFn = Field (*)();

    MirrorField(OwnerClassFn ownerFn, const char* fieldName)
        : ownerFn_(ownerFn), name_(fieldName ? fieldName : "") {
        InitResetNode();
    }

    MirrorField(OwnerClassFn ownerFn, std::string_view fieldName)
        : ownerFn_(ownerFn), name_(fieldName) {
        InitResetNode();
    }

    MirrorField(OwnerClassFn ownerFn, FieldQuery query)
        : ownerFn_(ownerFn), query_(std::move(query)) {
        InitResetNode();
    }

    MirrorField(const MirrorClassBase& owner, const char* fieldName)
        : ownerClass_(&owner), name_(fieldName ? fieldName : "") {
        InitResetNode();
    }

    MirrorField(const MirrorClassBase& owner, std::string_view fieldName)
        : ownerClass_(&owner), name_(fieldName) {
        InitResetNode();
    }

    MirrorField(const MirrorClassBase& owner, FieldQuery query)
        : ownerClass_(&owner), query_(std::move(query)) {
        InitResetNode();
    }

    explicit MirrorField(CustomResolverFn resolver) noexcept
        : customResolver_(resolver) {
        InitResetNode();
    }

    ~MirrorField() noexcept {
        Detail::MirrorCacheRegistry::Instance().Unregister(&resetNode_);
    }

    MirrorField(const MirrorField&)            = delete;
    MirrorField& operator=(const MirrorField&) = delete;
    MirrorField(MirrorField&&)                 = delete;
    MirrorField& operator=(MirrorField&&)      = delete;

    [[nodiscard]] Field RawField() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == Detail::kMirrorResolved) {
            return Field(field_.load(std::memory_order_acquire));
        }
        if (st == Detail::kMirrorFailed) {
            return {};
        }
        return Field(ResolveSlow());
    }

    [[nodiscard]] size_t Offset() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == Detail::kMirrorResolved) {
            return offset_.load(std::memory_order_acquire);
        }
        if (st == Detail::kMirrorFailed) {
            return kUnresolvedOffset;
        }
        (void)ResolveSlow();
        return offset_.load(std::memory_order_acquire);
    }

    [[nodiscard]] bool Valid() const noexcept { return Offset() != kUnresolvedOffset; }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    template <typename Obj>
        requires (!Detail::IsStringLikeArgV<T> && !Detail::IsGcSmartHandleV<T>)
    [[nodiscard]] T* Ptr(const Obj& instance) const noexcept {
        SX_CHECK_NON_NULL(instance, "MirrorField::Ptr instance");
        Il2CppObject* obj = Detail::UnwrapObject(instance);
        if (!obj) return nullptr;
        const size_t off = Offset();
        if (off == kUnresolvedOffset) return nullptr;
        return reinterpret_cast<T*>(reinterpret_cast<uint8_t*>(obj) + off);
    }

    template <typename Obj>
    [[nodiscard]] T Get(const Obj& instance) const
        noexcept(!std::is_same_v<std::remove_cvref_t<T>, std::string>) {
        SX_CHECK_NON_NULL(instance, "MirrorField::Get instance");
        Il2CppObject* obj = Detail::UnwrapObject(instance);
        if (!obj) return T{};
        const size_t off = Offset();
        if (off == kUnresolvedOffset) return T{};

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

    template <typename Obj, typename Val = T>
    bool Set(const Obj& instance, const Val& value) const noexcept {
        SX_CHECK_NON_NULL(instance, "MirrorField::Set instance");
        Il2CppObject* obj = Detail::UnwrapObject(instance);
        if (!obj) return false;
        const size_t off = Offset();
        if (off == kUnresolvedOffset) return false;

        uint8_t* addr = reinterpret_cast<uint8_t*>(obj) + off;
        using DecayedVal = std::decay_t<Val>;
        if constexpr (ManagedHandle<DecayedVal>) {
            GcWriteField(obj, reinterpret_cast<void**>(addr), Detail::ToRawHandle(value));
        } else if constexpr (Detail::IsGcSmartHandleV<DecayedVal>) {
            GcWriteField(obj, reinterpret_cast<void**>(addr), reinterpret_cast<void*>(value.Get()));
        } else if constexpr (std::is_same_v<DecayedVal, std::nullptr_t>) {
            GcWriteField(obj, reinterpret_cast<void**>(addr), nullptr);
        } else if constexpr (std::is_same_v<DecayedVal, const char*> || std::is_same_v<DecayedVal, char*>) {
            const char* cstr = value;
            Il2CppString* str = cstr ? Detail::AllocManagedString(cstr, std::strlen(cstr)) : nullptr;
            GcWriteField(obj, reinterpret_cast<void**>(addr), str);
        } else if constexpr (std::is_same_v<std::remove_cvref_t<Val>, std::string_view> ||
                             std::is_same_v<std::remove_cvref_t<Val>, std::string>) {
            Il2CppString* str = Detail::AllocManagedString(value.data(), value.size());
            GcWriteField(obj, reinterpret_cast<void**>(addr), str);
        } else if constexpr (Detail::IsVmManagedObjectPtrV<DecayedVal>) {
            GcWriteField(obj,
                         reinterpret_cast<void**>(addr),
                         reinterpret_cast<void*>(
                             const_cast<std::remove_const_t<std::remove_pointer_t<DecayedVal>>*>(value)));
        } else if constexpr (std::is_same_v<DecayedVal, std::decay_t<T>>) {
            std::memcpy(addr, &value, sizeof(T));
        } else {
            const T typedVal = static_cast<T>(value);
            std::memcpy(addr, &typedVal, sizeof(T));
        }
        return true;
    }

    void Reset() noexcept {
        offset_.store(kUnresolvedOffset, std::memory_order_release);
        field_.store(nullptr, std::memory_order_release);
        state_.store(Detail::kMirrorUnresolved, std::memory_order_release);
    }

private:
    void InitResetNode() noexcept {
        (void)Detail::MirrorCacheRegistry::Instance();
        resetNode_.owner   = this;
        resetNode_.resetFn = &ResetThunk;
    }

    static void ResetThunk(void* self) noexcept {
        if (self) {
            static_cast<MirrorField*>(self)->Reset();
        }
    }

    FieldInfo* ResolveSlow() const noexcept {
        if (!Detail::IsRuntimeReadyForMirror()) {
            return nullptr;
        }

        SX_MIRROR_TRY {
            auto& reg = Detail::MirrorCacheRegistry::Instance();
            reg.Register(&resetNode_);
            const uint64_t ep = reg.CurrentEpoch();

            Field f{};
            if (customResolver_) {
                f = customResolver_();
            } else {
                const Class owner = ownerFn_ ? ownerFn_() : (ownerClass_ ? ownerClass_->Get() : Class{});
                if (owner.Valid()) {
                    if (query_.has_value()) {
                        f = Detail::ResolveFieldWithQuery(owner, *query_);
                    } else {
                        f = owner.Field(name_, true);
                    }
                }
            }

            if (!f.Valid()) {
                (void)reg.CommitIfEpoch(ep, [&]() noexcept {
                    state_.store(Detail::kMirrorFailed, std::memory_order_release);
                });
                return nullptr;
            }

            if (f.IsStatic()) {
                SX_LOG_ERROR("MirrorField",
                             "Instance MirrorField resolved to static field '%s'; use MirrorStaticField instead.",
                             name_.empty() ? "<query>" : name_.c_str());
                (void)reg.CommitIfEpoch(ep, [&]() noexcept {
                    state_.store(Detail::kMirrorFailed, std::memory_order_release);
                });
                return nullptr;
            }

            const size_t resolvedOff = f.Offset();
            FieldInfo* resolvedRaw   = f.Raw();
            if (reg.CommitIfEpoch(ep, [&]() noexcept {
                    offset_.store(resolvedOff, std::memory_order_release);
                    field_.store(resolvedRaw, std::memory_order_release);
                    state_.store(Detail::kMirrorResolved, std::memory_order_release);
                })) {
                return resolvedRaw;
            }
            return nullptr;
        } SX_MIRROR_CATCH_ALL {
            return nullptr;
        }
    }

    OwnerClassFn                    ownerFn_        = nullptr;
    const MirrorClassBase*          ownerClass_     = nullptr;
    CustomResolverFn                customResolver_ = nullptr;
    std::string                     name_;
    std::optional<FieldQuery>       query_;
    mutable std::atomic<FieldInfo*> field_{nullptr};
    mutable std::atomic<size_t>     offset_{kUnresolvedOffset};
    mutable std::atomic<uint8_t>    state_{Detail::kMirrorUnresolved};
    mutable Detail::MirrorCacheNode resetNode_{};
};

// -----------------------------------------------------------------------------
// MirrorStaticField<T>: Atomic cached static/literal field accessor
// -----------------------------------------------------------------------------
template <typename T>
class MirrorStaticField {
    static_assert(!std::is_reference_v<T>,
                  "SxIL2CPP: MirrorStaticField<T> cannot be instantiated with a reference type.");
    static_assert(!std::is_same_v<std::remove_cvref_t<T>, std::string_view> &&
                      !std::is_same_v<std::decay_t<T>, const char*> &&
                      !std::is_same_v<std::decay_t<T>, char*>,
                  "SxIL2CPP: MirrorStaticField<T> cannot store std::string_view or char* (use std::string, "
                  "Sx::System::String, or Il2CppString*).");

public:
    using OwnerClassFn     = Class (*)();
    using CustomResolverFn = Field (*)();

    MirrorStaticField(OwnerClassFn ownerFn, const char* fieldName)
        : ownerFn_(ownerFn), name_(fieldName ? fieldName : "") {
        InitResetNode();
    }

    MirrorStaticField(OwnerClassFn ownerFn, std::string_view fieldName)
        : ownerFn_(ownerFn), name_(fieldName) {
        InitResetNode();
    }

    MirrorStaticField(OwnerClassFn ownerFn, FieldQuery query)
        : ownerFn_(ownerFn), query_(std::move(query)) {
        InitResetNode();
    }

    MirrorStaticField(const MirrorClassBase& owner, const char* fieldName)
        : ownerClass_(&owner), name_(fieldName ? fieldName : "") {
        InitResetNode();
    }

    MirrorStaticField(const MirrorClassBase& owner, std::string_view fieldName)
        : ownerClass_(&owner), name_(fieldName) {
        InitResetNode();
    }

    MirrorStaticField(const MirrorClassBase& owner, FieldQuery query)
        : ownerClass_(&owner), query_(std::move(query)) {
        InitResetNode();
    }

    explicit MirrorStaticField(CustomResolverFn resolver) noexcept
        : customResolver_(resolver) {
        InitResetNode();
    }

    ~MirrorStaticField() noexcept {
        Detail::MirrorCacheRegistry::Instance().Unregister(&resetNode_);
    }

    MirrorStaticField(const MirrorStaticField&)            = delete;
    MirrorStaticField& operator=(const MirrorStaticField&) = delete;
    MirrorStaticField(MirrorStaticField&&)                 = delete;
    MirrorStaticField& operator=(MirrorStaticField&&)      = delete;

    [[nodiscard]] Field RawField() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == Detail::kMirrorResolved) {
            return Field(field_.load(std::memory_order_acquire));
        }
        if (st == Detail::kMirrorFailed) {
            return {};
        }
        return Field(ResolveSlow());
    }

    [[nodiscard]] bool Valid() const noexcept { return RawField().Valid(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    [[nodiscard]] T Get() const
        noexcept(!std::is_same_v<std::remove_cvref_t<T>, std::string>) {
        const Field f = RawField();
        if (!f.Valid()) return T{};
        return f.GetStatic<T>();
    }

    template <typename Val = T>
    bool Set(const Val& value) const noexcept {
        const Field f = RawField();
        if (!f.Valid() || f.IsLiteral() || f.HasFieldRva()) return false;
        f.SetStatic(value);
        return true;
    }

    void Reset() noexcept {
        field_.store(nullptr, std::memory_order_release);
        state_.store(Detail::kMirrorUnresolved, std::memory_order_release);
    }

private:
    void InitResetNode() noexcept {
        (void)Detail::MirrorCacheRegistry::Instance();
        resetNode_.owner   = this;
        resetNode_.resetFn = &ResetThunk;
    }

    static void ResetThunk(void* self) noexcept {
        if (self) {
            static_cast<MirrorStaticField*>(self)->Reset();
        }
    }

    FieldInfo* ResolveSlow() const noexcept {
        if (!Detail::IsRuntimeReadyForMirror()) {
            return nullptr;
        }

        SX_MIRROR_TRY {
            auto& reg = Detail::MirrorCacheRegistry::Instance();
            reg.Register(&resetNode_);
            const uint64_t ep = reg.CurrentEpoch();

            Field f{};
            if (customResolver_) {
                f = customResolver_();
            } else {
                const Class owner = ownerFn_ ? ownerFn_() : (ownerClass_ ? ownerClass_->Get() : Class{});
                if (owner.Valid()) {
                    if (query_.has_value()) {
                        f = Detail::ResolveFieldWithQuery(owner, *query_);
                    } else {
                        f = owner.Field(name_, true);
                    }
                }
            }

            if (!f.Valid()) {
                (void)reg.CommitIfEpoch(ep, [&]() noexcept {
                    state_.store(Detail::kMirrorFailed, std::memory_order_release);
                });
                return nullptr;
            }

            if (!f.IsStatic()) {
                SX_LOG_ERROR("MirrorStaticField",
                             "MirrorStaticField resolved to instance field '%s'; use MirrorField instead.",
                             name_.empty() ? "<query>" : name_.c_str());
                (void)reg.CommitIfEpoch(ep, [&]() noexcept {
                    state_.store(Detail::kMirrorFailed, std::memory_order_release);
                });
                return nullptr;
            }

            FieldInfo* resolvedRaw = f.Raw();
            if (reg.CommitIfEpoch(ep, [&]() noexcept {
                    field_.store(resolvedRaw, std::memory_order_release);
                    state_.store(Detail::kMirrorResolved, std::memory_order_release);
                })) {
                return resolvedRaw;
            }
            return nullptr;
        } SX_MIRROR_CATCH_ALL {
            return nullptr;
        }
    }

    OwnerClassFn                    ownerFn_        = nullptr;
    const MirrorClassBase*          ownerClass_     = nullptr;
    CustomResolverFn                customResolver_ = nullptr;
    std::string                     name_;
    std::optional<FieldQuery>       query_;
    mutable std::atomic<FieldInfo*> field_{nullptr};
    mutable std::atomic<uint8_t>    state_{Detail::kMirrorUnresolved};
    mutable Detail::MirrorCacheNode resetNode_{};
};

// -----------------------------------------------------------------------------
// MirrorMethod<Ret(Args...)>: Atomic cached method with direct/virtual & runtime call
// -----------------------------------------------------------------------------
template <typename Signature>
class MirrorMethod;

template <typename Ret, typename... Args>
class MirrorMethod<Ret(Args...)> {
    static_assert(!std::is_same_v<std::remove_cvref_t<Ret>, std::string_view> &&
                      !std::is_same_v<std::decay_t<Ret>, const char*> &&
                      !std::is_same_v<std::decay_t<Ret>, char*>,
                  "SxIL2CPP: MirrorMethod return type cannot be std::string_view or char* "
                  "(use std::string, Sx::System::String, or Il2CppString*).");

public:
    using OwnerClassFn     = Class (*)();
    using CustomResolverFn = Method (*)();

    MirrorMethod(OwnerClassFn ownerFn,
                 const char* methodName,
                 int argCount = static_cast<int>(sizeof...(Args)))
        : ownerFn_(ownerFn),
          name_(methodName ? methodName : ""),
          argCount_(argCount) {
        InitResetNode();
    }

    MirrorMethod(OwnerClassFn ownerFn,
                 std::string_view methodName,
                 int argCount = static_cast<int>(sizeof...(Args)))
        : ownerFn_(ownerFn),
          name_(methodName),
          argCount_(argCount) {
        InitResetNode();
    }

    MirrorMethod(OwnerClassFn ownerFn, MethodQuery query)
        : ownerFn_(ownerFn),
          query_(std::move(query)) {
        InitResetNode();
    }

    MirrorMethod(const MirrorClassBase& owner,
                 const char* methodName,
                 int argCount = static_cast<int>(sizeof...(Args)))
        : ownerClass_(&owner),
          name_(methodName ? methodName : ""),
          argCount_(argCount) {
        InitResetNode();
    }

    MirrorMethod(const MirrorClassBase& owner,
                 std::string_view methodName,
                 int argCount = static_cast<int>(sizeof...(Args)))
        : ownerClass_(&owner),
          name_(methodName),
          argCount_(argCount) {
        InitResetNode();
    }

    MirrorMethod(const MirrorClassBase& owner, MethodQuery query)
        : ownerClass_(&owner),
          query_(std::move(query)) {
        InitResetNode();
    }

    explicit MirrorMethod(CustomResolverFn resolver) noexcept
        : customResolver_(resolver) {
        InitResetNode();
    }

    ~MirrorMethod() noexcept {
        Detail::MirrorCacheRegistry::Instance().Unregister(&resetNode_);
    }

    MirrorMethod(const MirrorMethod&)            = delete;
    MirrorMethod& operator=(const MirrorMethod&) = delete;
    MirrorMethod(MirrorMethod&&)                 = delete;
    MirrorMethod& operator=(MirrorMethod&&)      = delete;

    [[nodiscard]] Method RawMethod() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == Detail::kMirrorResolved) {
            return Method(method_.load(std::memory_order_acquire));
        }
        if (st == Detail::kMirrorFailed) {
            return {};
        }
        return Method(ResolveSlow());
    }

    [[nodiscard]] bool Valid() const noexcept { return RawMethod().Valid(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    // Direct zero-boxing instance call (automatically resolves virtual overrides).
    // Falls back to il2cpp_runtime_invoke if methodPointer is unavailable.
    // Intentionally NOT noexcept: IL2CPP raises managed C# exceptions as C++ Il2CppExceptionWrapper.
    template <typename Obj>
    Ret CallDirect(const Obj& instance, Args... args) const {
        SX_CHECK_NON_NULL(instance, "MirrorMethod::CallDirect instance");
        const MethodInfo* m = RawMethod().Raw();
        Il2CppObject* instObj = Detail::UnwrapObject(instance);
        if (!m || !instObj) {
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }

        const uint8_t flags = flags_.load(std::memory_order_acquire);
        if ((flags & kFlagStatic) != 0u) {
            SX_LOG_ERROR("MirrorMethod",
                         "CallDirect invoked on static method '%s'; use CallDirectStatic instead.",
                         name_.empty() ? "<query>" : name_.c_str());
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }

        const MethodInfo* target = m;
        Il2CppMethodPointer ptr = methodPtr_.load(std::memory_order_acquire);

        if ((flags & kFlagVirtual) != 0u) {
            const Exports& ex = GetExports();
            if (ex.il2cpp_object_get_virtual_method) {
                if (const MethodInfo* resolved = ex.il2cpp_object_get_virtual_method(instObj, m)) {
                    target = resolved;
                    void* vPtr = nullptr;
                    std::memcpy(&vPtr, resolved, sizeof(vPtr));
                    ptr = reinterpret_cast<Il2CppMethodPointer>(SX_SIGN_PAC_FN(vPtr));
                }
            }
        }

        if (!ptr) {
            return Method(target).template RuntimeInvoke<Ret>(instObj, std::forward<Args>(args)...);
        }

        void* nativeThis = instObj;
        if ((flags & kFlagValueType) != 0u && (flags & kFlagVirtual) == 0u &&
            !Layout().staticMethodHasDummyThis) {
            if (void* unboxed = Detail::ObjectUnboxRaw(instObj)) {
                nativeThis = unboxed;
            }
        }

        constexpr size_t kStrCount =
            (size_t{0} + ... + (Detail::IsStringLikeArgV<Args> ? size_t{1} : size_t{0}));
        Detail::MarshalScope<kStrCount> scope;
        std::tuple<Detail::MirrorDirectArgStage<Args, kStrCount>...> staged{
            Detail::MirrorDirectArgStage<Args, kStrCount>(std::forward<Args>(args), scope)...
        };

        using NativeRet = Detail::DirectReturnTypeT<Ret>;
        using Fn = NativeRet (*)(
            void*,
            decltype(std::declval<Detail::MirrorDirectArgStage<Args, kStrCount>&>().Get())...,
            const MethodInfo*);
        auto fn = reinterpret_cast<Fn>(SX_SIGN_PAC_FN(ptr));

        if constexpr (std::is_void_v<Ret>) {
            std::apply([&](auto&... s) {
                fn(nativeThis, s.Get()..., target);
                (s.Commit(), ...);
            }, staged);
            return;
        } else {
            return std::apply([&](auto&... s) -> Ret {
                NativeRet nativeRet = fn(nativeThis, s.Get()..., target);
                (s.Commit(), ...);
                return Detail::UnwrapDirectReturn<Ret>(std::move(nativeRet));
            }, staged);
        }
    }

    // Direct zero-boxing static call (respects Unity <2021.2 static dummy `this`).
    Ret CallDirectStatic(Args... args) const {
        const MethodInfo* m = RawMethod().Raw();
        if (!m) {
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }

        const uint8_t flags = flags_.load(std::memory_order_acquire);
        if ((flags & kFlagStatic) == 0u) {
            SX_LOG_ERROR("MirrorMethod",
                         "CallDirectStatic invoked on instance method '%s'; use CallDirect instead.",
                         name_.empty() ? "<query>" : name_.c_str());
            if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
        }

        Il2CppMethodPointer ptr = methodPtr_.load(std::memory_order_acquire);
        if (!ptr) {
            return Method(m).template RuntimeInvoke<Ret>(nullptr, std::forward<Args>(args)...);
        }

        constexpr size_t kStrCount =
            (size_t{0} + ... + (Detail::IsStringLikeArgV<Args> ? size_t{1} : size_t{0}));
        Detail::MarshalScope<kStrCount> scope;
        std::tuple<Detail::MirrorDirectArgStage<Args, kStrCount>...> staged{
            Detail::MirrorDirectArgStage<Args, kStrCount>(std::forward<Args>(args), scope)...
        };
        using NativeRet = Detail::DirectReturnTypeT<Ret>;

        if (Layout().staticMethodHasDummyThis) {
            using Fn = NativeRet (*)(
                void*,
                decltype(std::declval<Detail::MirrorDirectArgStage<Args, kStrCount>&>().Get())...,
                const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(SX_SIGN_PAC_FN(ptr));
            if constexpr (std::is_void_v<Ret>) {
                std::apply([&](auto&... s) {
                    fn(nullptr, s.Get()..., m);
                    (s.Commit(), ...);
                }, staged);
                return;
            } else {
                return std::apply([&](auto&... s) -> Ret {
                    NativeRet nativeRet = fn(nullptr, s.Get()..., m);
                    (s.Commit(), ...);
                    return Detail::UnwrapDirectReturn<Ret>(std::move(nativeRet));
                }, staged);
            }
        } else {
            using Fn = NativeRet (*)(
                decltype(std::declval<Detail::MirrorDirectArgStage<Args, kStrCount>&>().Get())...,
                const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(SX_SIGN_PAC_FN(ptr));
            if constexpr (std::is_void_v<Ret>) {
                std::apply([&](auto&... s) {
                    fn(s.Get()..., m);
                    (s.Commit(), ...);
                }, staged);
                return;
            } else {
                return std::apply([&](auto&... s) -> Ret {
                    NativeRet nativeRet = fn(s.Get()..., m);
                    (s.Commit(), ...);
                    return Detail::UnwrapDirectReturn<Ret>(std::move(nativeRet));
                }, staged);
            }
        }
    }

    // Exception-safe managed invocation via il2cpp_runtime_invoke
    template <typename Obj>
    [[nodiscard]] InvokeResult<Ret> TryInvoke(const Obj& instance, Args... args) const {
        SX_CHECK_NON_NULL(instance, "MirrorMethod::TryInvoke instance");
        const Method m = RawMethod();
        if (!m.Valid()) return InvokeResult<Ret>::Failure();
        return m.template TryRuntimeInvoke<Ret>(instance, std::forward<Args>(args)...);
    }

    [[nodiscard]] InvokeResult<Ret> TryInvokeStatic(Args... args) const {
        const Method m = RawMethod();
        if (!m.Valid()) return InvokeResult<Ret>::Failure();
        return m.template TryRuntimeInvoke<Ret>(nullptr, std::forward<Args>(args)...);
    }

    // Ergonomic default call (direct zero-boxing path with automatic runtime fallback)
    template <typename Obj>
    Ret Call(const Obj& instance, Args... args) const {
        return CallDirect(instance, std::forward<Args>(args)...);
    }

    Ret CallStatic(Args... args) const {
        return CallDirectStatic(std::forward<Args>(args)...);
    }

    void Reset() noexcept {
        methodPtr_.store(nullptr, std::memory_order_release);
        flags_.store(0u, std::memory_order_release);
        method_.store(nullptr, std::memory_order_release);
        state_.store(Detail::kMirrorUnresolved, std::memory_order_release);
    }

private:
    static constexpr uint8_t kFlagStatic    = 1u << 0u;
    static constexpr uint8_t kFlagVirtual   = 1u << 1u;
    static constexpr uint8_t kFlagValueType = 1u << 2u;

    void InitResetNode() noexcept {
        (void)Detail::MirrorCacheRegistry::Instance();
        resetNode_.owner   = this;
        resetNode_.resetFn = &ResetThunk;
    }

    static void ResetThunk(void* self) noexcept {
        if (self) {
            static_cast<MirrorMethod*>(self)->Reset();
        }
    }

    const MethodInfo* ResolveSlow() const noexcept {
        if (!Detail::IsRuntimeReadyForMirror()) {
            return nullptr;
        }

        SX_MIRROR_TRY {
            auto& reg = Detail::MirrorCacheRegistry::Instance();
            reg.Register(&resetNode_);
            const uint64_t ep = reg.CurrentEpoch();

            Method m{};
            if (customResolver_) {
                m = customResolver_();
            } else {
                const Class owner = ownerFn_ ? ownerFn_() : (ownerClass_ ? ownerClass_->Get() : Class{});
                if (owner.Valid()) {
                    if (query_.has_value()) {
                        m = Detail::ResolveMethodWithQuery(owner, *query_);
                    } else {
                        m = owner.Method(name_, argCount_, true);
                    }
                }
            }

            if (!m.Valid()) {
                (void)reg.CommitIfEpoch(ep, [&]() noexcept {
                    state_.store(Detail::kMirrorFailed, std::memory_order_release);
                });
                return nullptr;
            }

            uint8_t fl = 0u;
            if (m.IsStatic()) fl |= kFlagStatic;
            if (m.IsVirtual()) fl |= kFlagVirtual;
            if (const Class decl = m.DeclaringClass(); decl.Valid() && decl.IsValueType()) {
                fl |= kFlagValueType;
            }

#if SX_DEBUG_CHECKS
            const auto abiRes = Debug::VerifyDirectCallAbi<Ret(Args...)>(
                m, (fl & kFlagStatic) != 0 ? Debug::CallMode::Static : Debug::CallMode::Instance);
            if (!abiRes.Ok()) {
                SX_LOG_WARN("MirrorMethod",
                            "ABI mismatch on '%s': %s",
                            name_.empty() ? "<query>" : name_.c_str(),
                            abiRes.Err().What());
            }
#endif

            const Il2CppMethodPointer resolvedPtr = m.MethodPointer();
            const MethodInfo* resolvedRaw         = m.Raw();
            if (reg.CommitIfEpoch(ep, [&]() noexcept {
                    methodPtr_.store(resolvedPtr, std::memory_order_release);
                    flags_.store(fl, std::memory_order_release);
                    method_.store(resolvedRaw, std::memory_order_release);
                    state_.store(Detail::kMirrorResolved, std::memory_order_release);
                })) {
                return resolvedRaw;
            }
            return nullptr;
        } SX_MIRROR_CATCH_ALL {
            return nullptr;
        }
    }

    OwnerClassFn                             ownerFn_        = nullptr;
    const MirrorClassBase*                   ownerClass_     = nullptr;
    CustomResolverFn                         customResolver_ = nullptr;
    std::string                              name_;
    int                                      argCount_       = static_cast<int>(sizeof...(Args));
    std::optional<MethodQuery>               query_;
    mutable std::atomic<const MethodInfo*>   method_{nullptr};
    mutable std::atomic<Il2CppMethodPointer> methodPtr_{nullptr};
    mutable std::atomic<uint8_t>             flags_{0u};
    mutable std::atomic<uint8_t>             state_{Detail::kMirrorUnresolved};
    mutable Detail::MirrorCacheNode          resetNode_{};
};

// -----------------------------------------------------------------------------
// MirrorProperty<T>: Atomic cached property getter & setter (direct + fallback)
// -----------------------------------------------------------------------------
template <typename T>
class MirrorProperty {
    static_assert(!std::is_reference_v<T>,
                  "SxIL2CPP: MirrorProperty<T> cannot be instantiated with a reference type.");
    static_assert(!std::is_same_v<std::remove_cvref_t<T>, std::string_view> &&
                      !std::is_same_v<std::decay_t<T>, const char*> &&
                      !std::is_same_v<std::decay_t<T>, char*>,
                  "SxIL2CPP: MirrorProperty<T> cannot store std::string_view or char* "
                  "(use std::string, Sx::System::String, or Il2CppString*).");

public:
    using OwnerClassFn     = Class (*)();
    using CustomResolverFn = Property (*)();

    MirrorProperty(OwnerClassFn ownerFn, const char* propName)
        : ownerFn_(ownerFn), name_(propName ? propName : "") {
        InitResetNode();
    }

    MirrorProperty(OwnerClassFn ownerFn, std::string_view propName)
        : ownerFn_(ownerFn), name_(propName) {
        InitResetNode();
    }

    MirrorProperty(const MirrorClassBase& owner, const char* propName)
        : ownerClass_(&owner), name_(propName ? propName : "") {
        InitResetNode();
    }

    MirrorProperty(const MirrorClassBase& owner, std::string_view propName)
        : ownerClass_(&owner), name_(propName) {
        InitResetNode();
    }

    explicit MirrorProperty(CustomResolverFn resolver) noexcept
        : customResolver_(resolver) {
        InitResetNode();
    }

    ~MirrorProperty() noexcept {
        Detail::MirrorCacheRegistry::Instance().Unregister(&resetNode_);
    }

    MirrorProperty(const MirrorProperty&)            = delete;
    MirrorProperty& operator=(const MirrorProperty&) = delete;
    MirrorProperty(MirrorProperty&&)                 = delete;
    MirrorProperty& operator=(MirrorProperty&&)      = delete;

    [[nodiscard]] Property RawProperty() const noexcept {
        EnsureResolved();
        return Property(prop_.load(std::memory_order_acquire));
    }

    [[nodiscard]] bool Valid() const noexcept { return RawProperty().Valid(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    [[nodiscard]] bool HasGetter() const noexcept {
        EnsureResolved();
        return getter_.load(std::memory_order_acquire) != nullptr;
    }

    [[nodiscard]] bool HasSetter() const noexcept {
        EnsureResolved();
        return setter_.load(std::memory_order_acquire) != nullptr;
    }

    template <typename Obj>
    [[nodiscard]] T Get(const Obj& instance) const {
        SX_CHECK_NON_NULL(instance, "MirrorProperty::Get instance");
        EnsureResolved();
        const MethodInfo* m = getter_.load(std::memory_order_acquire);
        Il2CppObject* instObj = Detail::UnwrapObject(instance);
        if (!m || !instObj) return T{};

        const uint8_t flags = flags_.load(std::memory_order_acquire);
        if ((flags & kFlagGetterStatic) != 0u) {
            SX_LOG_ERROR("MirrorProperty",
                         "Instance Get invoked on static property '%s'; use GetStatic instead.",
                         name_.c_str());
            return T{};
        }

        const MethodInfo* target = m;
        Il2CppMethodPointer ptr = getterPtr_.load(std::memory_order_acquire);
        if ((flags & kFlagGetterVirtual) != 0u) {
            const Exports& ex = GetExports();
            if (ex.il2cpp_object_get_virtual_method) {
                if (const MethodInfo* resolved = ex.il2cpp_object_get_virtual_method(instObj, m)) {
                    target = resolved;
                    void* vPtr = nullptr;
                    std::memcpy(&vPtr, resolved, sizeof(vPtr));
                    ptr = reinterpret_cast<Il2CppMethodPointer>(SX_SIGN_PAC_FN(vPtr));
                }
            }
        }

        if (!ptr) {
            return Method(target).template RuntimeInvoke<T>(instObj);
        }

        void* nativeThis = instObj;
        if ((flags & kFlagGetterValueType) != 0u && (flags & kFlagGetterVirtual) == 0u &&
            !Layout().staticMethodHasDummyThis) {
            if (void* unboxed = Detail::ObjectUnboxRaw(instObj)) {
                nativeThis = unboxed;
            }
        }

        using NativeRet = Detail::DirectReturnTypeT<T>;
        using Fn = NativeRet (*)(void*, const MethodInfo*);
        auto fn = reinterpret_cast<Fn>(SX_SIGN_PAC_FN(ptr));
        return Detail::UnwrapDirectReturn<T>(fn(nativeThis, target));
    }

    template <typename Obj>
    bool Set(const Obj& instance, const T& value) const {
        SX_CHECK_NON_NULL(instance, "MirrorProperty::Set instance");
        EnsureResolved();
        const MethodInfo* m = setter_.load(std::memory_order_acquire);
        Il2CppObject* instObj = Detail::UnwrapObject(instance);
        if (!m || !instObj) return false;

        const uint8_t flags = flags_.load(std::memory_order_acquire);
        if ((flags & kFlagSetterStatic) != 0u) {
            SX_LOG_ERROR("MirrorProperty",
                         "Instance Set invoked on static property '%s'; use SetStatic instead.",
                         name_.c_str());
            return false;
        }

        const MethodInfo* target = m;
        Il2CppMethodPointer ptr = setterPtr_.load(std::memory_order_acquire);
        if ((flags & kFlagSetterVirtual) != 0u) {
            const Exports& ex = GetExports();
            if (ex.il2cpp_object_get_virtual_method) {
                if (const MethodInfo* resolved = ex.il2cpp_object_get_virtual_method(instObj, m)) {
                    target = resolved;
                    void* vPtr = nullptr;
                    std::memcpy(&vPtr, resolved, sizeof(vPtr));
                    ptr = reinterpret_cast<Il2CppMethodPointer>(SX_SIGN_PAC_FN(vPtr));
                }
            }
        }

        if (!ptr) {
            Method(target).template RuntimeInvoke<void>(instObj, value);
            return true;
        }

        void* nativeThis = instObj;
        if ((flags & kFlagSetterValueType) != 0u && (flags & kFlagSetterVirtual) == 0u &&
            !Layout().staticMethodHasDummyThis) {
            if (void* unboxed = Detail::ObjectUnboxRaw(instObj)) {
                nativeThis = unboxed;
            }
        }

        constexpr size_t kStrCount = Detail::IsStringLikeArgV<T> ? size_t{1} : size_t{0};
        Detail::MarshalScope<kStrCount> scope;
        using Fn = void (*)(void*, decltype(Detail::MarshalDirectArg(value, scope)), const MethodInfo*);
        auto fn = reinterpret_cast<Fn>(SX_SIGN_PAC_FN(ptr));
        fn(nativeThis, Detail::MarshalDirectArg(value, scope), target);
        return true;
    }

    [[nodiscard]] T GetStatic() const {
        EnsureResolved();
        const MethodInfo* m = getter_.load(std::memory_order_acquire);
        if (!m) return T{};

        const uint8_t flags = flags_.load(std::memory_order_acquire);
        if ((flags & kFlagGetterStatic) == 0u) {
            SX_LOG_ERROR("MirrorProperty",
                         "GetStatic invoked on instance property '%s'; use Get instead.",
                         name_.c_str());
            return T{};
        }

        Il2CppMethodPointer ptr = getterPtr_.load(std::memory_order_acquire);
        if (!ptr) {
            return Method(m).template RuntimeInvoke<T>(nullptr);
        }

        using NativeRet = Detail::DirectReturnTypeT<T>;
        if (Layout().staticMethodHasDummyThis) {
            using Fn = NativeRet (*)(void*, const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(SX_SIGN_PAC_FN(ptr));
            return Detail::UnwrapDirectReturn<T>(fn(nullptr, m));
        } else {
            using Fn = NativeRet (*)(const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(SX_SIGN_PAC_FN(ptr));
            return Detail::UnwrapDirectReturn<T>(fn(m));
        }
    }

    bool SetStatic(const T& value) const {
        EnsureResolved();
        const MethodInfo* m = setter_.load(std::memory_order_acquire);
        if (!m) return false;

        const uint8_t flags = flags_.load(std::memory_order_acquire);
        if ((flags & kFlagSetterStatic) == 0u) {
            SX_LOG_ERROR("MirrorProperty",
                         "SetStatic invoked on instance property '%s'; use Set instead.",
                         name_.c_str());
            return false;
        }

        Il2CppMethodPointer ptr = setterPtr_.load(std::memory_order_acquire);
        if (!ptr) {
            Method(m).template RuntimeInvoke<void>(nullptr, value);
            return true;
        }

        constexpr size_t kStrCount = Detail::IsStringLikeArgV<T> ? size_t{1} : size_t{0};
        Detail::MarshalScope<kStrCount> scope;
        if (Layout().staticMethodHasDummyThis) {
            using Fn = void (*)(void*, decltype(Detail::MarshalDirectArg(value, scope)), const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(SX_SIGN_PAC_FN(ptr));
            fn(nullptr, Detail::MarshalDirectArg(value, scope), m);
        } else {
            using Fn = void (*)(decltype(Detail::MarshalDirectArg(value, scope)), const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(SX_SIGN_PAC_FN(ptr));
            fn(Detail::MarshalDirectArg(value, scope), m);
        }
        return true;
    }

    void Reset() noexcept {
        getterPtr_.store(nullptr, std::memory_order_release);
        setterPtr_.store(nullptr, std::memory_order_release);
        getter_.store(nullptr, std::memory_order_release);
        setter_.store(nullptr, std::memory_order_release);
        flags_.store(0u, std::memory_order_release);
        prop_.store(nullptr, std::memory_order_release);
        state_.store(Detail::kMirrorUnresolved, std::memory_order_release);
    }

private:
    static constexpr uint8_t kFlagGetterVirtual   = 1u << 0u;
    static constexpr uint8_t kFlagSetterVirtual   = 1u << 1u;
    static constexpr uint8_t kFlagGetterStatic    = 1u << 2u;
    static constexpr uint8_t kFlagSetterStatic    = 1u << 3u;
    static constexpr uint8_t kFlagGetterValueType = 1u << 4u;
    static constexpr uint8_t kFlagSetterValueType = 1u << 5u;

    void InitResetNode() noexcept {
        (void)Detail::MirrorCacheRegistry::Instance();
        resetNode_.owner   = this;
        resetNode_.resetFn = &ResetThunk;
    }

    static void ResetThunk(void* self) noexcept {
        if (self) {
            static_cast<MirrorProperty*>(self)->Reset();
        }
    }

    void EnsureResolved() const noexcept {
        const uint8_t st = state_.load(std::memory_order_acquire);
        if (st == Detail::kMirrorUnresolved) {
            ResolveSlow();
        }
    }

    void ResolveSlow() const noexcept {
        if (!Detail::IsRuntimeReadyForMirror()) {
            return;
        }

        SX_MIRROR_TRY {
            auto& reg = Detail::MirrorCacheRegistry::Instance();
            reg.Register(&resetNode_);
            const uint64_t ep = reg.CurrentEpoch();

            Property p{};
            if (customResolver_) {
                p = customResolver_();
            } else {
                const Class owner = ownerFn_ ? ownerFn_() : (ownerClass_ ? ownerClass_->Get() : Class{});
                if (owner.Valid()) {
                    p = owner.Property(name_, true);
                }
            }

            if (!p.Valid()) {
                (void)reg.CommitIfEpoch(ep, [&]() noexcept {
                    state_.store(Detail::kMirrorFailed, std::memory_order_release);
                });
                return;
            }

            const Method gm = p.Getter();
            const Method sm = p.Setter();
            uint8_t fl = 0u;
            Il2CppMethodPointer gmPtr = nullptr;
            const MethodInfo*   gmRaw = nullptr;
            Il2CppMethodPointer smPtr = nullptr;
            const MethodInfo*   smRaw = nullptr;

            if (gm.Valid()) {
                if (gm.IsVirtual()) fl |= kFlagGetterVirtual;
                if (gm.IsStatic()) fl |= kFlagGetterStatic;
                if (const Class decl = gm.DeclaringClass(); decl.Valid() && decl.IsValueType()) {
                    fl |= kFlagGetterValueType;
                }
#if SX_DEBUG_CHECKS
                const auto res = Debug::VerifyDirectCallAbi<T()>(
                    gm, gm.IsStatic() ? Debug::CallMode::Static : Debug::CallMode::Instance);
                if (!res.Ok()) {
                    SX_LOG_WARN("MirrorProperty", "Getter ABI mismatch on '%s': %s", name_.c_str(), res.Err().What());
                }
#endif
                gmPtr = gm.MethodPointer();
                gmRaw = gm.Raw();
            }
            if (sm.Valid()) {
                if (sm.IsVirtual()) fl |= kFlagSetterVirtual;
                if (sm.IsStatic()) fl |= kFlagSetterStatic;
                if (const Class decl = sm.DeclaringClass(); decl.Valid() && decl.IsValueType()) {
                    fl |= kFlagSetterValueType;
                }
#if SX_DEBUG_CHECKS
                const auto res = Debug::VerifyDirectCallAbi<void(T)>(
                    sm, sm.IsStatic() ? Debug::CallMode::Static : Debug::CallMode::Instance);
                if (!res.Ok()) {
                    SX_LOG_WARN("MirrorProperty", "Setter ABI mismatch on '%s': %s", name_.c_str(), res.Err().What());
                }
#endif
                smPtr = sm.MethodPointer();
                smRaw = sm.Raw();
            }

            const PropertyInfo* propRaw = p.Raw();
            (void)reg.CommitIfEpoch(ep, [&]() noexcept {
                if (gmRaw) {
                    getterPtr_.store(gmPtr, std::memory_order_release);
                    getter_.store(gmRaw, std::memory_order_release);
                }
                if (smRaw) {
                    setterPtr_.store(smPtr, std::memory_order_release);
                    setter_.store(smRaw, std::memory_order_release);
                }
                flags_.store(fl, std::memory_order_release);
                prop_.store(propRaw, std::memory_order_release);
                state_.store(Detail::kMirrorResolved, std::memory_order_release);
            });
        } SX_MIRROR_CATCH_ALL {
        }
    }

    OwnerClassFn                             ownerFn_        = nullptr;
    const MirrorClassBase*                   ownerClass_     = nullptr;
    CustomResolverFn                         customResolver_ = nullptr;
    std::string                              name_;
    mutable std::atomic<const PropertyInfo*> prop_{nullptr};
    mutable std::atomic<const MethodInfo*>   getter_{nullptr};
    mutable std::atomic<Il2CppMethodPointer> getterPtr_{nullptr};
    mutable std::atomic<const MethodInfo*>   setter_{nullptr};
    mutable std::atomic<Il2CppMethodPointer> setterPtr_{nullptr};
    mutable std::atomic<uint8_t>             flags_{0u};
    mutable std::atomic<uint8_t>             state_{Detail::kMirrorUnresolved};
    mutable Detail::MirrorCacheNode          resetNode_{};
};

// Compile-time verification of Mirror handle invariants
namespace Detail {
struct MirrorLayoutProbe : Mirror<MirrorLayoutProbe> {
    using MirrorBase::MirrorBase;
    static Class StaticClass() { return {}; }
};
static_assert(sizeof(MirrorLayoutProbe) == sizeof(void*),
              "Sx::Mirror<Derived> must be pointer-sized");
static_assert(std::is_trivially_copyable_v<MirrorLayoutProbe>,
              "Sx::Mirror<Derived> must be trivially copyable");
static_assert(ManagedHandle<MirrorLayoutProbe>,
              "Sx::Mirror<Derived> must satisfy Sx::ManagedHandle");
static_assert(MirrorHandle<MirrorLayoutProbe>,
              "Sx::Mirror<Derived> with StaticClass() must satisfy Sx::MirrorHandle");
} // namespace Detail

} // namespace Sx

// -----------------------------------------------------------------------------
// Seamless TypeMap Integration (zero edits required in System/TypeMap.hpp)
// Enables ToIl2CppClass<Player>(), Array<Player>::New(), List<Player>::New(),
// and Dictionary<String, Player>::New() regardless of header include order.
// -----------------------------------------------------------------------------
namespace Sx::System {

template <typename T>
struct TypeMapTraits;

template <typename T>
    requires ::Sx::MirrorHandle<T>
struct TypeMapTraits<T> {
    [[nodiscard]] static ::Sx::Class Resolve() {
        return T::StaticClass();
    }
};

} // namespace Sx::System

// -----------------------------------------------------------------------------
// Ergonomic Declarative Mirror Macros (Optional — built on the macro-free types)
// -----------------------------------------------------------------------------

// Declares class binding (accepts string "Namespace.Class" OR Sx::ClassQuery).
#define SX_MIRROR_CLASS(ImageName, ClassNameOrQuery)                                              \
public:                                                                                           \
    using MirrorBase::MirrorBase;                                                                 \
    [[nodiscard]] static ::Sx::MirrorClass<DerivedType>& ClassBinding() {                         \
        static ::Sx::MirrorClass<DerivedType> sx_mirror_cls_((ImageName), (ClassNameOrQuery));    \
        return sx_mirror_cls_;                                                                    \
    }                                                                                             \
    [[nodiscard]] static ::Sx::Class StaticClass() {                                              \
        return ClassBinding().Get();                                                              \
    }

// Declares class binding from a custom resolver (e.g., &Sx::Class::WellKnown::Exception).
#define SX_MIRROR_CLASS_RESOLVER(ResolverFn)                                                      \
public:                                                                                           \
    using MirrorBase::MirrorBase;                                                                 \
    [[nodiscard]] static ::Sx::MirrorClass<DerivedType>& ClassBinding() {                         \
        static ::Sx::MirrorClass<DerivedType> sx_mirror_cls_((ResolverFn));                       \
        return sx_mirror_cls_;                                                                    \
    }                                                                                             \
    [[nodiscard]] static ::Sx::Class StaticClass() {                                              \
        return ClassBinding().Get();                                                              \
    }

// Declares an instance field getter/setter (accepts field name string OR Sx::FieldQuery).
// Generates:
//   Type CppName() const;
//   bool Set_CppName(const Type& v) const;
//   static Sx::MirrorField<Type>& Field_CppName();
#define SX_MIRROR_FIELD(Type, CppName, FieldNameOrQuery)                                          \
public:                                                                                           \
    [[nodiscard]] static ::Sx::MirrorField<Type>& Field_##CppName() {                             \
        static ::Sx::MirrorField<Type> sx_field_(&DerivedType::StaticClass, (FieldNameOrQuery));  \
        return sx_field_;                                                                         \
    }                                                                                             \
    [[nodiscard]] Type CppName() const {                                                          \
        return Field_##CppName().Get(*this);                                                      \
    }                                                                                             \
    bool Set_##CppName(const Type& sx_val_) const {                                               \
        return Field_##CppName().Set(*this, sx_val_);                                             \
    }

// Declares a static field getter/setter (accepts field name string OR Sx::FieldQuery).
// Generates:
//   static Type CppName();
//   static bool Set_CppName(const Type& v);
//   static Sx::MirrorStaticField<Type>& Field_CppName();
#define SX_MIRROR_STATIC_FIELD(Type, CppName, FieldNameOrQuery)                                   \
public:                                                                                           \
    [[nodiscard]] static ::Sx::MirrorStaticField<Type>& Field_##CppName() {                       \
        static ::Sx::MirrorStaticField<Type> sx_sfield_(                                          \
            &DerivedType::StaticClass, (FieldNameOrQuery));                                       \
        return sx_sfield_;                                                                        \
    }                                                                                             \
    [[nodiscard]] static Type CppName() {                                                         \
        return Field_##CppName().Get();                                                           \
    }                                                                                             \
    static bool Set_##CppName(const Type& sx_val_) {                                              \
        return Field_##CppName().Set(sx_val_);                                                    \
    }

// Declares a typed instance method (accepts method name string OR Sx::MethodQuery).
// ParamsTuple supports (), unnamed types (float, int32_t), named params (float dmg, int32_t kind),
// and overloads of the same CppName with distinct signatures!
// Generates:
//   Ret CppName(Args...) const;
//   Sx::InvokeResult<Ret> Try_CppName(Args...) const;
//   static Sx::MirrorMethod<Ret ParamsTuple>& Method_CppName(...);
#define SX_MIRROR_METHOD(Ret, CppName, ParamsTuple, MethodNameOrQuery)                            \
public:                                                                                           \
    [[nodiscard]] static ::Sx::MirrorMethod<Ret ParamsTuple>& Method_##CppName(                   \
        ::Sx::Detail::SignatureTag<Ret ParamsTuple> = {}) {                                       \
        static ::Sx::MirrorMethod<Ret ParamsTuple> sx_method_(                                    \
            &DerivedType::StaticClass, (MethodNameOrQuery));                                      \
        return sx_method_;                                                                        \
    }                                                                                             \
    template <typename... SxCallArgs>                                                             \
        requires ::Sx::Detail::MirrorMethodCallable<Ret ParamsTuple, SxCallArgs...>               \
    Ret CppName(SxCallArgs&&... sx_args_) const {                                                 \
        return Method_##CppName(::Sx::Detail::SignatureTag<Ret ParamsTuple>{})                    \
            .Call(*this, ::std::forward<SxCallArgs>(sx_args_)...);                                \
    }                                                                                             \
    template <typename... SxCallArgs>                                                             \
        requires ::Sx::Detail::MirrorMethodCallable<Ret ParamsTuple, SxCallArgs...>               \
    [[nodiscard]] ::Sx::InvokeResult<Ret> Try_##CppName(SxCallArgs&&... sx_args_) const {         \
        return Method_##CppName(::Sx::Detail::SignatureTag<Ret ParamsTuple>{})                    \
            .TryInvoke(*this, ::std::forward<SxCallArgs>(sx_args_)...);                           \
    }

// Declares a typed static method (accepts method name string OR Sx::MethodQuery).
// Generates:
//   static Ret CppName(Args...);
//   static Sx::InvokeResult<Ret> Try_CppName(Args...);
//   static Sx::MirrorMethod<Ret ParamsTuple>& Method_CppName(...);
#define SX_MIRROR_STATIC_METHOD(Ret, CppName, ParamsTuple, MethodNameOrQuery)                     \
public:                                                                                           \
    [[nodiscard]] static ::Sx::MirrorMethod<Ret ParamsTuple>& Method_##CppName(                   \
        ::Sx::Detail::SignatureTag<Ret ParamsTuple> = {}) {                                       \
        static ::Sx::MirrorMethod<Ret ParamsTuple> sx_method_(                                    \
            &DerivedType::StaticClass, (MethodNameOrQuery));                                      \
        return sx_method_;                                                                        \
    }                                                                                             \
    template <typename... SxCallArgs>                                                             \
        requires ::Sx::Detail::MirrorMethodCallable<Ret ParamsTuple, SxCallArgs...>               \
    static Ret CppName(SxCallArgs&&... sx_args_) {                                                \
        return Method_##CppName(::Sx::Detail::SignatureTag<Ret ParamsTuple>{})                    \
            .CallStatic(::std::forward<SxCallArgs>(sx_args_)...);                                 \
    }                                                                                             \
    template <typename... SxCallArgs>                                                             \
        requires ::Sx::Detail::MirrorMethodCallable<Ret ParamsTuple, SxCallArgs...>               \
    [[nodiscard]] static ::Sx::InvokeResult<Ret> Try_##CppName(SxCallArgs&&... sx_args_) {        \
        return Method_##CppName(::Sx::Detail::SignatureTag<Ret ParamsTuple>{})                    \
            .TryInvokeStatic(::std::forward<SxCallArgs>(sx_args_)...);                            \
    }

// Declares an instance property getter/setter.
// Generates:
//   Type CppName() const;
//   bool Set_CppName(const Type& v) const;
//   static Sx::MirrorProperty<Type>& Prop_CppName();
#define SX_MIRROR_PROPERTY(Type, CppName, PropName)                                               \
public:                                                                                           \
    [[nodiscard]] static ::Sx::MirrorProperty<Type>& Prop_##CppName() {                           \
        static ::Sx::MirrorProperty<Type> sx_prop_(&DerivedType::StaticClass, (PropName));        \
        return sx_prop_;                                                                          \
    }                                                                                             \
    [[nodiscard]] Type CppName() const {                                                          \
        return Prop_##CppName().Get(*this);                                                       \
    }                                                                                             \
    bool Set_##CppName(const Type& sx_val_) const {                                               \
        return Prop_##CppName().Set(*this, sx_val_);                                              \
    }

// Declares a static property getter/setter.
// Generates:
//   static Type CppName();
//   static bool Set_CppName(const Type& v);
//   static Sx::MirrorProperty<Type>& Prop_CppName();
#define SX_MIRROR_STATIC_PROPERTY(Type, CppName, PropName)                                        \
public:                                                                                           \
    [[nodiscard]] static ::Sx::MirrorProperty<Type>& Prop_##CppName() {                           \
        static ::Sx::MirrorProperty<Type> sx_prop_(&DerivedType::StaticClass, (PropName));        \
        return sx_prop_;                                                                          \
    }                                                                                             \
    [[nodiscard]] static Type CppName() {                                                         \
        return Prop_##CppName().GetStatic();                                                      \
    }                                                                                             \
    static bool Set_##CppName(const Type& sx_val_) {                                              \
        return Prop_##CppName().SetStatic(sx_val_);                                               \
    }

#undef SX_MIRROR_TRY
#undef SX_MIRROR_CATCH_ALL
