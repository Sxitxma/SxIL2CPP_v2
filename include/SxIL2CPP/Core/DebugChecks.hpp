#pragma once

#include "Exports.hpp"
#include "Log.hpp"
#include "Marshal.hpp"
#include "Result.hpp"
#include "RuntimeLayout.hpp"
#include "ThreadGuard.hpp"
#include "Types.hpp"
#include "../API/Class.hpp"
#include "../API/Method.hpp"
#include "../API/Type.hpp"
#include "../Platform/Platform.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace Sx::System {
template <typename>
struct Nullable;
struct Vector2;
} // namespace Sx::System

namespace Sx::Dispatcher {

// Forward declarations keep DebugChecks.hpp thin (avoids pulling <functional> from UnityDispatcher.hpp).
[[nodiscard]] bool HasMainThread() noexcept;
[[nodiscard]] bool IsMainThread() noexcept;

} // namespace Sx::Dispatcher

namespace Sx::Debug {

// -----------------------------------------------------------------------------
// CallMode: Controls how VerifyDirectCallAbi<Ret(Args...)> interprets `this`
// -----------------------------------------------------------------------------
enum class CallMode : uint8_t {
    // Full native direct-call signature (excluding trailing const MethodInfo*):
    // instance methods expect leading `this` pointer/handle in Args[0] (ParamCount + 1);
    // static methods expect exactly ParamCount args.
    Direct = 0,

    // Managed parameters only (no explicit `this` in Args...); asserts !method.IsStatic().
    // Matches BoundMethod<Ret(Args...)>::CallDirect and MirrorMethod<Ret(Args...)>::CallDirect.
    Instance,

    // Managed parameters only; asserts method.IsStatic().
    // Matches BoundMethod<Ret(Args...)>::CallDirectStatic and MirrorMethod<Ret(Args...)>::CallDirectStatic.
    Static,
};

// -----------------------------------------------------------------------------
// Diagnostic reporters invoked by SX_CHECK_* macros on one-shot failure paths
// -----------------------------------------------------------------------------
inline void ReportUnattachedThread(const char* file, int line) noexcept {
    SX_LOG_ERROR("DebugChecks",
                 "IL2CPP call on unattached thread (%s:%d). Attach with Sx::ThreadGuard first.",
                 file ? file : "<unknown>",
                 line);
}

inline void ReportWrongThread(const char* file, int line) noexcept {
    SX_LOG_WARN("DebugChecks",
                "Unity main-thread API called off the registered main thread (%s:%d). "
                "Use Sx::Dispatcher::Post/RunSync.",
                file ? file : "<unknown>",
                line);
}

inline void ReportNullHandle(const char* what, const char* file, int line) noexcept {
    SX_LOG_WARN("DebugChecks",
                "Null handle dereference detected for '%s' (%s:%d).",
                (what && what[0] != '\0') ? what : "<unnamed>",
                file ? file : "<unknown>",
                line);
}

namespace Detail {

template <typename T>
[[nodiscard]] constexpr bool IsNullHandle(const T& v) noexcept {
    using Clean = std::remove_cvref_t<T>;
    if constexpr (std::is_same_v<Clean, std::nullptr_t>) {
        return true;
    } else if constexpr (std::is_pointer_v<Clean>) {
        return v == nullptr;
    } else if constexpr (ManagedHandle<Clean>) {
        return v.Raw() == nullptr;
    } else {
        return !static_cast<bool>(v);
    }
}

[[nodiscard]] inline TypeEnum ResolveEnumBaseKind(Class enumCls) noexcept {
    if (!enumCls.Valid()) return TypeEnum::I4;
    const Exports& ex = GetExports();
    if (ex.il2cpp_class_enum_basetype) {
        if (const Il2CppType* baseType = ex.il2cpp_class_enum_basetype(enumCls.Raw())) {
            const TypeEnum k = Type(baseType).Kind();
            if (k != TypeEnum::End) return k;
        }
    }
    if (ex.il2cpp_class_value_size) {
        uint32_t align = 0;
        const int32_t sz = ex.il2cpp_class_value_size(enumCls.Raw(), &align);
        switch (sz) {
            case 1: return TypeEnum::U1;
            case 2: return TypeEnum::I2;
            case 4: return TypeEnum::I4;
            case 8: return TypeEnum::I8;
            default: break;
        }
    }
    return TypeEnum::I4;
}

[[nodiscard]] inline size_t QueryManagedValueSize(Class valueCls, bool& outExact) noexcept {
    outExact = false;
    if (!valueCls.Valid()) return 0;
    const Exports& ex = GetExports();
    if (ex.il2cpp_class_value_size) {
        uint32_t align = 0;
        const int32_t sz = ex.il2cpp_class_value_size(valueCls.Raw(), &align);
        if (sz > 0) {
            outExact = true;
            return static_cast<size_t>(sz);
        }
    }
    const int32_t instSize = valueCls.InstanceSize();
    const uint32_t hdr = Layout().objectHeaderSize;
    if (instSize > static_cast<int32_t>(hdr)) {
        return static_cast<size_t>(instSize - static_cast<int32_t>(hdr));
    }
    return 0;
}

template <typename T>
inline constexpr bool IsCharPointerV =
    std::is_same_v<std::decay_t<T>, const char*> ||
    std::is_same_v<std::decay_t<T>, char*>;

template <typename T>
struct IsSysVx64SseNullableMismatch : std::false_type {};

template <typename U>
struct IsSysVx64SseNullableMismatch<::Sx::System::Nullable<U>>
    : std::bool_constant<sizeof(::Sx::System::Nullable<U>) == 16u &&
                         sizeof(U) == 8u &&
                         (std::is_floating_point_v<U> ||
                          std::is_same_v<std::remove_cv_t<U>, ::Sx::System::Vector2>)> {};

template <typename T>
inline constexpr bool IsSysVx64SseNullableMismatchV =
    IsSysVx64SseNullableMismatch<std::remove_cvref_t<T>>::value;

template <typename T>
concept CompleteType = requires { sizeof(T); };

// Validates a non-ByRef C++ type T against a managed IL2CPP Type (ignoring ByRef).
// slotIndex == -1 indicates return value; >= 0 indicates 0-based managed parameter index.
template <typename T>
[[nodiscard]] inline Result<void, Error> CheckTypeCore(Type managedType,
                                                       int slotIndex,
                                                       bool isReturn) noexcept {
    const char* const slotLabel = isReturn ? "return" : "param";
    const int         idx       = isReturn ? 0 : slotIndex;

    if (!managedType.Valid()) {
        return Result<void, Error>::Failure(
            Error::Formatted(ErrorCode::AbiMismatch,
                             "Invalid managed type metadata",
                             "%s[%d]: null Il2CppType metadata",
                             slotLabel,
                             idx));
    }

    // Handle void explicitly
    const TypeEnum rawKind = managedType.Kind();
    if constexpr (std::is_void_v<T>) {
        if (rawKind == TypeEnum::Void) {
            return Result<void, Error>::Success();
        }
        return Result<void, Error>::Failure(
            Error::Formatted(ErrorCode::AbiMismatch,
                             "Return type mismatch (void vs non-void)",
                             "%s: C++ void does not match managed TypeEnum 0x%02X",
                             slotLabel,
                             static_cast<unsigned>(rawKind)));
    } else {
        if (rawKind == TypeEnum::Void) {
            return Result<void, Error>::Failure(
                Error::Formatted(ErrorCode::AbiMismatch,
                                 "Return type mismatch (non-void vs void)",
                                 "%s: C++ non-void (size %zu) does not match managed Void",
                                 slotLabel,
                                 sizeof(std::remove_cvref_t<T>)));
        }

        using Clean   = std::remove_cvref_t<T>;
        using Decayed = std::decay_t<T>;

        constexpr bool isManagedHandle = ManagedHandle<Decayed>;
        constexpr bool isGcSmart       = Sx::Detail::IsGcSmartHandleV<Decayed>;
        constexpr bool isNullPtr       = std::is_same_v<Decayed, std::nullptr_t>;
        constexpr bool isStringLike    = Sx::Detail::IsStringLikeArgV<T>;
        constexpr bool isRawPtr        = std::is_pointer_v<Decayed> && !IsCharPointerV<T>;
        constexpr bool isBool          = std::is_same_v<Clean, bool>;
        constexpr bool isFloat         = std::is_floating_point_v<Clean>;
        constexpr bool isEnum          = std::is_enum_v<Clean>;
        constexpr bool isIntegral      = (std::is_integral_v<Clean> && !isBool) || isEnum;
        constexpr bool isValueStruct   = std::is_class_v<Clean> &&
                                         !isManagedHandle &&
                                         !isGcSmart &&
                                         !isStringLike;

        // C++ references to non-marshaled types (e.g. const Vector3&) pass a pointer in C++ ABI
        // rather than a by-value struct/primitive! Catch this when managed param is NOT ByRef.
        if constexpr (std::is_reference_v<T> && !isManagedHandle && !isGcSmart && !isStringLike) {
            return Result<void, Error>::Failure(
                Error::Formatted(ErrorCode::AbiMismatch,
                                 "C++ reference bound to non-ByRef managed parameter",
                                 "%s[%d]: C++ reference type requires managed ByRef (ref/out/in)",
                                 slotLabel,
                                 idx));
        } else {

        // Unwrap managed enums to their underlying integer TypeEnum
        TypeEnum kind = rawKind;
        if (kind == TypeEnum::Enum || ((kind == TypeEnum::ValueType) && managedType.IsEnum())) {
            kind = ResolveEnumBaseKind(managedType.GetClass());
        }

        switch (kind) {
            case TypeEnum::Boolean: {
                if constexpr (isBool && sizeof(Clean) == 1) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "Boolean ABI mismatch",
                                         "%s[%d]: expected bool (1B) for Boolean, got C++ size %zu",
                                         slotLabel,
                                         idx,
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::I1:
            case TypeEnum::U1: {
                if constexpr (isIntegral && sizeof(Clean) == 1) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "8-bit integer ABI mismatch",
                                         "%s[%d]: expected 1B integer for I1/U1, got C++ size %zu",
                                         slotLabel,
                                         idx,
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::Char:
            case TypeEnum::I2:
            case TypeEnum::U2: {
                if constexpr (isIntegral && sizeof(Clean) == 2) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "16-bit integer/char ABI mismatch",
                                         "%s[%d]: expected 2B integer/char16_t, got C++ size %zu",
                                         slotLabel,
                                         idx,
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::I4:
            case TypeEnum::U4: {
                if constexpr (isIntegral && sizeof(Clean) == 4) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "32-bit integer ABI mismatch",
                                         "%s[%d]: expected 4B integer/enum for I4/U4, got %s (%zuB)",
                                         slotLabel,
                                         idx,
                                         isFloat ? "float/double" : "non-4B-int",
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::I8:
            case TypeEnum::U8: {
                if constexpr (isIntegral && sizeof(Clean) == 8) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "64-bit integer ABI mismatch",
                                         "%s[%d]: expected 8B integer/enum for I8/U8, got %s (%zuB)",
                                         slotLabel,
                                         idx,
                                         isFloat ? "float/double" : "non-8B-int",
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::R4: {
                if constexpr (isFloat && sizeof(Clean) == 4) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "Single (float) ABI mismatch",
                                         "%s[%d]: expected float (4B FP) for R4, got %s (%zuB)",
                                         slotLabel,
                                         idx,
                                         isFloat ? "double" : "non-FP",
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::R8: {
                if constexpr (isFloat && sizeof(Clean) == 8) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "Double ABI mismatch",
                                         "%s[%d]: expected double (8B FP) for R8, got %s (%zuB)",
                                         slotLabel,
                                         idx,
                                         isFloat ? "float" : "non-FP",
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::I:
            case TypeEnum::U:
            case TypeEnum::Ptr:
            case TypeEnum::FnPtr: {
                if constexpr (isRawPtr || isNullPtr || (isIntegral && sizeof(Clean) == sizeof(void*))) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "Native pointer/IntPtr ABI mismatch",
                                         "%s[%d]: expected %zuB pointer/intptr_t, got C++ size %zu",
                                         slotLabel,
                                         idx,
                                         sizeof(void*),
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::String: {
                if constexpr (isManagedHandle || isGcSmart || isNullPtr || isStringLike) {
                    return Result<void, Error>::Success();
                } else if constexpr (isRawPtr) {
                    using Pointee = std::remove_cv_t<std::remove_pointer_t<Decayed>>;
                    if constexpr (!std::is_arithmetic_v<Pointee>) {
                        return Result<void, Error>::Success();
                    } else {
                        return Result<void, Error>::Failure(
                            Error::Formatted(ErrorCode::AbiMismatch,
                                             "Managed String ABI mismatch",
                                             "%s[%d]: expected String handle/Il2CppString*/string-like, got %zuB",
                                             slotLabel,
                                             idx,
                                             sizeof(Clean)));
                    }
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "Managed String ABI mismatch",
                                         "%s[%d]: expected String handle/Il2CppString*/string-like, got %zuB",
                                         slotLabel,
                                         idx,
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::Object: {
                if constexpr (isManagedHandle || isGcSmart || isNullPtr || isStringLike || isRawPtr) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "Managed Object ABI mismatch",
                                         "%s[%d]: expected ManagedHandle/pointer for Object, got %zuB value",
                                         slotLabel,
                                         idx,
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::Class:
            case TypeEnum::SzArray:
            case TypeEnum::Array: {
                if constexpr (isManagedHandle || isGcSmart || isNullPtr || isRawPtr) {
                    return Result<void, Error>::Success();
                } else {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "Managed reference ABI mismatch",
                                         "%s[%d]: expected ManagedHandle/pointer for ref type, got %zuB",
                                         slotLabel,
                                         idx,
                                         sizeof(Clean)));
                }
            }

            case TypeEnum::GenericInst: {
                if (!managedType.IsValueType()) {
                    if constexpr (isManagedHandle || isGcSmart || isNullPtr || isRawPtr) {
                        return Result<void, Error>::Success();
                    } else {
                        return Result<void, Error>::Failure(
                            Error::Formatted(ErrorCode::AbiMismatch,
                                             "Generic reference ABI mismatch",
                                             "%s[%d]: expected ManagedHandle/pointer for generic ref type",
                                             slotLabel,
                                             idx));
                    }
                }
                [[fallthrough]];
            }

            case TypeEnum::ValueType:
            case TypeEnum::TypedByRef: {
                if constexpr (!isValueStruct) {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "ValueType struct ABI mismatch",
                                         "%s[%d]: expected by-value C++ struct for ValueType, got %zuB",
                                         slotLabel,
                                         idx,
                                         sizeof(Clean)));
                } else if constexpr (!std::is_trivially_copyable_v<Clean>) {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "Non-trivially-copyable struct across C ABI",
                                         "%s[%d]: C++ struct (%zuB) must be trivially copyable",
                                         slotLabel,
                                         idx,
                                         sizeof(Clean)));
                } else {
#if (SX_PLATFORM_LINUX || SX_PLATFORM_ANDROID) && SX_ARCH_X64
                    if constexpr (IsSysVx64SseNullableMismatchV<Clean>) {
                        if (!managedType.IsByRef()) {
                            return Result<void, Error>::Failure(
                                Error::Formatted(
                                    ErrorCode::AbiMismatch,
                                    "SysV x86_64 16B float Nullable<T> register class mismatch",
                                    "%s[%d]: 16B Nullable<T> byte storage passes in INTEGER regs on SysV x64 while IL2CPP uses SSE (use TryInvoke/RuntimeInvoke or NullableCoreFX/NullableMono)",
                                    slotLabel,
                                    idx));
                        }
                    }
#endif
                    bool exactSize = false;
                    const size_t managedSize = QueryManagedValueSize(managedType.GetClass(), exactSize);
                    if (managedSize > 0) {
                        if ((exactSize && sizeof(Clean) != managedSize) ||
                            (!exactSize && sizeof(Clean) > managedSize)) {
                            return Result<void, Error>::Failure(
                                Error::Formatted(ErrorCode::AbiMismatch,
                                                 "ValueType size mismatch",
                                                 "%s[%d]: C++ struct is %zuB but managed ValueType is %zuB",
                                                 slotLabel,
                                                 idx,
                                                 sizeof(Clean),
                                                 managedSize));
                        }
                    }
                    return Result<void, Error>::Success();
                }
            }

            case TypeEnum::Var:
            case TypeEnum::MVar:
                return Result<void, Error>::Failure(
                    Error::Formatted(ErrorCode::Unsupported,
                                     "Open generic type parameter cannot be direct-called",
                                     "%s[%d]: uninstantiated generic parameter (TypeEnum 0x%02X)",
                                     slotLabel,
                                     idx,
                                     static_cast<unsigned>(kind)));

            default:
                return Result<void, Error>::Success();
        }
        }
    }
}

// Validates a parameter (including ByRef indirection rules).
// When allowStagedHandleRef is true (CallMode::Instance / CallMode::Static for BoundMethod / MirrorMethod),
// mutable ManagedHandle& and mutable std::string& are staged as Il2CppObject** / Il2CppString**.
template <typename T>
[[nodiscard]] inline Result<void, Error> CheckParamAbi(Type managedType,
                                                       int paramIndex,
                                                       bool allowStagedHandleRef = false) noexcept {
    if (!managedType.Valid()) {
        return Result<void, Error>::Failure(
            Error::Formatted(ErrorCode::AbiMismatch,
                             "Invalid parameter metadata",
                             "param[%d]: null Il2CppType",
                             paramIndex));
    }

    if (managedType.IsByRef()) {
        using Decayed = std::decay_t<T>;
        constexpr bool isManagedHandle = ManagedHandle<Decayed>;
        constexpr bool isGcSmart       = Sx::Detail::IsGcSmartHandleV<Decayed>;
        constexpr bool isStringLike    = Sx::Detail::IsStringLikeArgV<T>;
        constexpr bool isMutableLv     = std::is_lvalue_reference_v<T> &&
                                         !std::is_const_v<std::remove_reference_t<T>>;

        if constexpr (isMutableLv && (isManagedHandle || std::is_same_v<T, std::string&>)) {
            if (allowStagedHandleRef) {
                return CheckTypeCore<Decayed>(managedType, paramIndex, false);
            }
            return Result<void, Error>::Failure(
                Error::Formatted(ErrorCode::AbiMismatch,
                                 "Raw Direct call ByRef handle requires pointer",
                                 "param[%d]: raw Method::Invoke ByRef requires Il2CppObject** (use BoundMethod/MirrorMethod for Handle&)",
                                 paramIndex));
        } else if constexpr (std::is_lvalue_reference_v<T> && !isManagedHandle && !isGcSmart && !isStringLike) {
            using Referent = std::remove_cv_t<std::remove_reference_t<T>>;
            if constexpr (!CompleteType<Referent>) {
                return Result<void, Error>::Success();
            } else {
                return CheckTypeCore<Referent>(managedType, paramIndex, false);
            }
        } else if constexpr (std::is_pointer_v<Decayed> && !IsCharPointerV<T>) {
            using Pointee = std::remove_cv_t<std::remove_pointer_t<Decayed>>;
            if constexpr (std::is_void_v<Pointee>) {
                return Result<void, Error>::Success();
            } else if constexpr (!CompleteType<Pointee>) {
                // Opaque pointer (e.g. Il2CppObject* / Il2CppString*) passed to ByRef:
                // reject obvious primitive mismatch, allow opaque struct/object pointers.
                const TypeEnum k = managedType.Kind();
                if (k == TypeEnum::Boolean || k == TypeEnum::Char ||
                    k == TypeEnum::I1 || k == TypeEnum::U1 ||
                    k == TypeEnum::I2 || k == TypeEnum::U2 ||
                    k == TypeEnum::I4 || k == TypeEnum::U4 ||
                    k == TypeEnum::I8 || k == TypeEnum::U8 ||
                    k == TypeEnum::R4 || k == TypeEnum::R8) {
                    return Result<void, Error>::Failure(
                        Error::Formatted(ErrorCode::AbiMismatch,
                                         "Opaque pointer bound to primitive ByRef parameter",
                                         "param[%d]: opaque pointer does not match primitive ref (0x%02X)",
                                         paramIndex,
                                         static_cast<unsigned>(k)));
                }
                return Result<void, Error>::Success();
            } else {
                return CheckTypeCore<Pointee>(managedType, paramIndex, false);
            }
        } else {
            return Result<void, Error>::Failure(
                Error::Formatted(ErrorCode::AbiMismatch,
                                 "ByRef parameter requires pointer or reference",
                                 "param[%d]: managed ByRef (ref/out) requires T* or T&",
                                 paramIndex));
        }
    }

    if (allowStagedHandleRef) {
        using Decayed = std::decay_t<T>;
        constexpr bool isManagedHandle = ManagedHandle<Decayed>;
        constexpr bool isMutableLv     = std::is_lvalue_reference_v<T> &&
                                         !std::is_const_v<std::remove_reference_t<T>>;
        if constexpr (isMutableLv && (isManagedHandle || std::is_same_v<T, std::string&>)) {
            return Result<void, Error>::Failure(
                Error::Formatted(
                    ErrorCode::AbiMismatch,
                    "Mutable ByRef-staged reference bound to non-ByRef managed parameter",
                    "param[%d]: mutable Handle&/std::string& stages Il2CppObject** and requires managed ByRef (use by-value or const&)",
                    paramIndex));
        }
    }

    return CheckTypeCore<T>(managedType, paramIndex, false);
}

// Validates the leading `this` parameter in CallMode::Direct for instance methods.
template <typename ThisArg>
[[nodiscard]] inline Result<void, Error> CheckThisArgAbi(Method m) noexcept {
    using Decayed = std::decay_t<ThisArg>;
    constexpr bool isManagedHandle = ManagedHandle<Decayed>;
    constexpr bool isGcSmart       = Sx::Detail::IsGcSmartHandleV<Decayed>;
    constexpr bool isNullPtr       = std::is_same_v<Decayed, std::nullptr_t>;
    constexpr bool isRawPtr        = std::is_pointer_v<Decayed> && !IsCharPointerV<ThisArg>;
    constexpr bool isRef           = std::is_lvalue_reference_v<ThisArg> &&
                                     !isManagedHandle && !isGcSmart && !Sx::Detail::IsStringLikeArgV<ThisArg>;

    const Class decl = m.DeclaringClass();
    if (decl.Valid() && decl.IsValueType()) {
        // Unboxed ValueType instance methods take `ValueType* __this` in IL2CPP native ABI.
        if constexpr (isRawPtr || isRef || isNullPtr) {
            return Result<void, Error>::Success();
        } else {
            return Result<void, Error>::Failure(
                Error::Formatted(ErrorCode::AbiMismatch,
                                 "ValueType 'this' must be passed by pointer/ref",
                                 "this: ValueType instance method requires T*/void* (not by-value or handle)"));
        }
    }

    if constexpr (isManagedHandle || isGcSmart || isRawPtr || isNullPtr) {
        return Result<void, Error>::Success();
    } else {
        return Result<void, Error>::Failure(
            Error::Formatted(ErrorCode::AbiMismatch,
                             "Instance 'this' must be a pointer or ManagedHandle",
                             "this: expected pointer/ManagedHandle (%zuB), got non-pointer (%zuB)",
                             sizeof(void*),
                             sizeof(std::remove_cvref_t<ThisArg>)));
    }
}

template <typename... Params>
[[nodiscard]] inline Result<void, Error> CheckParamPack(Method m,
                                                        uint32_t offset,
                                                        bool allowStagedHandleRef = false) noexcept {
    if constexpr (sizeof...(Params) == 0) {
        (void)m;
        (void)offset;
        (void)allowStagedHandleRef;
        return Result<void, Error>::Success();
    } else {
        Result<void, Error> res = Result<void, Error>::Success();
        uint32_t idx = offset;
        auto checkOne = [&]<typename P>(std::type_identity<P>) {
            if (!res.Ok()) return;
            res = CheckParamAbi<P>(m.ParamType(idx), static_cast<int>(idx), allowStagedHandleRef);
            ++idx;
        };
        (checkOne(std::type_identity<Params>{}), ...);
        return res;
    }
}

template <typename Ret, typename First, typename... Rest>
[[nodiscard]] inline Result<void, Error> VerifyDirectInstanceWithThis(Method m) noexcept {
    if (auto thisRes = CheckThisArgAbi<First>(m); !thisRes.Ok()) {
        return thisRes;
    }
    return CheckParamPack<Rest...>(m, 0, false);
}

template <typename Signature>
struct AbiVerifier;

template <typename Ret, typename... Args>
struct AbiVerifier<Ret(Args...)> {
    [[nodiscard]] static Result<void, Error> Verify(Method m, CallMode mode) noexcept {
        if (!m.Valid()) {
            return Result<void, Error>::Failure(ErrorCode::NullHandle, "Method handle is null");
        }
        if (m.IsGeneric() && !m.IsInflated()) {
            return Result<void, Error>::Failure(
                ErrorCode::Unsupported, "Cannot direct-call uninflated generic method");
        }

        const bool     isStatic   = m.IsStatic();
        const uint32_t paramCount = m.ParamCount();
        constexpr uint32_t cppArgCount = static_cast<uint32_t>(sizeof...(Args));

        // 1. Validate return type
        const Type retType = m.ReturnType();
        if (retType.IsByRef()) {
            using DecayedRet = std::decay_t<Ret>;
            if constexpr (std::is_lvalue_reference_v<Ret>) {
                using Referent = std::remove_cv_t<std::remove_reference_t<Ret>>;
                if constexpr (CompleteType<Referent>) {
                    if (auto retRes = CheckTypeCore<Referent>(retType, -1, true); !retRes.Ok()) {
                        return retRes;
                    }
                }
            } else if constexpr (std::is_pointer_v<DecayedRet> && !IsCharPointerV<Ret>) {
                using Pointee = std::remove_cv_t<std::remove_pointer_t<DecayedRet>>;
                if constexpr (!std::is_void_v<Pointee> && CompleteType<Pointee>) {
                    if (auto retRes = CheckTypeCore<Pointee>(retType, -1, true); !retRes.Ok()) {
                        return retRes;
                    }
                }
            } else {
                return Result<void, Error>::Failure(
                    Error::Formatted(ErrorCode::AbiMismatch,
                                     "ByRef return requires pointer or reference",
                                     "return: managed ref-return requires T* or T&"));
            }
        } else {
            if (auto retRes = CheckTypeCore<Ret>(retType, -1, true); !retRes.Ok()) {
                return retRes;
            }
        }

        // 2. Validate static vs instance and argument count
        if (mode == CallMode::Instance) {
            if (isStatic) {
                return Result<void, Error>::Failure(
                    Error::Formatted(ErrorCode::AbiMismatch,
                                     "Instance binding used for static method",
                                     "method is static; use CallStatic / CallMode::Static"));
            }
            if (cppArgCount != paramCount) {
                return Result<void, Error>::Failure(
                    Error::Formatted(ErrorCode::AbiMismatch,
                                     "Argument count mismatch",
                                     "instance method expects %u managed param(s), got %u",
                                     paramCount,
                                     cppArgCount));
            }
            return CheckParamPack<Args...>(m, 0, true);
        }

        if (mode == CallMode::Static) {
            if (!isStatic) {
                return Result<void, Error>::Failure(
                    Error::Formatted(ErrorCode::AbiMismatch,
                                     "Static binding used for instance method",
                                     "method is instance; use Call / CallMode::Instance"));
            }
            if (cppArgCount != paramCount) {
                return Result<void, Error>::Failure(
                    Error::Formatted(ErrorCode::AbiMismatch,
                                     "Argument count mismatch",
                                     "static method expects %u managed param(s), got %u",
                                     paramCount,
                                     cppArgCount));
            }
            return CheckParamPack<Args...>(m, 0, true);
        }

        // CallMode::Direct: instance methods require leading `this` (ParamCount + 1), static requires ParamCount.
        if (isStatic) {
            if (cppArgCount != paramCount) {
                return Result<void, Error>::Failure(
                    Error::Formatted(ErrorCode::AbiMismatch,
                                     "Static direct-call argument count mismatch",
                                     "static method expects %u arg(s), got %u (extra 'this'?)",
                                     paramCount,
                                     cppArgCount));
            }
            return CheckParamPack<Args...>(m, 0, false);
        }

        const uint32_t expectedDirect = paramCount + 1u;
        if (cppArgCount != expectedDirect) {
            return Result<void, Error>::Failure(
                Error::Formatted(ErrorCode::AbiMismatch,
                                 "Instance direct-call argument count mismatch",
                                 "instance method expects %u arg(s) (this + %u params), got %u",
                                 expectedDirect,
                                 paramCount,
                                 cppArgCount));
        }

        if constexpr (sizeof...(Args) >= 1) {
            return VerifyDirectInstanceWithThis<Ret, Args...>(m);
        } else {
            return Result<void, Error>::Failure(
                ErrorCode::AbiMismatch, "Instance direct-call missing leading 'this' pointer");
        }
    }
};

} // namespace Detail

// -----------------------------------------------------------------------------
// VerifyDirectCallAbi<Ret(Args...)>(Method m, CallMode mode = CallMode::Direct)
// Cold-path bind-time ABI verification against IL2CPP Method metadata.
// Always callable in both Debug and Release builds.
// -----------------------------------------------------------------------------
template <typename Signature>
[[nodiscard]] inline Result<void, Error> VerifyDirectCallAbi(Method m,
                                                             CallMode mode = CallMode::Direct) noexcept {
    return Detail::AbiVerifier<Signature>::Verify(m, mode);
}

} // namespace Sx::Debug

// -----------------------------------------------------------------------------
// Zero-Overhead Debug Check Macros (controlled by SX_DEBUG_CHECKS in config.h)
// -----------------------------------------------------------------------------
#if SX_DEBUG_CHECKS
    #define SX_CHECK_THREAD_ATTACHED()                                                           \
        do {                                                                                     \
            if (!::Sx::IsThreadAttached()) {                                                     \
                static ::std::atomic<bool> sx_dbg_once_{false};                                  \
                if (!sx_dbg_once_.exchange(true, ::std::memory_order_relaxed)) {                 \
                    ::Sx::Debug::ReportUnattachedThread(__FILE__, __LINE__);                     \
                }                                                                                \
            }                                                                                    \
        } while (0)

    #define SX_CHECK_MAIN_THREAD()                                                               \
        do {                                                                                     \
            if (::Sx::Dispatcher::HasMainThread() && !::Sx::Dispatcher::IsMainThread()) {        \
                static ::std::atomic<bool> sx_dbg_once_{false};                                  \
                if (!sx_dbg_once_.exchange(true, ::std::memory_order_relaxed)) {                 \
                    ::Sx::Debug::ReportWrongThread(__FILE__, __LINE__);                          \
                }                                                                                \
            }                                                                                    \
        } while (0)

    #define SX_CHECK_NON_NULL(ptr, what)                                                         \
        do {                                                                                     \
            if (::Sx::Debug::Detail::IsNullHandle((ptr))) {                                      \
                static ::std::atomic<bool> sx_dbg_once_{false};                                  \
                if (!sx_dbg_once_.exchange(true, ::std::memory_order_relaxed)) {                 \
                    ::Sx::Debug::ReportNullHandle((what), __FILE__, __LINE__);                   \
                }                                                                                \
            }                                                                                    \
        } while (0)
#else
    #define SX_CHECK_THREAD_ATTACHED()   ((void)0)
    #define SX_CHECK_MAIN_THREAD()       ((void)0)
    #define SX_CHECK_NON_NULL(ptr, what) ((void)0)
#endif
