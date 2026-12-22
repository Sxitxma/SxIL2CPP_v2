#pragma once

#include "Exception.hpp"
#include "Field.hpp"
#include "../Core/Marshal.hpp"
#include "../Core/RuntimeLayout.hpp"
#include "../Core/Types.hpp"

#include <cstdint>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

namespace Sx {

class Class;
class Object;
class Type;

namespace Detail {

[[nodiscard]] Il2CppObject* RuntimeInvokeRaw(const MethodInfo* method,
                                             void* instance,
                                             void** params,
                                             Il2CppException** exc) noexcept;
[[nodiscard]] void* ObjectUnboxRaw(Il2CppObject* obj) noexcept;

} // namespace Detail

// -----------------------------------------------------------------------------
// Method: Lightweight value handle wrapping const MethodInfo*
// -----------------------------------------------------------------------------
class Method {
public:
    constexpr Method() noexcept = default;
    constexpr explicit Method(const MethodInfo* raw) noexcept : raw_(raw) {}

    [[nodiscard]] constexpr const MethodInfo* Raw() const noexcept { return raw_; }
    [[nodiscard]] constexpr bool Valid() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr explicit operator bool() const noexcept { return raw_ != nullptr; }
    [[nodiscard]] constexpr bool operator==(const Method&) const noexcept = default;

    // Metadata
    [[nodiscard]] std::string_view Name() const noexcept;
    [[nodiscard]] Sx::Class DeclaringClass() const noexcept;
    [[nodiscard]] Sx::Class GetClass() const noexcept;
    [[nodiscard]] Sx::Type ReturnType() const noexcept;

    [[nodiscard]] uint32_t ParamCount() const noexcept;
    [[nodiscard]] Sx::Type ParamType(uint32_t index) const noexcept;
    [[nodiscard]] std::string_view ParamName(uint32_t index) const noexcept;

    [[nodiscard]] uint32_t Flags() const noexcept;
    [[nodiscard]] uint32_t ImplFlags() const noexcept;

    [[nodiscard]] bool IsStatic() const noexcept;
    [[nodiscard]] bool IsVirtual() const noexcept;
    [[nodiscard]] bool IsAbstract() const noexcept;
    [[nodiscard]] bool IsGeneric() const noexcept;
    [[nodiscard]] bool IsInflated() const noexcept;

    [[nodiscard]] Il2CppMethodPointer MethodPointer() const noexcept;
    [[nodiscard]] uintptr_t VA() const noexcept;
    [[nodiscard]] uintptr_t RVA() const noexcept;

    [[nodiscard]] std::string AccessName() const;
    [[nodiscard]] std::string Pattern() const;
    [[nodiscard]] std::string Dump() const;

    // Reflection conversion
    [[nodiscard]] Sx::Object ReflectionObject() const noexcept;
    [[nodiscard]] static Method FromReflection(Il2CppReflectionMethod* reflectionMethod) noexcept;

    // Direct native call via MethodInfo::methodPointer (always passes trailing MethodInfo*,
    // and automatically prepends dummy `this` on Unity <2021.2 static methods).
    template <typename R, typename... Args>
    R Invoke(Args&&... args) const {
        Il2CppMethodPointer ptr = MethodPointer();
        if (!ptr) {
            if constexpr (!std::is_void_v<R>) {
                return R{};
            } else {
                return;
            }
        }

        constexpr size_t kStrCount =
            (size_t{0} + ... + (Detail::IsStringLikeArgV<Args> ? size_t{1} : size_t{0}));
        Detail::MarshalScope<kStrCount> scope;

        using NativeRet = Detail::DirectReturnTypeT<R>;
        const bool injectDummyThis =
            IsStatic() && Layout().staticMethodHasDummyThis && (sizeof...(Args) == ParamCount());

        if (injectDummyThis) {
            using Fn = NativeRet (*)(void*,
                                     decltype(Detail::MarshalDirectArg(std::forward<Args>(args), scope))...,
                                     const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(ptr);
            if constexpr (std::is_void_v<R>) {
                fn(nullptr, Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., raw_);
                return;
            } else {
                return Detail::UnwrapDirectReturn<R>(
                    fn(nullptr, Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., raw_));
            }
        } else {
            using Fn = NativeRet (*)(decltype(Detail::MarshalDirectArg(std::forward<Args>(args), scope))...,
                                     const MethodInfo*);
            auto fn = reinterpret_cast<Fn>(ptr);
            if constexpr (std::is_void_v<R>) {
                fn(Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., raw_);
                return;
            } else {
                return Detail::UnwrapDirectReturn<R>(
                    fn(Detail::MarshalDirectArg(std::forward<Args>(args), scope)..., raw_));
            }
        }
    }

    // Safe managed invocation via il2cpp_runtime_invoke returning InvokeResult<R>
    template <typename R, typename Obj, typename... Args>
    [[nodiscard]] InvokeResult<R> TryRuntimeInvoke(const Obj& instance, Args&&... args) const {
        if (!raw_) {
            return InvokeResult<R>::Failure();
        }

        Il2CppObject* instPtr = Detail::UnwrapObject(instance);
        Il2CppException* exc = nullptr;
        Il2CppObject* retObj = nullptr;

        if constexpr (sizeof...(Args) == 0) {
            retObj = Detail::RuntimeInvokeRaw(raw_, instPtr, nullptr, &exc);
        } else {
            constexpr size_t kStrCount =
                (size_t{0} + ... + (Detail::IsStringLikeArgV<Args> ? size_t{1} : size_t{0}));
            Detail::MarshalScope<kStrCount> scope;
            void* params[sizeof...(Args)] = { Detail::MarshalRuntimeArg(args, scope)... };
            retObj = Detail::RuntimeInvokeRaw(raw_, instPtr, params, &exc);
        }

        if (exc != nullptr) {
            return InvokeResult<R>::Failure(Sx::Exception(exc));
        }

        using DecayedR = std::remove_cvref_t<R>;
        if constexpr (std::is_void_v<DecayedR>) {
            return InvokeResult<void>::Success();
        } else if constexpr (ManagedHandle<DecayedR> ||
                             std::is_same_v<DecayedR, std::string> ||
                             std::is_pointer_v<DecayedR>) {
            return InvokeResult<R>::Success(Detail::UnwrapRuntimeReturn<R>(retObj));
        } else {
            if (!retObj) {
                return InvokeResult<R>::Success(R{});
            }
            void* unboxed = Detail::ObjectUnboxRaw(retObj);
            if (!unboxed) {
                return InvokeResult<R>::Failure();
            }
            R value{};
            std::memcpy(&value, unboxed, sizeof(R));
            return InvokeResult<R>::Success(std::move(value));
        }
    }

    // Managed invocation via il2cpp_runtime_invoke (returns R{} on exception/failure)
    template <typename R, typename Obj, typename... Args>
    R RuntimeInvoke(const Obj& instance, Args&&... args) const {
        auto res = TryRuntimeInvoke<R>(instance, std::forward<Args>(args)...);
        if constexpr (!std::is_void_v<R>) {
            return res.Ok() ? std::move(res.Value()) : R{};
        }
    }

    // Generic method inflation (thread-safe cached, cleared on Sx::Shutdown())
    [[nodiscard]] Method Inflate(std::span<const Sx::Class> typeArgs) const;

private:
    const MethodInfo* raw_ = nullptr;
};

} // namespace Sx
