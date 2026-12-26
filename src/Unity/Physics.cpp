#include "../../include/SxIL2CPP/Unity/Physics.hpp"
#include "../../include/SxIL2CPP/API/Class.hpp"
#include "../../include/SxIL2CPP/API/Method.hpp"
#include "../../include/SxIL2CPP/API/Type.hpp"
#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/System/Array.hpp"
#include "../../include/SxIL2CPP/System/String.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <utility>

namespace Sx::Unity {

namespace {

template <typename Ret, typename... Args, typename Obj, typename... CallArgs>
Ret CallFast(const BoundMethod<Ret(Args...)>& bm, const Obj& inst, CallArgs&&... args) noexcept {
    if (!Sx::IsInitialized()) {
        if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
    }
    const MethodInfo* m = bm.Raw();
    if (!m) {
        if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
    }
    const Il2CppMethodPointer ptr = *reinterpret_cast<const Il2CppMethodPointer*>(m);
    if (ptr) {
        if constexpr (std::is_void_v<Ret>) {
            bm.CallDirect(inst, std::forward<CallArgs>(args)...);
            return;
        } else {
            return bm.CallDirect(inst, std::forward<CallArgs>(args)...);
        }
    }
    if constexpr (std::is_void_v<Ret>) {
        bm.Invoke(inst, std::forward<CallArgs>(args)...);
        return;
    } else {
        return bm.Invoke(inst, std::forward<CallArgs>(args)...);
    }
}

template <typename Ret, typename... Args, typename... CallArgs>
Ret CallFastStatic(const BoundMethod<Ret(Args...)>& bm, CallArgs&&... args) noexcept {
    if (!Sx::IsInitialized()) {
        if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
    }
    const MethodInfo* m = bm.Raw();
    if (!m) {
        if constexpr (!std::is_void_v<Ret>) return Ret{}; else return;
    }
    const Il2CppMethodPointer ptr = *reinterpret_cast<const Il2CppMethodPointer*>(m);
    if (ptr) {
        if constexpr (std::is_void_v<Ret>) {
            bm.CallDirectStatic(std::forward<CallArgs>(args)...);
            return;
        } else {
            return bm.CallDirectStatic(std::forward<CallArgs>(args)...);
        }
    }
    if constexpr (std::is_void_v<Ret>) {
        bm.InvokeStatic(std::forward<CallArgs>(args)...);
        return;
    } else {
        return bm.InvokeStatic(std::forward<CallArgs>(args)...);
    }
}

constexpr size_t kInvalidOff = RuntimeLayout::kInvalidOffset;
constexpr size_t kMaxHitBuf  = 256u;

struct ProbedField {
    size_t   offset  = kInvalidOff;
    bool     isRef   = false;
    bool     isValid = false;
};

struct HitStructLayout {
    size_t            valueSize  = 0u;
    ProbedField       point{};
    ProbedField       normal{};
    ProbedField       distance{};
    ProbedField       uv{};
    ProbedField       fraction{};
    ProbedField       collider{};
    const MethodInfo* getCollider = nullptr;
    bool              probed      = false;
};

ProbedField ProbeStructField(const Exports& ex,
                             Il2CppClass*   klass,
                             size_t         objHeaderSize,
                             const char*    primaryName,
                             const char*    fallbackName) noexcept {
    ProbedField out{};
    if (!klass || !ex.il2cpp_class_get_field_from_name || !ex.il2cpp_field_get_offset) {
        return out;
    }

    FieldInfo* f = primaryName ? ex.il2cpp_class_get_field_from_name(klass, primaryName) : nullptr;
    if (!f && fallbackName) {
        f = ex.il2cpp_class_get_field_from_name(klass, fallbackName);
    }
    if (!f) return out;

    const size_t rawOff = ex.il2cpp_field_get_offset(f);
    if (rawOff < objHeaderSize) return out;

    out.offset  = rawOff - objHeaderSize;
    out.isValid = true;
    if (ex.il2cpp_field_get_type && ex.il2cpp_type_get_type) {
        if (const Il2CppType* t = ex.il2cpp_field_get_type(f)) {
            const auto kind = static_cast<TypeEnum>(ex.il2cpp_type_get_type(t) & 0xFF);
            out.isRef = (kind == TypeEnum::Class || kind == TypeEnum::Object);
        }
    }
    return out;
}

[[nodiscard]] bool IsEnumOrI4Type(const Sx::Type& t) noexcept {
    const TypeEnum k = t.Kind();
    if (k == TypeEnum::I4 || k == TypeEnum::Enum) {
        return true;
    }
    if (k == TypeEnum::ValueType) {
        const Sx::Class cls = t.GetClass();
        return cls.Valid() && cls.IsEnum();
    }
    return false;
}

size_t ProbeValueSize(const Exports& ex, Il2CppClass* klass, size_t objHeaderSize) noexcept {
    if (!klass) return 0u;
    if (ex.il2cpp_class_value_size) {
        uint32_t align = 0u;
        const int32_t sz = ex.il2cpp_class_value_size(klass, &align);
        if (sz > 0) return static_cast<size_t>(sz);
    }
    if (ex.il2cpp_class_instance_size) {
        const int32_t instSz = ex.il2cpp_class_instance_size(klass);
        if (instSz > static_cast<int32_t>(objHeaderSize)) {
            return static_cast<size_t>(instSz) - objHeaderSize;
        }
    }
    return 64u;
}

struct PhysicsBindings {
    PhysicsBindings() = default;
    PhysicsBindings(const PhysicsBindings&)            = delete;
    PhysicsBindings& operator=(const PhysicsBindings&) = delete;

    // LayerMask & Ray
    BoundClass layerMaskClass{"UnityEngine", "LayerMask"};
    BoundClass rayClass{"UnityEngine", "Ray"};
    BoundMethod<int32_t(std::string_view)> lmNameToLayer{layerMaskClass, "NameToLayer", 1};
    BoundMethod<Il2CppString*(int32_t)>    lmLayerToName{layerMaskClass, "LayerToName", 1};

    // Collider
    BoundClass colliderClass{"UnityEngine", "Collider"};
    BoundMethod<System::Bounds()> colGetBounds{colliderClass, "get_bounds", 0};
    BoundMethod<bool()>           colGetEnabled{colliderClass, "get_enabled", 0};
    BoundMethod<void(bool)>       colSetEnabled{colliderClass, "set_enabled", 1};
    BoundMethod<bool()>           colGetIsTrigger{colliderClass, "get_isTrigger", 0};
    BoundMethod<void(bool)>       colSetIsTrigger{colliderClass, "set_isTrigger", 1};
    BoundMethod<Il2CppObject*()>  colAttachedRb{colliderClass, "get_attachedRigidbody", 0};

    // Rigidbody (Unity 6 linearVelocity / linearDamping -> legacy velocity / drag)
    BoundClass rigidbodyClass{"UnityEngine", "Rigidbody"};
    BoundMethod<Vector3()>              rbGetPos{rigidbodyClass, "get_position", 0};
    BoundMethod<void(Vector3)>          rbSetPos{rigidbodyClass, "set_position", 1};
    BoundMethod<Quaternion()>           rbGetRot{rigidbodyClass, "get_rotation", 0};
    BoundMethod<void(Quaternion)>       rbSetRot{rigidbodyClass, "set_rotation", 1};
    BoundMethod<Vector3()>              rbGetVel{
        [this]() -> const MethodInfo* {
            Il2CppClass* k = rigidbodyClass.Raw();
            if (!k) return nullptr;
            if (const MethodInfo* m = Sx::Detail::FindMethodOnClass(k, "get_linearVelocity", 0)) return m;
            return Sx::Detail::FindMethodOnClass(k, "get_velocity", 0);
        }};
    BoundMethod<void(Vector3)>          rbSetVel{
        [this]() -> const MethodInfo* {
            Il2CppClass* k = rigidbodyClass.Raw();
            if (!k) return nullptr;
            if (const MethodInfo* m = Sx::Detail::FindMethodOnClass(k, "set_linearVelocity", 1)) return m;
            return Sx::Detail::FindMethodOnClass(k, "set_velocity", 1);
        }};
    BoundMethod<Vector3()>              rbGetAngVel{rigidbodyClass, "get_angularVelocity", 0};
    BoundMethod<void(Vector3)>          rbSetAngVel{rigidbodyClass, "set_angularVelocity", 1};
    BoundMethod<float()>                rbGetDrag{
        [this]() -> const MethodInfo* {
            Il2CppClass* k = rigidbodyClass.Raw();
            if (!k) return nullptr;
            if (const MethodInfo* m = Sx::Detail::FindMethodOnClass(k, "get_linearDamping", 0)) return m;
            return Sx::Detail::FindMethodOnClass(k, "get_drag", 0);
        }};
    BoundMethod<void(float)>            rbSetDrag{
        [this]() -> const MethodInfo* {
            Il2CppClass* k = rigidbodyClass.Raw();
            if (!k) return nullptr;
            if (const MethodInfo* m = Sx::Detail::FindMethodOnClass(k, "set_linearDamping", 1)) return m;
            return Sx::Detail::FindMethodOnClass(k, "set_drag", 1);
        }};
    BoundMethod<float()>                rbGetMass{rigidbodyClass, "get_mass", 0};
    BoundMethod<void(float)>            rbSetMass{rigidbodyClass, "set_mass", 1};
    BoundMethod<bool()>                 rbGetUseGravity{rigidbodyClass, "get_useGravity", 0};
    BoundMethod<void(bool)>             rbSetUseGravity{rigidbodyClass, "set_useGravity", 1};
    BoundMethod<bool()>                 rbGetIsKinematic{rigidbodyClass, "get_isKinematic", 0};
    BoundMethod<void(bool)>             rbSetIsKinematic{rigidbodyClass, "set_isKinematic", 1};
    BoundMethod<void(Vector3, int32_t)> rbAddForce2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(rigidbodyClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "AddForce" && m.ParamCount() == 2u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<void(Vector3)>          rbAddForce1{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(rigidbodyClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "AddForce" && m.ParamCount() == 1u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    // Physics (3D) & RaycastHit
    BoundClass physicsClass{"UnityEngine", "Physics"};
    BoundClass raycastHitClass{"UnityEngine", "RaycastHit"};
    BoundMethod<Vector3()>     physGetGravity{physicsClass, "get_gravity", 0};
    BoundMethod<void(Vector3)> physSetGravity{physicsClass, "set_gravity", 1};

    // Raycast(Vector3, Vector3, out RaycastHit, float, int[, QueryTriggerInteraction]) + fallbacks
    BoundMethod<bool()> physRaycastHit6{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 6u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(2u).IsByRef() &&
                    m.ParamType(3u).Kind() == TypeEnum::R4 &&
                    m.ParamType(4u).Kind() == TypeEnum::I4 &&
                    IsEnumOrI4Type(m.ParamType(5u))) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool()> physRaycastHit5{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 5u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(2u).IsByRef() &&
                    m.ParamType(3u).Kind() == TypeEnum::R4 &&
                    m.ParamType(4u).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool()> physRaycastHit4{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 4u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(2u).IsByRef() &&
                    m.ParamType(3u).Kind() == TypeEnum::R4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool()> physRaycastHit3{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 3u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(2u).IsByRef()) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool()> physRaycastRayHit5{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 5u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(0u).GetClass().Name() == "Ray" &&
                    m.ParamType(1u).IsByRef() &&
                    m.ParamType(2u).Kind() == TypeEnum::R4 &&
                    m.ParamType(3u).Kind() == TypeEnum::I4 &&
                    IsEnumOrI4Type(m.ParamType(4u))) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool()> physRaycastRayHit4{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 4u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(0u).GetClass().Name() == "Ray" &&
                    m.ParamType(1u).IsByRef() &&
                    m.ParamType(2u).Kind() == TypeEnum::R4 &&
                    m.ParamType(3u).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool(Vector3, Vector3, float, int32_t, int32_t)> physRaycastBool5{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 5u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    !m.ParamType(2u).IsByRef() &&
                    m.ParamType(2u).Kind() == TypeEnum::R4 &&
                    m.ParamType(3u).Kind() == TypeEnum::I4 &&
                    IsEnumOrI4Type(m.ParamType(4u))) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool(Vector3, Vector3, float, int32_t)> physRaycastBool4{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 4u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    !m.ParamType(1u).IsByRef() &&
                    m.ParamType(2u).Kind() == TypeEnum::R4 &&
                    m.ParamType(3u).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool(Vector3, Vector3, float)> physRaycastBool3{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 3u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    !m.ParamType(2u).IsByRef() &&
                    m.ParamType(2u).Kind() == TypeEnum::R4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool(Vector3, Vector3)> physRaycastBool2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 2u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    !m.ParamType(1u).IsByRef()) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    // Linecast
    BoundMethod<bool()> physLinecastHit5{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Linecast" && m.ParamCount() == 5u &&
                    m.ParamType(2u).IsByRef() &&
                    m.ParamType(3u).Kind() == TypeEnum::I4 &&
                    IsEnumOrI4Type(m.ParamType(4u))) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool()> physLinecastHit4{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Linecast" && m.ParamCount() == 4u &&
                    m.ParamType(2u).IsByRef() &&
                    m.ParamType(3u).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool()> physLinecastHit3{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Linecast" && m.ParamCount() == 3u &&
                    m.ParamType(2u).IsByRef()) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool(Vector3, Vector3, int32_t, int32_t)> physLinecastBool4{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Linecast" && m.ParamCount() == 4u &&
                    !m.ParamType(2u).IsByRef() &&
                    m.ParamType(2u).Kind() == TypeEnum::I4 &&
                    IsEnumOrI4Type(m.ParamType(3u))) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool(Vector3, Vector3, int32_t)> physLinecastBool3{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Linecast" && m.ParamCount() == 3u &&
                    !m.ParamType(2u).IsByRef() &&
                    m.ParamType(2u).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<bool(Vector3, Vector3)> physLinecastBool2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Linecast" && m.ParamCount() == 2u) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    // OverlapSphere
    BoundMethod<Il2CppArray*(Vector3, float, int32_t, int32_t)> physOverlapSphere4{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "OverlapSphere" && m.ParamCount() == 4u &&
                    m.ParamType(1u).Kind() == TypeEnum::R4 &&
                    m.ParamType(2u).Kind() == TypeEnum::I4 &&
                    IsEnumOrI4Type(m.ParamType(3u))) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppArray*(Vector3, float, int32_t)> physOverlapSphere3{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "OverlapSphere" && m.ParamCount() == 3u &&
                    m.ParamType(1u).Kind() == TypeEnum::R4 &&
                    m.ParamType(2u).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppArray*(Vector3, float)> physOverlapSphere2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physicsClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "OverlapSphere" && m.ParamCount() == 2u &&
                    m.ParamType(1u).Kind() == TypeEnum::R4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    // Physics2D & RaycastHit2D
    BoundClass physics2dClass{"UnityEngine", "Physics2D"};
    BoundClass raycastHit2dClass{"UnityEngine", "RaycastHit2D"};
    BoundMethod<Vector2()>     phys2dGetGravity{physics2dClass, "get_gravity", 0};
    BoundMethod<void(Vector2)> phys2dSetGravity{physics2dClass, "set_gravity", 1};
    BoundMethod<Il2CppObject*()> phys2dRaycast4{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physics2dClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 4u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(2u).Kind() == TypeEnum::R4 &&
                    m.ParamType(3u).Kind() == TypeEnum::I4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*()> phys2dRaycast3{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physics2dClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 3u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(2u).Kind() == TypeEnum::R4) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};
    BoundMethod<Il2CppObject*()> phys2dRaycast2{
        [this]() -> const MethodInfo* {
            const Sx::Class cls(physics2dClass.Raw());
            if (!cls.Valid()) return nullptr;
            for (const Sx::Method& m : cls.Methods()) {
                if (m.Name() == "Raycast" && m.ParamCount() == 2u &&
                    m.ParamType(0u).Kind() == TypeEnum::ValueType &&
                    m.ParamType(1u).Kind() == TypeEnum::ValueType) {
                    return m.Raw();
                }
            }
            return nullptr;
        }};

    std::mutex      layoutMutex;
    HitStructLayout hit3dLayout{};
    HitStructLayout hit2dLayout{};

    const HitStructLayout& GetHit3DLayout() noexcept {
        std::lock_guard lock(layoutMutex);
        if (hit3dLayout.probed) return hit3dLayout;

        Il2CppClass* cls = raycastHitClass.Raw();
        if (!cls) return hit3dLayout;

        const Exports& ex = GetExports();
        const size_t hdr  = Layout().objectHeaderSize;
        hit3dLayout.valueSize   = ProbeValueSize(ex, cls, hdr);
        hit3dLayout.point       = ProbeStructField(ex, cls, hdr, "m_Point", "point");
        hit3dLayout.normal      = ProbeStructField(ex, cls, hdr, "m_Normal", "normal");
        hit3dLayout.distance    = ProbeStructField(ex, cls, hdr, "m_Distance", "distance");
        hit3dLayout.uv          = ProbeStructField(ex, cls, hdr, "m_UV", "uv");
        hit3dLayout.collider    = ProbeStructField(ex, cls, hdr, "m_Collider", "collider");
        hit3dLayout.getCollider = Sx::Detail::FindMethodOnClass(cls, "get_collider", 0);
        hit3dLayout.probed      = true;
        return hit3dLayout;
    }

    const HitStructLayout& GetHit2DLayout() noexcept {
        std::lock_guard lock(layoutMutex);
        if (hit2dLayout.probed) return hit2dLayout;

        Il2CppClass* cls = raycastHit2dClass.Raw();
        if (!cls) return hit2dLayout;

        const Exports& ex = GetExports();
        const size_t hdr  = Layout().objectHeaderSize;
        hit2dLayout.valueSize   = ProbeValueSize(ex, cls, hdr);
        hit2dLayout.point       = ProbeStructField(ex, cls, hdr, "m_Point", "point");
        hit2dLayout.normal      = ProbeStructField(ex, cls, hdr, "m_Normal", "normal");
        hit2dLayout.distance    = ProbeStructField(ex, cls, hdr, "m_Distance", "distance");
        hit2dLayout.fraction    = ProbeStructField(ex, cls, hdr, "m_Fraction", "fraction");
        hit2dLayout.collider    = ProbeStructField(ex, cls, hdr, "m_Collider", "collider");
        hit2dLayout.getCollider = Sx::Detail::FindMethodOnClass(cls, "get_collider", 0);
        hit2dLayout.probed      = true;
        return hit2dLayout;
    }

    void Reset() noexcept {
        layerMaskClass.Reset(); rayClass.Reset();
        lmNameToLayer.Reset(); lmLayerToName.Reset();

        colliderClass.Reset();
        colGetBounds.Reset(); colGetEnabled.Reset(); colSetEnabled.Reset();
        colGetIsTrigger.Reset(); colSetIsTrigger.Reset(); colAttachedRb.Reset();

        rigidbodyClass.Reset();
        rbGetPos.Reset(); rbSetPos.Reset(); rbGetRot.Reset(); rbSetRot.Reset();
        rbGetVel.Reset(); rbSetVel.Reset(); rbGetAngVel.Reset(); rbSetAngVel.Reset();
        rbGetDrag.Reset(); rbSetDrag.Reset(); rbGetMass.Reset(); rbSetMass.Reset();
        rbGetUseGravity.Reset(); rbSetUseGravity.Reset();
        rbGetIsKinematic.Reset(); rbSetIsKinematic.Reset();
        rbAddForce2.Reset(); rbAddForce1.Reset();

        physicsClass.Reset(); raycastHitClass.Reset();
        physGetGravity.Reset(); physSetGravity.Reset();
        physRaycastHit6.Reset(); physRaycastHit5.Reset(); physRaycastHit4.Reset(); physRaycastHit3.Reset();
        physRaycastRayHit5.Reset(); physRaycastRayHit4.Reset();
        physRaycastBool5.Reset(); physRaycastBool4.Reset(); physRaycastBool3.Reset(); physRaycastBool2.Reset();
        physLinecastHit5.Reset(); physLinecastHit4.Reset(); physLinecastHit3.Reset();
        physLinecastBool4.Reset(); physLinecastBool3.Reset(); physLinecastBool2.Reset();
        physOverlapSphere4.Reset(); physOverlapSphere3.Reset(); physOverlapSphere2.Reset();

        physics2dClass.Reset(); raycastHit2dClass.Reset();
        phys2dGetGravity.Reset(); phys2dSetGravity.Reset();
        phys2dRaycast4.Reset(); phys2dRaycast3.Reset(); phys2dRaycast2.Reset();

        std::lock_guard lock(layoutMutex);
        hit3dLayout = {};
        hit2dLayout = {};
    }
};

PhysicsBindings& GetPhysicsBindings() {
    static PhysicsBindings bindings;
    static std::once_flag once;
    std::call_once(once, []() {
        RegisterShutdownHook(+[]() { GetPhysicsBindings().Reset(); });
    });
    return bindings;
}

template <typename T>
bool ReadBufField(const uint8_t* buf, size_t bufSize, const ProbedField& pf, T& out) noexcept {
    if (!pf.isValid || pf.offset + sizeof(T) > bufSize) return false;
    std::memcpy(&out, buf + pf.offset, sizeof(T));
    return true;
}

Il2CppObject* InvokeHitGetCollider(const HitStructLayout& lo,
                                   Il2CppClass*           hitClass,
                                   const uint8_t*         unboxedBuf,
                                   Il2CppObject*          alreadyBoxed) noexcept {
    if (!lo.getCollider || !unboxedBuf) {
        return nullptr;
    }

    // Fast path: direct AOT methodPointer for value-type instance method expects unboxed `this`!
    const Il2CppMethodPointer directPtr = *reinterpret_cast<const Il2CppMethodPointer*>(lo.getCollider);
    if (directPtr != nullptr) {
        SX_TRY {
            return Sx::Method(lo.getCollider).Invoke<Il2CppObject*>(const_cast<uint8_t*>(unboxedBuf));
        } SX_CATCH_ALL {
            return nullptr;
        }
    }

    // Fallback: il2cpp_runtime_invoke ALWAYS expects a BOXED Il2CppObject* for value-type `this`!
    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke) {
        return nullptr;
    }

    Il2CppObject*            boxedTarget = alreadyBoxed;
    Sx::GcRoot<Il2CppObject> boxGuard{};
    if (boxedTarget == nullptr) {
        if (!hitClass || !ex.il2cpp_value_box) {
            return nullptr;
        }
        boxedTarget = ex.il2cpp_value_box(hitClass, const_cast<uint8_t*>(unboxedBuf));
        if (!boxedTarget) {
            return nullptr;
        }
        boxGuard.Reset(boxedTarget);
        boxedTarget = boxGuard.Valid() ? boxGuard.Get() : boxedTarget;
    }

    Il2CppException* exc    = nullptr;
    Il2CppObject*    colObj = ex.il2cpp_runtime_invoke(lo.getCollider, boxedTarget, nullptr, &exc);
    return (!exc && colObj) ? colObj : nullptr;
}

void DecodeRaycastHit3D(const uint8_t*         buf,
                        size_t                 bufSize,
                        const HitStructLayout& lo,
                        Il2CppClass*           hitClass,
                        RaycastHit&            outHit) noexcept {
    outHit = {};
    (void)ReadBufField(buf, bufSize, lo.point, outHit.point);
    (void)ReadBufField(buf, bufSize, lo.normal, outHit.normal);
    (void)ReadBufField(buf, bufSize, lo.distance, outHit.distance);
    (void)ReadBufField(buf, bufSize, lo.uv, outHit.textureCoord);

    if (lo.collider.isValid) {
        if (lo.collider.isRef) {
            Il2CppObject* rawCol = nullptr;
            if (ReadBufField(buf, bufSize, lo.collider, rawCol)) {
                outHit.collider = Collider(rawCol);
            }
        } else {
            (void)ReadBufField(buf, bufSize, lo.collider, outHit.colliderId);
        }
    }

    if (!outHit.collider.Valid() && lo.getCollider) {
        if (Il2CppObject* colObj = InvokeHitGetCollider(lo, hitClass, buf, nullptr)) {
            outHit.collider = Collider(colObj);
        }
    }
}

void DecodeRaycastHit2D(const uint8_t*         buf,
                        size_t                 bufSize,
                        const HitStructLayout& lo,
                        Il2CppClass*           hitClass,
                        Il2CppObject*          boxedHit,
                        RaycastHit2D&          outHit) noexcept {
    outHit = {};
    (void)ReadBufField(buf, bufSize, lo.point, outHit.point);
    (void)ReadBufField(buf, bufSize, lo.normal, outHit.normal);
    (void)ReadBufField(buf, bufSize, lo.distance, outHit.distance);
    (void)ReadBufField(buf, bufSize, lo.fraction, outHit.fraction);

    if (lo.collider.isValid) {
        if (lo.collider.isRef) {
            Il2CppObject* rawCol = nullptr;
            if (ReadBufField(buf, bufSize, lo.collider, rawCol)) {
                outHit.collider = Component(rawCol);
            }
        } else {
            (void)ReadBufField(buf, bufSize, lo.collider, outHit.colliderId);
        }
    }

    if (!outHit.collider.Valid() && lo.getCollider) {
        if (Il2CppObject* colObj = InvokeHitGetCollider(lo, hitClass, buf, boxedHit)) {
            outHit.collider = Component(colObj);
        }
    }
}

bool UnboxBoolReturn(const Exports& ex, Il2CppObject* retObj) noexcept {
    if (!retObj || !ex.il2cpp_object_unbox) return false;
    void* unboxed = ex.il2cpp_object_unbox(retObj);
    if (!unboxed) return false;
    bool result = false;
    std::memcpy(&result, unboxed, sizeof(bool));
    return result;
}

} // namespace

namespace Detail {

Sx::Class ResolvePhysicsType(const char* className) noexcept {
    if (!className || !Sx::IsInitialized()) return {};
    return Sx::Class(Sx::Detail::FindClassByTwoArgs("UnityEngine", className));
}

} // namespace Detail

// -----------------------------------------------------------------------------
// LayerMask
// -----------------------------------------------------------------------------
int32_t LayerMask::NameToLayer(std::string_view layerName) noexcept {
    if (layerName.empty() || !Sx::IsInitialized()) return -1;
    auto& b = GetPhysicsBindings();
    if (!b.lmNameToLayer.Valid()) return -1;
    return b.lmNameToLayer.InvokeStatic(layerName);
}

std::string LayerMask::LayerToName(int32_t layer) {
    if (!Sx::IsInitialized()) return {};
    auto& b = GetPhysicsBindings();
    if (!b.lmLayerToName.Valid()) return {};
    return System::String(CallFastStatic(b.lmLayerToName, layer)).ToUtf8();
}

int32_t LayerMask::GetMask(std::span<const std::string_view> layerNames) noexcept {
    int32_t mask = 0;
    for (std::string_view name : layerNames) {
        const int32_t layer = NameToLayer(name);
        if (layer >= 0 && layer < 32) {
            mask |= (1 << layer);
        }
    }
    return mask;
}

// -----------------------------------------------------------------------------
// Collider
// -----------------------------------------------------------------------------
System::Bounds Collider::Bounds() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().colGetBounds, raw_) : System::Bounds{};
}

bool Collider::Enabled() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().colGetEnabled, raw_) : false;
}

void Collider::SetEnabled(bool enabled) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().colSetEnabled, raw_, enabled);
}

bool Collider::IsTrigger() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().colGetIsTrigger, raw_) : false;
}

void Collider::SetIsTrigger(bool trigger) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().colSetIsTrigger, raw_, trigger);
}

Rigidbody Collider::AttachedRigidbody() const noexcept {
    return IsAlive() ? Rigidbody(CallFast(GetPhysicsBindings().colAttachedRb, raw_)) : Rigidbody{};
}

// -----------------------------------------------------------------------------
// Rigidbody (Unity 6 linearVelocity/linearDamping -> legacy velocity/drag)
// -----------------------------------------------------------------------------
Vector3 Rigidbody::Position() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().rbGetPos, raw_) : Vector3::Zero();
}

void Rigidbody::SetPosition(const Vector3& pos) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().rbSetPos, raw_, pos);
}

Quaternion Rigidbody::Rotation() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().rbGetRot, raw_) : Quaternion::Identity();
}

void Rigidbody::SetRotation(const Quaternion& rot) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().rbSetRot, raw_, rot);
}

Vector3 Rigidbody::Velocity() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().rbGetVel, raw_) : Vector3::Zero();
}

void Rigidbody::SetVelocity(const Vector3& vel) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().rbSetVel, raw_, vel);
}

Vector3 Rigidbody::AngularVelocity() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().rbGetAngVel, raw_) : Vector3::Zero();
}

void Rigidbody::SetAngularVelocity(const Vector3& vel) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().rbSetAngVel, raw_, vel);
}

float Rigidbody::Drag() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().rbGetDrag, raw_) : 0.0f;
}

void Rigidbody::SetDrag(float drag) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().rbSetDrag, raw_, drag);
}

float Rigidbody::Mass() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().rbGetMass, raw_) : 0.0f;
}

void Rigidbody::SetMass(float mass) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().rbSetMass, raw_, mass);
}

bool Rigidbody::UseGravity() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().rbGetUseGravity, raw_) : false;
}

void Rigidbody::SetUseGravity(bool useGravity) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().rbSetUseGravity, raw_, useGravity);
}

bool Rigidbody::IsKinematic() const noexcept {
    return IsAlive() ? CallFast(GetPhysicsBindings().rbGetIsKinematic, raw_) : false;
}

void Rigidbody::SetIsKinematic(bool kinematic) const noexcept {
    if (IsAlive()) CallFast(GetPhysicsBindings().rbSetIsKinematic, raw_, kinematic);
}

void Rigidbody::AddForce(const Vector3& force, int32_t forceMode) const noexcept {
    if (!IsAlive() || !Sx::IsInitialized()) return;
    auto& b = GetPhysicsBindings();
    if (b.rbAddForce2.Valid()) {
        CallFast(b.rbAddForce2, raw_, force, forceMode);
    } else if (b.rbAddForce1.Valid()) {
        CallFast(b.rbAddForce1, raw_, force);
    }
}

// -----------------------------------------------------------------------------
// Physics (3D)
// -----------------------------------------------------------------------------
bool Physics::Raycast(const Vector3& origin,
                      const Vector3& direction,
                      RaycastHit&    outHit,
                      float          maxDistance,
                      int32_t        layerMask) noexcept {
    outHit = {};
    if (!Sx::IsInitialized()) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke) return false;

    auto& b = GetPhysicsBindings();
    const HitStructLayout& lo = b.GetHit3DLayout();
    const size_t bufSize = (lo.valueSize > 0u && lo.valueSize <= kMaxHitBuf) ? lo.valueSize : kMaxHitBuf;

    alignas(16) uint8_t hitBuf[kMaxHitBuf]{};
    Vector3 origCopy = origin;
    Vector3 dirCopy  = direction;
    float   distCopy = maxDistance;
    int32_t maskCopy = layerMask;

    int32_t          qtiUseGlobal = 0; // QueryTriggerInteraction.UseGlobal = 0
    Il2CppException* exc          = nullptr;
    Il2CppObject*    retObj       = nullptr;

    if (const MethodInfo* m5 = b.physRaycastHit5.Raw()) {
        void* params[5] = { &origCopy, &dirCopy, hitBuf, &distCopy, &maskCopy };
        retObj = ex.il2cpp_runtime_invoke(m5, nullptr, params, &exc);
    } else if (const MethodInfo* m6 = b.physRaycastHit6.Raw()) {
        void* params[6] = { &origCopy, &dirCopy, hitBuf, &distCopy, &maskCopy, &qtiUseGlobal };
        retObj = ex.il2cpp_runtime_invoke(m6, nullptr, params, &exc);
    } else if (const MethodInfo* m4 = b.physRaycastHit4.Raw()) {
        void* params[4] = { &origCopy, &dirCopy, hitBuf, &distCopy };
        retObj = ex.il2cpp_runtime_invoke(m4, nullptr, params, &exc);
    } else if (const MethodInfo* m3 = b.physRaycastHit3.Raw()) {
        void* params[3] = { &origCopy, &dirCopy, hitBuf };
        retObj = ex.il2cpp_runtime_invoke(m3, nullptr, params, &exc);
    } else {
        return false;
    }

    if (exc || !UnboxBoolReturn(ex, retObj)) {
        return false;
    }

    DecodeRaycastHit3D(hitBuf, bufSize, lo, b.raycastHitClass.Raw(), outHit);
    return true;
}

bool Physics::Raycast(const Ray&  ray,
                      RaycastHit& outHit,
                      float       maxDistance,
                      int32_t     layerMask) noexcept {
    outHit = {};
    if (!Sx::IsInitialized()) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke) return false;

    auto& b = GetPhysicsBindings();
    const MethodInfo* mRay4 = b.physRaycastRayHit4.Raw();
    const MethodInfo* mRay5 = mRay4 ? nullptr : b.physRaycastRayHit5.Raw();
    if (mRay4 || mRay5) {
        const HitStructLayout& lo = b.GetHit3DLayout();
        const size_t bufSize = (lo.valueSize > 0u && lo.valueSize <= kMaxHitBuf) ? lo.valueSize : kMaxHitBuf;

        alignas(16) uint8_t hitBuf[kMaxHitBuf]{};
        Ray     rayCopy      = ray;
        float   distCopy     = maxDistance;
        int32_t maskCopy     = layerMask;
        int32_t qtiUseGlobal = 0;

        Il2CppException* exc    = nullptr;
        Il2CppObject*    retObj = nullptr;
        if (mRay4) {
            void* params[4] = { &rayCopy, hitBuf, &distCopy, &maskCopy };
            retObj = ex.il2cpp_runtime_invoke(mRay4, nullptr, params, &exc);
        } else {
            void* params[5] = { &rayCopy, hitBuf, &distCopy, &maskCopy, &qtiUseGlobal };
            retObj = ex.il2cpp_runtime_invoke(mRay5, nullptr, params, &exc);
        }
        if (exc || !UnboxBoolReturn(ex, retObj)) {
            return false;
        }
        DecodeRaycastHit3D(hitBuf, bufSize, lo, b.raycastHitClass.Raw(), outHit);
        return true;
    }

    return Raycast(ray.origin, ray.direction, outHit, maxDistance, layerMask);
}

bool Physics::Raycast(const Vector3& origin,
                      const Vector3& direction,
                      float          maxDistance,
                      int32_t        layerMask) noexcept {
    if (!Sx::IsInitialized()) return false;
    auto& b = GetPhysicsBindings();
    if (b.physRaycastBool4.Valid()) {
        return CallFastStatic(b.physRaycastBool4, origin, direction, maxDistance, layerMask);
    }
    if (b.physRaycastBool5.Valid()) {
        return b.physRaycastBool5.InvokeStatic(origin, direction, maxDistance, layerMask, 0);
    }
    if (b.physRaycastBool3.Valid()) {
        return CallFastStatic(b.physRaycastBool3, origin, direction, maxDistance);
    }
    if (b.physRaycastBool2.Valid()) {
        return CallFastStatic(b.physRaycastBool2, origin, direction);
    }
    RaycastHit ignored{};
    return Raycast(origin, direction, ignored, maxDistance, layerMask);
}

bool Physics::Linecast(const Vector3& start,
                       const Vector3& end,
                       RaycastHit&    outHit,
                       int32_t        layerMask) noexcept {
    outHit = {};
    if (!Sx::IsInitialized()) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke) return false;

    auto& b = GetPhysicsBindings();
    const HitStructLayout& lo = b.GetHit3DLayout();
    const size_t bufSize = (lo.valueSize > 0u && lo.valueSize <= kMaxHitBuf) ? lo.valueSize : kMaxHitBuf;

    alignas(16) uint8_t hitBuf[kMaxHitBuf]{};
    Vector3 startCopy    = start;
    Vector3 endCopy      = end;
    int32_t maskCopy     = layerMask;
    int32_t qtiUseGlobal = 0;

    Il2CppException* exc    = nullptr;
    Il2CppObject*    retObj = nullptr;

    if (const MethodInfo* m4 = b.physLinecastHit4.Raw()) {
        void* params[4] = { &startCopy, &endCopy, hitBuf, &maskCopy };
        retObj = ex.il2cpp_runtime_invoke(m4, nullptr, params, &exc);
    } else if (const MethodInfo* m5 = b.physLinecastHit5.Raw()) {
        void* params[5] = { &startCopy, &endCopy, hitBuf, &maskCopy, &qtiUseGlobal };
        retObj = ex.il2cpp_runtime_invoke(m5, nullptr, params, &exc);
    } else if (const MethodInfo* m3 = b.physLinecastHit3.Raw()) {
        void* params[3] = { &startCopy, &endCopy, hitBuf };
        retObj = ex.il2cpp_runtime_invoke(m3, nullptr, params, &exc);
    } else {
        return false;
    }

    if (exc || !UnboxBoolReturn(ex, retObj)) {
        return false;
    }

    DecodeRaycastHit3D(hitBuf, bufSize, lo, b.raycastHitClass.Raw(), outHit);
    return true;
}

bool Physics::Linecast(const Vector3& start,
                       const Vector3& end,
                       int32_t        layerMask) noexcept {
    if (!Sx::IsInitialized()) return false;
    auto& b = GetPhysicsBindings();
    if (b.physLinecastBool3.Valid()) {
        return CallFastStatic(b.physLinecastBool3, start, end, layerMask);
    }
    if (b.physLinecastBool4.Valid()) {
        return b.physLinecastBool4.InvokeStatic(start, end, layerMask, 0);
    }
    if (b.physLinecastBool2.Valid()) {
        return CallFastStatic(b.physLinecastBool2, start, end);
    }
    RaycastHit ignored{};
    return Linecast(start, end, ignored, layerMask);
}

std::vector<Collider> Physics::OverlapSphere(const Vector3& position,
                                             float          radius,
                                             int32_t        layerMask) {
    std::vector<Collider> out;
    if (!Sx::IsInitialized()) return out;
    auto& b = GetPhysicsBindings();

    Il2CppArray* arr = nullptr;
    if (b.physOverlapSphere3.Valid()) {
        arr = b.physOverlapSphere3.InvokeStatic(position, radius, layerMask);
    } else if (b.physOverlapSphere4.Valid()) {
        arr = b.physOverlapSphere4.InvokeStatic(position, radius, layerMask, 0);
    } else if (b.physOverlapSphere2.Valid()) {
        arr = b.physOverlapSphere2.InvokeStatic(position, radius);
    }
    if (!arr) return out;

    const System::Array<Il2CppObject*> managed(arr);
    const size_t len = managed.Length();
    out.reserve(len);
    for (size_t i = 0u; i < len; ++i) {
        if (Il2CppObject* raw = managed.At(i)) {
            Collider col(raw);
            if (col.IsAlive()) {
                out.push_back(col);
            }
        }
    }
    return out;
}

Vector3 Physics::Gravity() noexcept {
    return CallFastStatic(GetPhysicsBindings().physGetGravity);
}

void Physics::SetGravity(const Vector3& gravity) noexcept {
    CallFastStatic(GetPhysicsBindings().physSetGravity, gravity);
}

// -----------------------------------------------------------------------------
// Physics2D
// -----------------------------------------------------------------------------
bool Physics2D::Raycast(const Vector2& origin,
                        const Vector2& direction,
                        RaycastHit2D&  outHit,
                        float          distance,
                        int32_t        layerMask) noexcept {
    outHit = {};
    if (!Sx::IsInitialized()) return false;
    const Exports& ex = GetExports();
    if (!ex.il2cpp_runtime_invoke || !ex.il2cpp_object_unbox) return false;

    auto& b = GetPhysicsBindings();
    Vector2 origCopy = origin;
    Vector2 dirCopy  = direction;
    float   distCopy = distance;
    int32_t maskCopy = layerMask;

    Il2CppException* exc = nullptr;
    Il2CppObject* boxed  = nullptr;

    if (const MethodInfo* m4 = b.phys2dRaycast4.Raw()) {
        void* params[4] = { &origCopy, &dirCopy, &distCopy, &maskCopy };
        boxed = ex.il2cpp_runtime_invoke(m4, nullptr, params, &exc);
    } else if (const MethodInfo* m3 = b.phys2dRaycast3.Raw()) {
        void* params[3] = { &origCopy, &dirCopy, &distCopy };
        boxed = ex.il2cpp_runtime_invoke(m3, nullptr, params, &exc);
    } else if (const MethodInfo* m2 = b.phys2dRaycast2.Raw()) {
        void* params[2] = { &origCopy, &dirCopy };
        boxed = ex.il2cpp_runtime_invoke(m2, nullptr, params, &exc);
    } else {
        return false;
    }

    if (exc || !boxed) return false;

    Sx::GcRoot<Il2CppObject> boxedGuard(boxed);
    Il2CppObject* rootedBoxed = boxedGuard.Valid() ? boxedGuard.Get() : boxed;

    void* unboxed = ex.il2cpp_object_unbox(rootedBoxed);
    if (!unboxed) return false;

    const HitStructLayout& lo = b.GetHit2DLayout();
    const size_t bufSize = (lo.valueSize > 0u && lo.valueSize <= kMaxHitBuf) ? lo.valueSize : kMaxHitBuf;

    DecodeRaycastHit2D(static_cast<const uint8_t*>(unboxed),
                       bufSize,
                       lo,
                       b.raycastHit2dClass.Raw(),
                       rootedBoxed,
                       outHit);
    return outHit.collider.Valid() || outHit.colliderId != 0 || outHit.fraction > 0.0f;
}

Vector2 Physics2D::Gravity() noexcept {
    return CallFastStatic(GetPhysicsBindings().phys2dGetGravity);
}

void Physics2D::SetGravity(const Vector2& gravity) noexcept {
    CallFastStatic(GetPhysicsBindings().phys2dSetGravity, gravity);
}

} // namespace Sx::Unity
