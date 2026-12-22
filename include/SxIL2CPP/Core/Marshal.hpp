#pragma once

#include "Exports.hpp"
#include "GcHandle.hpp"
#include "Types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace Sx::Detail {

// -----------------------------------------------------------------------------
// Traits for GcRoot / GcPinned & C++ String-Like Arguments
// -----------------------------------------------------------------------------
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
    using RawPtr = decltype(h.Raw());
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
        return reinterpret_cast<Il2CppObject*>(
            const_cast<std::remove_const_t<std::remove_pointer_t<Decayed>>*>(obj));
    } else {
        return reinterpret_cast<Il2CppObject*>(obj.Raw());
    }
}

// -----------------------------------------------------------------------------
// Managed String <-> UTF-8 Conversion Helpers
// -----------------------------------------------------------------------------
[[nodiscard]] inline std::string ManagedStringToUtf8(Il2CppString* str) {
    if (!str) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_string_length || !ex.il2cpp_string_chars) return {};

    const int32_t len = ex.il2cpp_string_length(str);
    const Il2CppChar* chars = ex.il2cpp_string_chars(str);
    if (!chars || len <= 0) return {};

    std::string out;
    out.reserve(static_cast<size_t>(len));
    for (int32_t i = 0; i < len; ++i) {
        uint32_t cp = static_cast<uint32_t>(chars[i]);
        if (cp >= 0xD800u && cp <= 0xDBFFu && (i + 1) < len) {
            const uint32_t lo = static_cast<uint32_t>(chars[i + 1]);
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                cp = 0x10000u + (((cp - 0xD800u) << 10u) | (lo - 0xDC00u));
                ++i;
            }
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
    const Exports& ex = GetExports();
    if (!ex.il2cpp_string_new_len) return nullptr;
    return ex.il2cpp_string_new_len(data ? data : "", static_cast<uint32_t>(len));
}

// -----------------------------------------------------------------------------
// Call-Scoped GC Root Storage for Temporary Managed Arguments
// Zero-overhead empty struct when Capacity == 0 (calls with no string args).
// -----------------------------------------------------------------------------
template <size_t Capacity = 16>
struct MarshalScope {
    std::array<GcRoot<Il2CppString>, Capacity> roots{};
    size_t count = 0;

    [[nodiscard]] Il2CppString* AllocTempString(const char* data, size_t len) noexcept {
        Il2CppString* str = AllocManagedString(data, len);
        if (str && count < Capacity) {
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

// -----------------------------------------------------------------------------
// Runtime Invoke Argument Marshaling (il2cpp_runtime_invoke params[])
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
    } else if constexpr (std::is_pointer_v<Decayed>) {
        (void)storage;
        return reinterpret_cast<void*>(
            const_cast<std::remove_const_t<std::remove_pointer_t<Decayed>>*>(arg));
    } else {
        (void)storage;
        return const_cast<void*>(static_cast<const void*>(&arg));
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
// Return Value Unwrapping (Direct & il2cpp_runtime_invoke)
// -----------------------------------------------------------------------------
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
    } else if constexpr (ManagedHandle<Decayed>) {
        return FromRawHandle<Decayed>(retObj);
    } else if constexpr (std::is_same_v<Decayed, std::string>) {
        return ManagedStringToUtf8(reinterpret_cast<Il2CppString*>(retObj));
    } else if constexpr (std::is_pointer_v<Decayed>) {
        return reinterpret_cast<R>(retObj);
    } else {
        if (!retObj) return R{};
        const Exports& ex = GetExports();
        if (!ex.il2cpp_object_unbox) return R{};
        void* unboxed = ex.il2cpp_object_unbox(retObj);
        if (!unboxed) return R{};
        R value{};
        std::memcpy(&value, unboxed, sizeof(R));
        return value;
    }
}

} // namespace Sx::Detail
