#pragma once

#include "Exports.hpp"
#include "GcHandle.hpp"
#include "Types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Sx::Detail {

// -----------------------------------------------------------------------------
// Traits for VM Managed Object Pointers, Nullable<T>, GcRoot/GcPinned & Strings
// -----------------------------------------------------------------------------
template <typename T>
struct IsVmManagedObjectPointee : std::false_type {};

template <> struct IsVmManagedObjectPointee<Il2CppObject> : std::true_type {};
template <> struct IsVmManagedObjectPointee<Il2CppString> : std::true_type {};
template <> struct IsVmManagedObjectPointee<Il2CppArray> : std::true_type {};
template <> struct IsVmManagedObjectPointee<Il2CppThread> : std::true_type {};
template <> struct IsVmManagedObjectPointee<Il2CppException> : std::true_type {};
template <> struct IsVmManagedObjectPointee<Il2CppReflectionType> : std::true_type {};
template <> struct IsVmManagedObjectPointee<Il2CppReflectionMethod> : std::true_type {};

template <typename T>
struct IsVmManagedObjectPtr : std::false_type {};

template <typename U>
struct IsVmManagedObjectPtr<U*> : IsVmManagedObjectPointee<std::remove_cv_t<U>> {};

template <typename T>
inline constexpr bool IsVmManagedObjectPtrV =
    IsVmManagedObjectPtr<std::decay_t<T>>::value;

// Primary template specialized by Sx::Nullable<T> in API/Nullable.hpp.
template <typename T>
struct NullableTraits {
    static constexpr bool kIsNullable = false;
};

template <typename T>
struct IsGcRoot : std::false_type {};

template <typename T>
struct IsGcRoot<GcRoot<T>> : std::true_type {};

template <typename T>
struct IsGcPinned : std::false_type {};

template <typename T>
struct IsGcPinned<GcPinned<T>> : std::true_type {};

template <typename T>
inline constexpr bool IsGcSmartHandleV =
    IsGcRoot<std::remove_cvref_t<T>>::value ||
    IsGcPinned<std::remove_cvref_t<T>>::value;

template <typename T>
inline constexpr bool IsStringLikeArgV =
    std::is_same_v<std::decay_t<T>, const char*> ||
    std::is_same_v<std::decay_t<T>, char*> ||
    std::is_same_v<std::remove_cvref_t<T>, std::string_view> ||
    std::is_same_v<std::remove_cvref_t<T>, std::string>;

// -----------------------------------------------------------------------------
// ManagedHandle Raw Pointer Conversions
// -----------------------------------------------------------------------------
template <ManagedHandle H>
[[nodiscard]] inline Il2CppObject* ToRawHandle(const H& h) noexcept {
    using RawPtr      = decltype(h.Raw());
    using NonConstPtr = std::remove_const_t<std::remove_pointer_t<RawPtr>>*;
    return reinterpret_cast<Il2CppObject*>(const_cast<NonConstPtr>(h.Raw()));
}

template <ManagedHandle H>
[[nodiscard]] inline H FromRawHandle(void* p) noexcept {
    using RawPtr = decltype(std::declval<const H&>().Raw());
    return H(reinterpret_cast<RawPtr>(p));
}

template <typename Obj>
[[nodiscard]] inline Il2CppObject* UnwrapObject(const Obj& obj) noexcept {
    using Decayed = std::decay_t<Obj>;
    if constexpr (std::is_same_v<Decayed, std::nullptr_t>) {
        return nullptr;
    } else if constexpr (ManagedHandle<Decayed>) {
        return ToRawHandle(obj);
    } else if constexpr (IsGcSmartHandleV<Decayed>) {
        return reinterpret_cast<Il2CppObject*>(obj.Get());
    } else if constexpr (std::is_pointer_v<Decayed>) {
        static_assert(IsVmManagedObjectPtrV<Decayed>,
                      "SxIL2CPP: Raw C++ pointer passed as a managed object instance must be a VM "
                      "GC-object pointer (Il2CppObject*, Il2CppString*, Il2CppArray*, etc.). "
                      "Box value-type structs before runtime invoke / field access, or use "
                      "BoundMethod::CallDirect(&valueStruct) for unboxed value-type 'this'.");
        return reinterpret_cast<Il2CppObject*>(
            const_cast<std::remove_const_t<std::remove_pointer_t<Decayed>>*>(obj));
    } else if constexpr (requires { obj.Raw(); }) {
        using RawRet = std::decay_t<decltype(obj.Raw())>;
        if constexpr (ManagedHandle<RawRet>) {
            return ToRawHandle(obj.Raw());
        } else {
            static_assert(IsVmManagedObjectPtrV<RawRet>,
                          "SxIL2CPP: Instance wrapper .Raw() must return a ManagedHandle or VM GC-object pointer.");
            return reinterpret_cast<Il2CppObject*>(
                const_cast<std::remove_const_t<std::remove_pointer_t<RawRet>>*>(obj.Raw()));
        }
    } else {
        static_assert(ManagedHandle<Decayed>,
                      "SxIL2CPP: Instance argument must be a ManagedHandle, GcRoot/GcPinned, "
                      "VM managed object pointer, or nullptr.");
        return nullptr;
    }
}

// Direct native MethodInfo::methodPointer `this` unwrapping: accepts managed object instances
// AND unboxed value-type pointers (`&myStruct` / `void*`), while rejecting C-string literals.
template <typename Obj>
[[nodiscard]] inline void* UnwrapDirectThis(const Obj& obj) noexcept {
    using Decayed = std::decay_t<Obj>;
    if constexpr (std::is_pointer_v<Decayed> && !IsVmManagedObjectPtrV<Decayed>) {
        static_assert(!std::is_same_v<Decayed, const char*> && !std::is_same_v<Decayed, char*>,
                      "SxIL2CPP: C-string pointer cannot be passed as direct-call 'this' instance.");
        return const_cast<void*>(static_cast<const void*>(obj));
    } else {
        return static_cast<void*>(UnwrapObject(obj));
    }
}

// -----------------------------------------------------------------------------
// Managed String <-> UTF-8 Conversion Helpers
// -----------------------------------------------------------------------------
[[nodiscard]] inline std::string ManagedStringToUtf8(Il2CppString* str) {
    if (!str) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_string_length || !ex.il2cpp_string_chars) return {};

    const int32_t     len   = ex.il2cpp_string_length(str);
    const Il2CppChar* chars = ex.il2cpp_string_chars(str);
    if (!chars || len <= 0) return {};

    std::string out;
    out.reserve(static_cast<size_t>(len));
    for (int32_t i = 0; i < len; ++i) {
        uint32_t cp = static_cast<uint32_t>(chars[i]);
        if (cp >= 0xD800u && cp <= 0xDBFFu) {
            if ((i + 1) < len) {
                const uint32_t lo = static_cast<uint32_t>(chars[i + 1]);
                if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                    cp = 0x10000u + (((cp - 0xD800u) << 10u) | (lo - 0xDC00u));
                    ++i;
                } else {
                    cp = 0xFFFDu; // Lone high surrogate -> U+FFFD
                }
            } else {
                cp = 0xFFFDu; // Trailing lone high surrogate -> U+FFFD
            }
        } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
            cp = 0xFFFDu; // Lone low surrogate -> U+FFFD
        }

        if (cp < 0x80u) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800u) {
            out.push_back(static_cast<char>(0xC0u | (cp >> 6u)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else if (cp < 0x10000u) {
            out.push_back(static_cast<char>(0xE0u | (cp >> 12u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        } else {
            out.push_back(static_cast<char>(0xF0u | (cp >> 18u)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 12u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | ((cp >> 6u) & 0x3Fu)));
            out.push_back(static_cast<char>(0x80u | (cp & 0x3Fu)));
        }
    }
    return out;
}

[[nodiscard]] inline Il2CppString* AllocManagedString(const char* data, size_t len) noexcept {
    if (!data) {
        len = 0u;
    }
    if (len > 0x7FFFFFFFu) {
        return nullptr;
    }
    const Exports& ex = GetExports();
    if (!ex.il2cpp_string_new_len) return nullptr;
    return ex.il2cpp_string_new_len(data ? data : "", static_cast<uint32_t>(len));
}

// -----------------------------------------------------------------------------
// Call-Scoped GC Root Storage for Temporary Managed Arguments
//   - Capacity == 0 or Capacity == 1: zero GC-handle round-trips (no subsequent
//     managed allocation occurs before the callee receives the sole string).
//   - Capacity >= 2: roots the first (Capacity - 1) temporary strings across
//     subsequent AllocManagedString allocations in the same argument pack.
// -----------------------------------------------------------------------------
template <size_t Capacity = 16>
struct MarshalScope {
    static constexpr size_t kRootSlots = (Capacity > 1u) ? (Capacity - 1u) : 0u;

    std::array<GcRoot<Il2CppString>, kRootSlots> roots{};
    size_t                                       count = 0;

    [[nodiscard]] Il2CppString* AllocTempString(const char* data, size_t len) noexcept {
        Il2CppString* str = AllocManagedString(data, len);
        if (str && count < kRootSlots) {
            roots[count++].Reset(str);
        }
        return str;
    }
};

template <>
struct MarshalScope<0> {
    [[nodiscard]] Il2CppString* AllocTempString(const char* data, size_t len) noexcept {
        return AllocManagedString(data, len);
    }
};

template <>
struct MarshalScope<1> {
    [[nodiscard]] Il2CppString* AllocTempString(const char* data, size_t len) noexcept {
        return AllocManagedString(data, len);
    }
};

// -----------------------------------------------------------------------------
// Runtime Invoke Argument Marshaling (il2cpp_runtime_invoke params[])
//   - VM GC-object pointers (Il2CppObject*, Il2CppString*, etc.) pass directly.
//   - Non-VM pointers (void*, int*, etc. for System.IntPtr / T*) pass &arg.
// -----------------------------------------------------------------------------
template <typename T, size_t N>
[[nodiscard]] inline void* MarshalRuntimeArg(const T& arg, MarshalScope<N>& storage) noexcept {
    using Decayed = std::decay_t<T>;
    if constexpr (ManagedHandle<Decayed>) {
        (void)storage;
        return ToRawHandle(arg);
    } else if constexpr (IsGcSmartHandleV<Decayed>) {
        (void)storage;
        return reinterpret_cast<void*>(arg.Get());
    } else if constexpr (std::is_same_v<Decayed, std::nullptr_t>) {
        (void)storage;
        return nullptr;
    } else if constexpr (std::is_same_v<Decayed, const char*> || std::is_same_v<Decayed, char*>) {
        const char* cstr = arg;
        if (!cstr) return nullptr;
        return static_cast<void*>(storage.AllocTempString(cstr, std::strlen(cstr)));
    } else if constexpr (std::is_same_v<std::remove_cvref_t<T>, std::string_view> ||
                         std::is_same_v<std::remove_cvref_t<T>, std::string>) {
        return static_cast<void*>(storage.AllocTempString(arg.data(), arg.size()));
    } else if constexpr (IsVmManagedObjectPtrV<Decayed>) {
        (void)storage;
        return reinterpret_cast<void*>(
            const_cast<std::remove_const_t<std::remove_pointer_t<Decayed>>*>(arg));
    } else {
        (void)storage;
        return const_cast<void*>(static_cast<const void*>(std::addressof(arg)));
    }
}

// -----------------------------------------------------------------------------
// Direct Native Call Argument Marshaling (MethodInfo::methodPointer)
// -----------------------------------------------------------------------------
template <typename T, size_t N>
[[nodiscard]] inline auto MarshalDirectArg(T&& arg, MarshalScope<N>& storage) noexcept {
    using Decayed = std::decay_t<T>;
    if constexpr (ManagedHandle<Decayed>) {
        (void)storage;
        return arg.Raw();
    } else if constexpr (IsGcSmartHandleV<Decayed>) {
        (void)storage;
        return arg.Get();
    } else if constexpr (std::is_same_v<Decayed, std::nullptr_t>) {
        (void)storage;
        return static_cast<void*>(nullptr);
    } else if constexpr (std::is_same_v<Decayed, const char*> || std::is_same_v<Decayed, char*>) {
        const char* cstr = arg;
        if (!cstr) return static_cast<Il2CppString*>(nullptr);
        return storage.AllocTempString(cstr, std::strlen(cstr));
    } else if constexpr (std::is_same_v<std::remove_cvref_t<T>, std::string_view> ||
                         std::is_same_v<std::remove_cvref_t<T>, std::string>) {
        return storage.AllocTempString(arg.data(), arg.size());
    } else {
        (void)storage;
        return std::forward<T>(arg);
    }
}

template <typename T>
[[nodiscard]] inline auto MarshalDirectArg(T&& arg) noexcept {
    MarshalScope<0> scope;
    return MarshalDirectArg(std::forward<T>(arg), scope);
}

// -----------------------------------------------------------------------------
// DirectCallParamStage<ParamT, N>: Signature-aware direct-call parameter staging
// Supports ByRef C# `ref`/`out`/`in` parameters declared in BoundMethod<Ret(Args...)>:
//   - Mutable `ManagedHandle&` -> passes `RawPtr*` (&rawSlot) + writes back `H`
//   - Mutable `std::string&`   -> passes `Il2CppString**` + writes back UTF-8
//   - `T&` / `const T&` (value/struct/pointer refs) -> passes `Clean*` (&arg)
//   - All by-value / const-handle-ref / string-like inputs -> MarshalDirectArg
// -----------------------------------------------------------------------------
template <typename ParamT, size_t N, typename Enable = void>
struct DirectCallParamStage {
    ParamT           ref;
    MarshalScope<N>& scope;

    constexpr DirectCallParamStage(ParamT r, MarshalScope<N>& s) noexcept
        : ref(std::forward<ParamT>(r)), scope(s) {}

    [[nodiscard]] auto Pass() noexcept {
        return MarshalDirectArg(std::forward<ParamT>(ref), scope);
    }
    constexpr void Commit() noexcept {}
};

// Mutable ManagedHandle& (e.g. `out GameObject`, `ref Sx::String`)
template <typename ParamT, size_t N>
struct DirectCallParamStage<
    ParamT,
    N,
    std::enable_if_t<std::is_lvalue_reference_v<ParamT> &&
                     !std::is_const_v<std::remove_reference_t<ParamT>> &&
                     ManagedHandle<std::remove_cvref_t<ParamT>>>> {
    using HandleT  = std::remove_cvref_t<ParamT>;
    using RawPtr   = decltype(std::declval<const HandleT&>().Raw());
    using RawNoCvP = std::remove_const_t<std::remove_pointer_t<RawPtr>>*;

    HandleT* target  = nullptr;
    RawPtr   rawSlot = nullptr;

    DirectCallParamStage(ParamT arg, MarshalScope<N>& /*scope*/) noexcept
        : target(std::addressof(arg)), rawSlot(arg.Raw()) {}

    [[nodiscard]] RawPtr* Pass() noexcept { return &rawSlot; }

    void Commit() noexcept {
        if (target) {
            *target = FromRawHandle<HandleT>(
                reinterpret_cast<void*>(const_cast<RawNoCvP>(rawSlot)));
        }
    }
};

// Mutable std::string& (e.g. `out string`, `ref string`)
template <typename ParamT, size_t N>
struct DirectCallParamStage<
    ParamT,
    N,
    std::enable_if_t<std::is_same_v<ParamT, std::string&>>> {
    std::string*  target  = nullptr;
    Il2CppString* rawSlot = nullptr;

    DirectCallParamStage(std::string& arg, MarshalScope<N>& scope) noexcept
        : target(std::addressof(arg)),
          rawSlot(scope.AllocTempString(arg.data(), arg.size())) {}

    [[nodiscard]] Il2CppString** Pass() noexcept { return &rawSlot; }

    void Commit() {
        if (target) {
            *target = ManagedStringToUtf8(rawSlot);
        }
    }
};

// Value / struct / pointer lvalue references (`int32_t&`, `const Vector3&`, `Il2CppObject*&`, `void*&`)
template <typename ParamT, size_t N>
struct DirectCallParamStage<
    ParamT,
    N,
    std::enable_if_t<std::is_lvalue_reference_v<ParamT> &&
                     !ManagedHandle<std::remove_cvref_t<ParamT>> &&
                     !IsGcSmartHandleV<std::remove_cvref_t<ParamT>> &&
                     !IsStringLikeArgV<ParamT>>> {
    using BaseT = std::remove_cv_t<std::remove_reference_t<ParamT>>;

    BaseT* ptr = nullptr;

    DirectCallParamStage(ParamT arg, MarshalScope<N>& /*scope*/) noexcept
        : ptr(const_cast<BaseT*>(std::addressof(arg))) {}

    [[nodiscard]] BaseT* Pass() noexcept { return ptr; }
    constexpr void Commit() noexcept {}
};

// -----------------------------------------------------------------------------
// Return Value Unwrapping (Direct & il2cpp_runtime_invoke)
//   On Windows x64/x86 (MSVC & clang-cl ABI), non-aggregate C++ structs of size
//   1, 2, 4, or 8 bytes use a hidden sret pointer in RCX / [ESP+4], whereas
//   IL2CPP's generated C POD structs return in AL / AX / EAX / RAX (EDX:EAX).
//   Mapping 1/2/4/8B trivially-copyable non-handle value structs to uint8_t..uint64_t
//   aligns C++ direct calls with IL2CPP's native register return ABI.
// -----------------------------------------------------------------------------
template <typename R>
inline constexpr bool IsWinSmallStructDirectReturnV =
#if SX_PLATFORM_WINDOWS && (SX_ARCH_X64 || SX_ARCH_X86)
    !std::is_reference_v<R> &&
    !ManagedHandle<std::remove_cvref_t<R>> &&
    !IsGcSmartHandleV<std::remove_cvref_t<R>> &&
    !std::is_same_v<std::remove_cvref_t<R>, std::string> &&
    std::is_class_v<std::remove_cvref_t<R>> &&
    std::is_trivially_copyable_v<std::remove_cvref_t<R>> &&
    (sizeof(std::remove_cvref_t<R>) == 1u ||
     sizeof(std::remove_cvref_t<R>) == 2u ||
     sizeof(std::remove_cvref_t<R>) == 4u ||
     sizeof(std::remove_cvref_t<R>) == 8u);
#else
    false;
#endif

template <typename R>
struct DirectReturnType {
    using Decayed = std::remove_cvref_t<R>;
    static constexpr auto Deduce() noexcept {
        if constexpr (std::is_void_v<Decayed>) {
            return static_cast<void*>(nullptr);
        } else if constexpr (ManagedHandle<Decayed>) {
            return static_cast<decltype(std::declval<const Decayed&>().Raw())*>(nullptr);
        } else if constexpr (std::is_same_v<Decayed, std::string>) {
            return static_cast<Il2CppString**>(nullptr);
        } else if constexpr (IsWinSmallStructDirectReturnV<R>) {
            if constexpr (sizeof(Decayed) == 1u) {
                return static_cast<uint8_t*>(nullptr);
            } else if constexpr (sizeof(Decayed) == 2u) {
                return static_cast<uint16_t*>(nullptr);
            } else if constexpr (sizeof(Decayed) == 4u) {
                return static_cast<uint32_t*>(nullptr);
            } else {
                return static_cast<uint64_t*>(nullptr);
            }
        } else {
            return static_cast<R*>(nullptr);
        }
    }
    using Type = std::conditional_t<
        std::is_void_v<Decayed>,
        void,
        std::remove_pointer_t<decltype(Deduce())>>;
};

template <typename R>
using DirectReturnTypeT = typename DirectReturnType<R>::Type;

template <typename R, typename NativeRet>
inline R UnwrapDirectReturn(NativeRet&& rawRet) {
    using Decayed = std::remove_cvref_t<R>;
    if constexpr (ManagedHandle<Decayed>) {
        using NonConstPtr = std::remove_const_t<std::remove_pointer_t<std::decay_t<NativeRet>>>*;
        return FromRawHandle<Decayed>(reinterpret_cast<void*>(const_cast<NonConstPtr>(rawRet)));
    } else if constexpr (std::is_same_v<Decayed, std::string>) {
        return ManagedStringToUtf8(reinterpret_cast<Il2CppString*>(rawRet));
    } else if constexpr (IsWinSmallStructDirectReturnV<R>) {
        static_assert(sizeof(std::decay_t<NativeRet>) == sizeof(Decayed));
        Decayed out{};
        std::memcpy(static_cast<void*>(&out), static_cast<const void*>(&rawRet), sizeof(Decayed));
        return out;
    } else {
        return std::forward<NativeRet>(rawRet);
    }
}

template <typename R>
inline R UnwrapRuntimeReturn(Il2CppObject* retObj) {
    using Decayed = std::remove_cvref_t<R>;
    if constexpr (std::is_void_v<Decayed>) {
        (void)retObj;
        return;
    } else if constexpr (NullableTraits<Decayed>::kIsNullable) {
        return NullableTraits<Decayed>::Unbox(retObj);
    } else if constexpr (ManagedHandle<Decayed>) {
        return FromRawHandle<Decayed>(retObj);
    } else if constexpr (std::is_same_v<Decayed, std::string>) {
        return ManagedStringToUtf8(reinterpret_cast<Il2CppString*>(retObj));
    } else if constexpr (IsVmManagedObjectPtrV<Decayed>) {
        return reinterpret_cast<R>(retObj);
    } else {
        if (!retObj) return R{};
        const Exports& ex = GetExports();
        if (!ex.il2cpp_object_unbox) return R{};
        void* unboxed = ex.il2cpp_object_unbox(retObj);
        if (!unboxed) return R{};
        R value{};
        std::memcpy(static_cast<void*>(&value), unboxed, sizeof(R));
        return value;
    }
}

} // namespace Sx::Detail
