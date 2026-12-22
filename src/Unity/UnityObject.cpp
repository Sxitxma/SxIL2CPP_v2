#include "../../include/SxIL2CPP/Unity/UnityObject.hpp"
#include "../../include/SxIL2CPP/System/String.hpp"
#include "../../include/SxIL2CPP/Core/Bindings.hpp"
#include "../../include/SxIL2CPP/Core/CacheRegistry.hpp"
#include "../../include/SxIL2CPP/Core/RuntimeLayout.hpp"

#include <cstring>
#include <mutex>

namespace Sx::Unity {

namespace {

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
    if (!raw_) return nullptr;
    const size_t off = Layout().unityObject.cachedPtr;
    if (off == RuntimeLayout::kInvalidOffset) return nullptr;
    void* ptr = nullptr;
    std::memcpy(&ptr, reinterpret_cast<const uint8_t*>(raw_) + off, sizeof(void*));
    return ptr;
}

bool UnityObject::IsAlive() const noexcept {
    return raw_ != nullptr && CachedPtr() != nullptr;
}

std::string UnityObject::Name() const {
    if (!IsAlive()) return {};
    Il2CppString* str = GetBindings().getName.Invoke(raw_);
    return System::String(str).ToUtf8();
}

void UnityObject::SetName(std::string_view newName) const {
    if (!IsAlive()) return;
    System::String managed = System::String::NewTemp(newName);
    if (!managed.Valid()) return;
    GetBindings().setName.Invoke(raw_, managed.Raw());
}

int32_t UnityObject::InstanceId() const noexcept {
    if (!IsAlive()) return 0;
    return GetBindings().getInstanceId.Invoke(raw_);
}

void UnityObject::Destroy(float delay) const noexcept {
    if (!IsAlive()) return;
    GetBindings().destroyWithDelay.InvokeStatic(raw_, delay);
}

void UnityObject::DestroyImmediate(bool allowDestroyingAssets) const noexcept {
    if (!IsAlive()) return;
    auto& b = GetBindings();
    if (b.destroyImmediate2.Valid()) {
        b.destroyImmediate2.InvokeStatic(raw_, allowDestroyingAssets);
    } else {
        b.destroyImmediate1.InvokeStatic(raw_);
    }
}

void UnityObject::DontDestroyOnLoad() const noexcept {
    if (!IsAlive()) return;
    GetBindings().dontDestroyOnLoad.InvokeStatic(raw_);
}

} // namespace Sx::Unity
