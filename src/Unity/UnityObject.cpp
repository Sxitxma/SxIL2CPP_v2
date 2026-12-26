#include "../../include/SxIL2CPP/Unity/UnityObject.hpp"
#include "../../include/SxIL2CPP/System/String.hpp"
#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"
#include "../../include/SxIL2CPP/Platform/SafeMem.hpp"

#include <cstdint>
#include <cstring>
#include <limits>
#include <mutex>

namespace Sx::Unity {

namespace {

constexpr uintptr_t kMinPlausibleManagedAddr = 0x1000u;

[[nodiscard]] bool IsPlausibleAlignedPtr(const void* p) noexcept {
    const uintptr_t addr = reinterpret_cast<uintptr_t>(p);
    return p != nullptr &&
           addr >= kMinPlausibleManagedAddr &&
           (addr & (alignof(void*) - 1u)) == 0u;
}

struct UnityObjectBindings {
    BoundClass objectClass{"UnityEngine", "Object"};
    BoundMethod<Il2CppString*()>           getName{objectClass, "get_name", 0};
    BoundMethod<void(Il2CppString*)>       setName{objectClass, "set_name", 1};
    BoundMethod<int32_t()>                 getInstanceId{objectClass, "GetInstanceID", 0};
    BoundMethod<void(Il2CppObject*, float)> destroyWithDelay{objectClass, "Destroy", 2};
    BoundMethod<void(Il2CppObject*)>       destroyImmediate1{objectClass, "DestroyImmediate", 1};
    BoundMethod<void(Il2CppObject*, bool)> destroyImmediate2{objectClass, "DestroyImmediate", 2};
    BoundMethod<void(Il2CppObject*)>       dontDestroyOnLoad{objectClass, "DontDestroyOnLoad", 1};

    void Reset() noexcept {
        objectClass.Reset();
        getName.Reset();
        setName.Reset();
        getInstanceId.Reset();
        destroyWithDelay.Reset();
        destroyImmediate1.Reset();
        destroyImmediate2.Reset();
        dontDestroyOnLoad.Reset();
    }
};

UnityObjectBindings& GetBindings() {
    static UnityObjectBindings bindings;
    static std::once_flag once;
    std::call_once(once, []() {
        RegisterShutdownHook(+[]() { GetBindings().Reset(); });
    });
    return bindings;
}

} // namespace

void* UnityObject::CachedPtr() const noexcept {
    if (!IsPlausibleAlignedPtr(raw_) || !Sx::IsInitialized()) {
        return nullptr;
    }
    const size_t off = Layout().unityObject.cachedPtr;
    if (off == RuntimeLayout::kInvalidOffset) {
        return nullptr;
    }
    const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(raw_);
    if (off > (std::numeric_limits<uintptr_t>::max)() - sizeof(void*) ||
        baseAddr > (std::numeric_limits<uintptr_t>::max)() - (off + sizeof(void*))) {
        return nullptr;
    }

    // Single non-signaling SafeMem::ReadNoFault covering both Il2CppObject::klass (offset 0)
    // and m_CachedPtr (offset `off`, typically 0x10 on 64-bit / 0x08 on 32-bit) when <= 64B.
    const size_t spanLen = off + sizeof(void*);
    if (spanLen <= 64u) {
        uint8_t buf[64]{};
        if (!Platform::SafeMem::ReadNoFault(raw_, buf, spanLen)) {
            return nullptr;
        }
        void* klassPtr = nullptr;
        std::memcpy(&klassPtr, buf, sizeof(void*));
        if (!IsPlausibleAlignedPtr(klassPtr)) {
            return nullptr;
        }
        void* ptr = nullptr;
        std::memcpy(&ptr, buf + off, sizeof(void*));
        return ptr;
    }

    void* klassPtr = nullptr;
    if (!Platform::SafeMem::ReadNoFault(raw_, klassPtr) || !IsPlausibleAlignedPtr(klassPtr)) {
        return nullptr;
    }

    void* ptr = nullptr;
    if (!Platform::SafeMem::ReadNoFault(reinterpret_cast<const uint8_t*>(raw_) + off, ptr)) {
        return nullptr;
    }
    return ptr;
}

bool UnityObject::IsAlive() const noexcept {
    return raw_ != nullptr && CachedPtr() != nullptr;
}

bool UnityObject::IsAliveSafe() const noexcept {
    void* native = CachedPtr();
    return native != nullptr && reinterpret_cast<uintptr_t>(native) >= kMinPlausibleManagedAddr;
}

std::string UnityObject::Name() const {
    if (!Sx::IsInitialized() || !IsAlive()) return {};
    Il2CppString* str = GetBindings().getName.Invoke(raw_);
    return System::String(str).ToUtf8();
}

void UnityObject::SetName(std::string_view newName) const {
    if (!Sx::IsInitialized() || !IsAlive()) return;
    System::String managed = System::String::NewTemp(newName);
    if (!managed.Valid()) return;
    GetBindings().setName.Invoke(raw_, managed.Raw());
}

int32_t UnityObject::InstanceId() const noexcept {
    if (!Sx::IsInitialized() || !IsAlive()) return 0;
    return GetBindings().getInstanceId.Invoke(raw_);
}

void UnityObject::Destroy(float delay) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive()) return;
    GetBindings().destroyWithDelay.InvokeStatic(raw_, delay);
}

void UnityObject::DestroyImmediate(bool allowDestroyingAssets) const noexcept {
    if (!Sx::IsInitialized() || !IsAlive()) return;
    auto& b = GetBindings();
    if (b.destroyImmediate2.Valid()) {
        b.destroyImmediate2.InvokeStatic(raw_, allowDestroyingAssets);
    } else {
        b.destroyImmediate1.InvokeStatic(raw_);
    }
}

void UnityObject::DontDestroyOnLoad() const noexcept {
    if (!Sx::IsInitialized() || !IsAlive()) return;
    GetBindings().dontDestroyOnLoad.InvokeStatic(raw_);
}

} // namespace Sx::Unity
