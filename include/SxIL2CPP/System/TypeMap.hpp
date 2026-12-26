#pragma once

#include "Math.hpp"
#include "String.hpp"
#include "../API/Class.hpp"
#include "../API/Image.hpp"
#include "../API/Object.hpp"
#include "../Core/Exports.hpp"
#include "../Core/Types.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace Sx {

using ShutdownHookFn = void (*)();
void RegisterShutdownHook(ShutdownHookFn fn) noexcept;

} // namespace Sx

namespace Sx::Unity {

// Forward declarations for UnityEngine managed handles (keeps TypeMap.hpp ultra-thin)
class UnityObject;
class Transform;
class Component;
class GameObject;
class Camera;

} // namespace Sx::Unity

namespace Sx::System {

// Forward declarations for generic collection, delegate, and arg adapter handles
template <typename T>
class Array;

template <typename T>
class List;

template <typename K, typename V>
class Dictionary;

class Delegate;
class MulticastDelegate;

template <typename T>
class ManagedArg;

// Optional user customization point for custom types
template <typename T>
struct TypeMapTraits {
    [[nodiscard]] static Sx::Class Resolve() { return {}; }
};

namespace Detail {

template <typename T>
struct IsArrayHandle : std::false_type {};
template <typename U>
struct IsArrayHandle<Array<U>> : std::true_type {
    using Element = U;
};

template <typename T>
struct IsListHandle : std::false_type {};
template <typename U>
struct IsListHandle<List<U>> : std::true_type {
    using Element = U;
};

template <typename T>
struct IsDictionaryHandle : std::false_type {};
template <typename K, typename V>
struct IsDictionaryHandle<Dictionary<K, V>> : std::true_type {
    using Key   = K;
    using Value = V;
};

[[nodiscard]] inline Sx::Class MakeSzArrayClass(Sx::Class elementClass) noexcept {
    if (!elementClass.Valid()) return {};
    const Exports& ex = GetExports();
    if (!ex.il2cpp_array_class_get) return {};
    return Sx::Class(ex.il2cpp_array_class_get(elementClass.Raw(), 1));
}

// Lock-free cache for well-known UnityEngine classes resolved by ToIl2CppClass<T>(),
// cleared automatically on Sx::Shutdown().
class UnityWellKnownTypeCache {
public:
    static constexpr size_t kSlotCount = 14u;

    static UnityWellKnownTypeCache& Instance() noexcept {
        static UnityWellKnownTypeCache cache;
        return cache;
    }

    [[nodiscard]] Sx::Class Resolve(size_t slot, const char* name) {
        if (slot >= kSlotCount) return {};
        if (Il2CppClass* cached = slots_[slot].load(std::memory_order_acquire)) {
            return Sx::Class(cached);
        }
        if (!hookRegistered_.exchange(true, std::memory_order_acq_rel)) {
            ::Sx::RegisterShutdownHook(&OnShutdown);
        }
        const Sx::Image core = Sx::Image::UnityCore();
        if (!core.Valid()) return {};
        const Sx::Class cls = core.GetClass("UnityEngine", name);
        if (cls.Valid()) {
            slots_[slot].store(cls.Raw(), std::memory_order_release);
        }
        return cls;
    }

    void Clear() noexcept {
        for (auto& s : slots_) {
            s.store(nullptr, std::memory_order_release);
        }
    }

private:
    static void OnShutdown() {
        Instance().Clear();
    }

    std::atomic<Il2CppClass*> slots_[kSlotCount]{};
    std::atomic<bool>         hookRegistered_{false};
};

} // namespace Detail

// -----------------------------------------------------------------------------
// ToIl2CppClass<T>(): Maps C++ primitives, raw pointers, BCL handles, generic
// collections, Unity handles, and Unity math structs to their runtime Sx::Class.
// -----------------------------------------------------------------------------
template <typename T>
[[nodiscard]] Sx::Class ToIl2CppClass() {
    using Clean = std::remove_cvref_t<T>;

    // Raw pointer handling: map well-known VM handle pointers to their managed
    // classes, and all other raw pointers (void*, int32_t*, T*) to System.IntPtr
    // rather than stripping the pointer into Void / Int32.
    if constexpr (std::is_pointer_v<Clean>) {
        using Pointee = std::remove_cv_t<std::remove_pointer_t<Clean>>;
        if constexpr (std::is_same_v<Pointee, Il2CppString>) {
            return Sx::Class::WellKnown::String();
        } else if constexpr (std::is_same_v<Pointee, Il2CppObject>) {
            return Sx::Class::WellKnown::Object();
        } else if constexpr (std::is_same_v<Pointee, Il2CppArray>) {
            return Sx::Class::WellKnown::Array();
        } else if constexpr (std::is_same_v<Pointee, Il2CppException>) {
            return Sx::Class::WellKnown::Exception();
        } else {
            return Sx::Class::WellKnown::IntPtr();
        }
    } else if constexpr (std::is_same_v<Clean, void>) {
        return Sx::Class::WellKnown::Void();
    } else if constexpr (std::is_same_v<Clean, bool>) {
        return Sx::Class::WellKnown::Boolean();
    } else if constexpr (std::is_same_v<Clean, char16_t>) {
        return Sx::Class::WellKnown::Char();
    } else if constexpr (std::is_same_v<Clean, int8_t> || std::is_same_v<Clean, signed char>) {
        return Sx::Class::WellKnown::SByte();
    } else if constexpr (std::is_same_v<Clean, uint8_t> || std::is_same_v<Clean, unsigned char>) {
        return Sx::Class::WellKnown::Byte();
    } else if constexpr (std::is_same_v<Clean, char>) {
        if constexpr (std::is_signed_v<char>) {
            return Sx::Class::WellKnown::SByte();
        } else {
            return Sx::Class::WellKnown::Byte();
        }
    } else if constexpr (std::is_same_v<Clean, int16_t>) {
        return Sx::Class::WellKnown::Int16();
    } else if constexpr (std::is_same_v<Clean, uint16_t>) {
        return Sx::Class::WellKnown::UInt16();
    } else if constexpr (std::is_same_v<Clean, int32_t>) {
        return Sx::Class::WellKnown::Int32();
    } else if constexpr (std::is_same_v<Clean, uint32_t>) {
        return Sx::Class::WellKnown::UInt32();
    } else if constexpr (std::is_same_v<Clean, int64_t>) {
        return Sx::Class::WellKnown::Int64();
    } else if constexpr (std::is_same_v<Clean, uint64_t>) {
        return Sx::Class::WellKnown::UInt64();
    } else if constexpr (std::is_same_v<Clean, intptr_t>) {
        return Sx::Class::WellKnown::IntPtr();
    } else if constexpr (std::is_same_v<Clean, uintptr_t>) {
        return Sx::Class::WellKnown::UIntPtr();
    } else if constexpr (std::is_same_v<Clean, long>) {
        if constexpr (sizeof(long) == 8) {
            return Sx::Class::WellKnown::Int64();
        } else {
            return Sx::Class::WellKnown::Int32();
        }
    } else if constexpr (std::is_same_v<Clean, unsigned long>) {
        if constexpr (sizeof(unsigned long) == 8) {
            return Sx::Class::WellKnown::UInt64();
        } else {
            return Sx::Class::WellKnown::UInt32();
        }
    } else if constexpr (std::is_same_v<Clean, float>) {
        return Sx::Class::WellKnown::Single();
    } else if constexpr (std::is_same_v<Clean, double>) {
        return Sx::Class::WellKnown::Double();
    } else if constexpr (std::is_same_v<Clean, String>) {
        return Sx::Class::WellKnown::String();
    } else if constexpr (std::is_same_v<Clean, Sx::Object>) {
        return Sx::Class::WellKnown::Object();
    } else if constexpr (std::is_same_v<Clean, Sx::Exception>) {
        return Sx::Class::WellKnown::Exception();
    } else if constexpr (std::is_same_v<Clean, Delegate>) {
        return Sx::Class::WellKnown::Delegate();
    } else if constexpr (std::is_same_v<Clean, MulticastDelegate>) {
        return Sx::Class::WellKnown::MulticastDelegate();
    } else if constexpr (Detail::IsArrayHandle<Clean>::value) {
        using Elem = typename Detail::IsArrayHandle<Clean>::Element;
        return Detail::MakeSzArrayClass(ToIl2CppClass<Elem>());
    } else if constexpr (Detail::IsListHandle<Clean>::value) {
        using Elem = typename Detail::IsListHandle<Clean>::Element;
        const Sx::Class elemCls = ToIl2CppClass<Elem>();
        const Sx::Class listDef = Sx::Class::WellKnown::List();
        if (!elemCls.Valid() || !listDef.Valid()) return {};
        const Sx::Class args[1] = {elemCls};
        return listDef.Inflate(args);
    } else if constexpr (Detail::IsDictionaryHandle<Clean>::value) {
        using K = typename Detail::IsDictionaryHandle<Clean>::Key;
        using V = typename Detail::IsDictionaryHandle<Clean>::Value;
        const Sx::Class kCls = ToIl2CppClass<K>();
        const Sx::Class vCls = ToIl2CppClass<V>();
        const Sx::Class dictDef = Sx::Class::WellKnown::Dictionary();
        if (!kCls.Valid() || !vCls.Valid() || !dictDef.Valid()) return {};
        const Sx::Class args[2] = {kCls, vCls};
        return dictDef.Inflate(args);
    } else if constexpr (std::is_same_v<Clean, Sx::Unity::UnityObject>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(0u, "Object");
    } else if constexpr (std::is_same_v<Clean, Sx::Unity::GameObject>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(1u, "GameObject");
    } else if constexpr (std::is_same_v<Clean, Sx::Unity::Transform>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(2u, "Transform");
    } else if constexpr (std::is_same_v<Clean, Sx::Unity::Component>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(3u, "Component");
    } else if constexpr (std::is_same_v<Clean, Sx::Unity::Camera>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(4u, "Camera");
    } else if constexpr (std::is_same_v<Clean, Vector2>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(5u, "Vector2");
    } else if constexpr (std::is_same_v<Clean, Vector3>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(6u, "Vector3");
    } else if constexpr (std::is_same_v<Clean, Vector4>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(7u, "Vector4");
    } else if constexpr (std::is_same_v<Clean, Quaternion>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(8u, "Quaternion");
    } else if constexpr (std::is_same_v<Clean, Color>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(9u, "Color");
    } else if constexpr (std::is_same_v<Clean, Color32>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(10u, "Color32");
    } else if constexpr (std::is_same_v<Clean, Rect>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(11u, "Rect");
    } else if constexpr (std::is_same_v<Clean, Bounds>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(12u, "Bounds");
    } else if constexpr (std::is_same_v<Clean, Matrix4x4>) {
        return Detail::UnityWellKnownTypeCache::Instance().Resolve(13u, "Matrix4x4");
    } else {
        return TypeMapTraits<Clean>::Resolve();
    }
}

} // namespace Sx::System

namespace Sx {
using System::ToIl2CppClass;
} // namespace Sx
