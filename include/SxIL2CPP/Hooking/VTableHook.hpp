#pragma once

#include "../Core/Types.hpp"
#include "../Platform/Platform.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace Sx::Hook {

// -----------------------------------------------------------------------------
// VTableHook: Native-patch-free MethodInfo::methodPointer & VTable slot hook
// -----------------------------------------------------------------------------
// Swaps the writable function pointer(s) in MethodInfo (methodPointer + Unity
// 2021.2+ virtualMethodPointer) and optionally the matching VirtualInvokeData
// slot(s) on an Il2CppClass and its initialized subclasses without modifying
// any executable (.text) code pages. Works on every platform without MinHook,
// Dobby, or Titanox and atomically restores every patched slot on destruction.
// -----------------------------------------------------------------------------
class VTableHook {
public:
    VTableHook() noexcept = default;
    ~VTableHook() noexcept { Restore(); }

    VTableHook(const VTableHook&)            = delete;
    VTableHook& operator=(const VTableHook&) = delete;

    VTableHook(VTableHook&& other) noexcept
        : methodPtrSlot_(std::exchange(other.methodPtrSlot_, nullptr))
        , virtualPtrSlot_(std::exchange(other.virtualPtrSlot_, nullptr))
        , originalPtr_(std::exchange(other.originalPtr_, nullptr))
        , originalVirtualPtr_(std::exchange(other.originalVirtualPtr_, nullptr))
        , primaryVTableSlot_(std::exchange(other.primaryVTableSlot_, PatchedSlot{}))
        , extraVTableSlots_(std::move(other.extraVTableSlots_))
        , installed_(std::exchange(other.installed_, false)) {}

    VTableHook& operator=(VTableHook&& other) noexcept {
        if (this != &other) {
            Restore();
            methodPtrSlot_      = std::exchange(other.methodPtrSlot_, nullptr);
            virtualPtrSlot_     = std::exchange(other.virtualPtrSlot_, nullptr);
            originalPtr_        = std::exchange(other.originalPtr_, nullptr);
            originalVirtualPtr_ = std::exchange(other.originalVirtualPtr_, nullptr);
            primaryVTableSlot_  = std::exchange(other.primaryVTableSlot_, PatchedSlot{});
            extraVTableSlots_   = std::move(other.extraVTableSlots_);
            installed_          = std::exchange(other.installed_, false);
        }
        return *this;
    }

    // Swap MethodInfo::methodPointer (and Unity 2021.2+ virtualMethodPointer).
    bool Install(const MethodInfo* method, void* detour) noexcept;

    // Swap MethodInfo pointers AND patch the matching Il2CppClass vtable slot(s).
    // When propagateSubclasses is true and il2cpp_class_for_each is available,
    // also patches inherited vtable slots across all initialized subclasses.
    bool Install(Il2CppClass*      klass,
                 const MethodInfo* method,
                 void*             detour,
                 bool              propagateSubclasses = true) noexcept;

    // Resolve the concrete virtual MethodInfo on `instance` via Exports and install.
    bool Install(Il2CppObject*     instance,
                 const MethodInfo* virtualMethod,
                 void*             detour,
                 bool              propagateSubclasses = true) noexcept;

    // Atomically restore all patched pointer(s) if installed.
    void Restore() noexcept;

    [[nodiscard]] bool   IsInstalled() const noexcept { return installed_; }
    [[nodiscard]] bool   HasVTablePatch() const noexcept { return primaryVTableSlot_.slot != nullptr; }
    [[nodiscard]] size_t PatchedVTableSlotCount() const noexcept {
        return (primaryVTableSlot_.slot != nullptr ? 1u : 0u) + extraVTableSlots_.size();
    }
    [[nodiscard]] void* OriginalPtr() const noexcept { return originalPtr_; }
    [[nodiscard]] void* OriginalVirtualPtr() const noexcept {
        return originalVirtualPtr_ != nullptr ? originalVirtualPtr_ : originalPtr_;
    }

    template <typename FnPtr>
    [[nodiscard]] FnPtr Original() const noexcept {
        return reinterpret_cast<FnPtr>(reinterpret_cast<uintptr_t>(SX_SIGN_PAC_FN(originalPtr_)));
    }

    [[nodiscard]] explicit operator bool() const noexcept { return installed_; }

private:
    struct PatchedSlot {
        void** slot     = nullptr;
        void*  original = nullptr;
    };

    void**                   methodPtrSlot_      = nullptr;
    void**                   virtualPtrSlot_     = nullptr;
    void*                    originalPtr_        = nullptr;
    void*                    originalVirtualPtr_ = nullptr;
    PatchedSlot              primaryVTableSlot_{};
    std::vector<PatchedSlot> extraVTableSlots_;
    bool                     installed_          = false;
};

} // namespace Sx::Hook
