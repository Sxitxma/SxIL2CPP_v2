#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"

namespace Sx {

namespace Detail {

uint32_t GcHandleNew(Il2CppObject* obj, bool pinned) noexcept {
    if (!obj || !IsInitialized()) return 0u;
    const Exports& ex = GetExports();
    return ex.il2cpp_gchandle_new ? ex.il2cpp_gchandle_new(obj, pinned) : 0u;
}

uint32_t GcHandleNewWeak(Il2CppObject* obj, bool trackResurrection) noexcept {
    if (!obj || !IsInitialized()) return 0u;
    const Exports& ex = GetExports();
    if (ex.il2cpp_gchandle_new_weakref) {
        return ex.il2cpp_gchandle_new_weakref(obj, trackResurrection);
    }
    // Fallback: if weakref export is unavailable, do not leak a strong root silently
    return 0u;
}

Il2CppObject* GcHandleGetTarget(uint32_t handle) noexcept {
    if (handle == 0u || !IsInitialized()) return nullptr;
    const Exports& ex = GetExports();
    return ex.il2cpp_gchandle_get_target ? ex.il2cpp_gchandle_get_target(handle) : nullptr;
}

void GcHandleFree(uint32_t handle) noexcept {
    if (handle == 0u || !IsInitialized()) return;
    const Exports& ex = GetExports();
    if (ex.il2cpp_gchandle_free) {
        ex.il2cpp_gchandle_free(handle);
    }
}

} // namespace Detail

void GcWriteField(void* obj, void** fieldSlot, void* value) noexcept {
    if (!fieldSlot) return;
    if (obj && IsInitialized()) {
        const Exports& ex = GetExports();
        if (ex.il2cpp_gc_wbarrier_set_field) {
            ex.il2cpp_gc_wbarrier_set_field(static_cast<Il2CppObject*>(obj), fieldSlot, value);
            return;
        }
    }
    *fieldSlot = value;
}

} // namespace Sx
