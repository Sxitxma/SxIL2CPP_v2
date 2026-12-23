#include "../../include/SxIL2CPP/Core/GcHandle.hpp"
#include "../../include/SxIL2CPP/Core/Exports.hpp"
#include "../../include/SxIL2CPP/Core/Initializer.hpp"
#include "../../include/SxIL2CPP/Core/Log.hpp"

namespace Sx {

namespace Detail {

Il2CppGCHandle GcHandleNew(Il2CppObject* obj, bool pinned) noexcept {
    if (!obj || !IsInitialized()) return 0u;
    const Exports& ex = GetExports();
    return ex.il2cpp_gchandle_new ? ex.il2cpp_gchandle_new(obj, pinned) : 0u;
}

Il2CppGCHandle GcHandleNewWeak(Il2CppObject* obj, bool trackResurrection) noexcept {
    if (!obj || !IsInitialized()) return 0u;
    const Exports& ex = GetExports();
    if (ex.il2cpp_gchandle_new_weakref) {
        if (trackResurrection) {
            // Unity IL2CPP's BoehmGC backend returns NotSupported / hits IL2CPP_NOT_IMPLEMENTED
            // when trackResurrection == true (gc/GCHandle.cpp). Downgrade safely to a short
            // weak reference so callers never trigger a VM abort or leak a broken handle slot.
            SX_LOG_WARN("GcHandle",
                        "trackResurrection=true is unsupported on IL2CPP BoehmGC; "
                        "falling back to short weak reference (trackResurrection=false).");
            trackResurrection = false;
        }
        return ex.il2cpp_gchandle_new_weakref(obj, trackResurrection);
    }
    // Fallback: if weakref export is unavailable, do not leak a strong root silently
    return 0u;
}

Il2CppObject* GcHandleGetTarget(Il2CppGCHandle handle) noexcept {
    if (handle == 0u || !IsInitialized()) return nullptr;
    const Exports& ex = GetExports();
    return ex.il2cpp_gchandle_get_target ? ex.il2cpp_gchandle_get_target(handle) : nullptr;
}

void GcHandleFree(Il2CppGCHandle handle) noexcept {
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
