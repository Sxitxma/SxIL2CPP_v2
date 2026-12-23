#pragma once

#include "../Platform/Platform.hpp"

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>

// -----------------------------------------------------------------------------
// Opaque IL2CPP VM Handle Forward Declarations (Global C ABI)
// -----------------------------------------------------------------------------
struct Il2CppDomain;
struct Il2CppAssembly;
struct Il2CppImage;
struct Il2CppClass;
struct Il2CppType;
struct FieldInfo;
struct MethodInfo;
struct PropertyInfo;
struct EventInfo;
struct Il2CppObject;
struct Il2CppString;
struct Il2CppArray;
struct Il2CppThread;
struct Il2CppException;
struct Il2CppReflectionType;
struct Il2CppReflectionMethod;
struct Il2CppCustomAttrInfo;
struct Il2CppManagedMemorySnapshot;
struct Il2CppGenericClass;
struct Il2CppGenericInst;
struct Il2CppGenericContext;

using Il2CppChar          = char16_t;
using Il2CppArraySize     = uintptr_t;
using Il2CppGCHandle      = uintptr_t;
using Il2CppMethodPointer = void (*)();

namespace Sx {

// -----------------------------------------------------------------------------
// ManagedHandleTag & ManagedHandle concept
// Base tag inherited by all non-owning GC-object handles (Sx::Object,
// Sx::Exception, Sx::System::String, Array<T>, List<T>, Dictionary<K,V>,
// Delegate, Unity::*, etc.). Preserves pointer size and trivial copyability.
// -----------------------------------------------------------------------------
struct ManagedHandleTag {
    constexpr bool operator==(const ManagedHandleTag&) const noexcept = default;
};

template <typename T>
concept ManagedHandle =
    std::is_base_of_v<ManagedHandleTag, std::remove_cvref_t<T>> &&
    std::is_trivially_copyable_v<std::remove_cvref_t<T>> &&
    sizeof(std::remove_cvref_t<T>) == sizeof(void*) &&
    requires(const std::remove_cvref_t<T>& h) { h.Raw(); };

// -----------------------------------------------------------------------------
// IL2CPP_TYPE_* (ECMA-335 ELEMENT_TYPE_* + IL2CPP extensions)
// -----------------------------------------------------------------------------
enum class TypeEnum : uint8_t {
    End             = 0x00,
    Void            = 0x01,
    Boolean         = 0x02,
    Char            = 0x03,
    I1              = 0x04,
    U1              = 0x05,
    I2              = 0x06,
    U2              = 0x07,
    I4              = 0x08,
    U4              = 0x09,
    I8              = 0x0A,
    U8              = 0x0B,
    R4              = 0x0C,
    R8              = 0x0D,
    String          = 0x0E,
    Ptr             = 0x0F,
    ByRef           = 0x10,
    ValueType       = 0x11,
    Class           = 0x12,
    Var             = 0x13,
    Array           = 0x14,
    GenericInst     = 0x15,
    TypedByRef      = 0x16,
    I               = 0x18,
    U               = 0x19,
    FnPtr           = 0x1B,
    Object          = 0x1C,
    SzArray         = 0x1D,
    MVar            = 0x1E,
    CModReqd        = 0x1F,
    CModOpt         = 0x20,
    Internal        = 0x21,
    Modifier        = 0x40,
    Sentinel        = 0x41,
    Pinned          = 0x45,
    Enum            = 0x55,
    Il2CppTypeIndex = 0xFF,
};

// -----------------------------------------------------------------------------
// ECMA-335 FieldAttributes
// -----------------------------------------------------------------------------
namespace FieldAttr {
    constexpr uint32_t AccessMask      = 0x0007;
    constexpr uint32_t PrivateScope    = 0x0000;
    constexpr uint32_t Private         = 0x0001;
    constexpr uint32_t FamAndAssem     = 0x0002;
    constexpr uint32_t Assembly        = 0x0003;
    constexpr uint32_t Family          = 0x0004;
    constexpr uint32_t FamOrAssem      = 0x0005;
    constexpr uint32_t Public          = 0x0006;

    constexpr uint32_t Static          = 0x0010;
    constexpr uint32_t InitOnly        = 0x0020;
    constexpr uint32_t Literal         = 0x0040;
    constexpr uint32_t NotSerialized   = 0x0080;
    constexpr uint32_t SpecialName     = 0x0200;
    constexpr uint32_t PinvokeImpl     = 0x2000;
    constexpr uint32_t RTSpecialName   = 0x0400;
    constexpr uint32_t HasFieldMarshal = 0x1000;
    constexpr uint32_t HasDefault      = 0x8000;
    constexpr uint32_t HasFieldRVA     = 0x0100;
} // namespace FieldAttr

// -----------------------------------------------------------------------------
// ECMA-335 MethodAttributes
// -----------------------------------------------------------------------------
namespace MethodAttr {
    constexpr uint32_t AccessMask        = 0x0007;
    constexpr uint32_t PrivateScope      = 0x0000;
    constexpr uint32_t Private           = 0x0001;
    constexpr uint32_t FamAndAssem       = 0x0002;
    constexpr uint32_t Assem             = 0x0003;
    constexpr uint32_t Family            = 0x0004;
    constexpr uint32_t FamOrAssem        = 0x0005;
    constexpr uint32_t Public            = 0x0006;

    constexpr uint32_t Static            = 0x0010;
    constexpr uint32_t Final             = 0x0020;
    constexpr uint32_t Virtual           = 0x0040;
    constexpr uint32_t HideBySig         = 0x0080;

    constexpr uint32_t VtableLayoutMask  = 0x0100;
    constexpr uint32_t ReuseSlot         = 0x0000;
    constexpr uint32_t NewSlot           = 0x0100;

    constexpr uint32_t Strict            = 0x0200;
    constexpr uint32_t Abstract          = 0x0400;
    constexpr uint32_t SpecialName       = 0x0800;
    constexpr uint32_t PinvokeImpl       = 0x2000;
    constexpr uint32_t UnmanagedExport   = 0x0008;
    constexpr uint32_t RTSpecialName     = 0x1000;
    constexpr uint32_t HasSecurity       = 0x4000;
    constexpr uint32_t RequireSecObject  = 0x8000;
} // namespace MethodAttr

// -----------------------------------------------------------------------------
// ECMA-335 TypeAttributes
// -----------------------------------------------------------------------------
namespace TypeAttr {
    constexpr uint32_t VisibilityMask     = 0x00000007;
    constexpr uint32_t NotPublic          = 0x00000000;
    constexpr uint32_t Public             = 0x00000001;
    constexpr uint32_t NestedPublic       = 0x00000002;
    constexpr uint32_t NestedPrivate      = 0x00000003;
    constexpr uint32_t NestedFamily       = 0x00000004;
    constexpr uint32_t NestedAssembly     = 0x00000005;
    constexpr uint32_t NestedFamAndAssem  = 0x00000006;
    constexpr uint32_t NestedFamOrAssem   = 0x00000007;

    constexpr uint32_t LayoutMask         = 0x00000018;
    constexpr uint32_t AutoLayout         = 0x00000000;
    constexpr uint32_t SequentialLayout   = 0x00000008;
    constexpr uint32_t ExplicitLayout     = 0x00000010;

    constexpr uint32_t ClassSemanticsMask = 0x00000020;
    constexpr uint32_t Class              = 0x00000000;
    constexpr uint32_t Interface          = 0x00000020;

    constexpr uint32_t Abstract           = 0x00000080;
    constexpr uint32_t Sealed             = 0x00000100;
    constexpr uint32_t SpecialName        = 0x00000400;
    constexpr uint32_t Import             = 0x00001000;
    constexpr uint32_t Serializable       = 0x00002000;
    constexpr uint32_t BeforeFieldInit    = 0x00100000;
    constexpr uint32_t RTSpecialName      = 0x00000800;
    constexpr uint32_t HasSecurity        = 0x00040000;
} // namespace TypeAttr

// -----------------------------------------------------------------------------
// ECMA-335 ParamAttributes
// -----------------------------------------------------------------------------
namespace ParamAttr {
    constexpr uint32_t In              = 0x0001;
    constexpr uint32_t Out             = 0x0002;
    constexpr uint32_t Lcid            = 0x0004;
    constexpr uint32_t Retval          = 0x0008;
    constexpr uint32_t Optional        = 0x0010;
    constexpr uint32_t HasDefault      = 0x1000;
    constexpr uint32_t HasFieldMarshal = 0x2000;
} // namespace ParamAttr

} // namespace Sx
