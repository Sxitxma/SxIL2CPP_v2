#pragma once

#include "../Platform/Platform.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

namespace Sx::Memory {

// -----------------------------------------------------------------------------
// PatchStatus: Explicit status codes for atomic memory/code patching
// -----------------------------------------------------------------------------
enum class PatchStatus : uint8_t {
    Ok = 0,
    InvalidArgument,
    ProtectFailed,
    CodesignForbidden,
    AlreadyActive,
    NotActive,
};

[[nodiscard]] constexpr const char* PatchStatusName(PatchStatus status) noexcept {
    switch (status) {
        case PatchStatus::Ok:                return "Ok";
        case PatchStatus::InvalidArgument:   return "InvalidArgument";
        case PatchStatus::ProtectFailed:     return "ProtectFailed";
        case PatchStatus::CodesignForbidden: return "CodesignForbidden";
        case PatchStatus::AlreadyActive:     return "AlreadyActive";
        case PatchStatus::NotActive:         return "NotActive";
        default:                             return "Unknown";
    }
}

// -----------------------------------------------------------------------------
// Patch: Move-only RAII atomic memory & code patcher with exact byte restoration
// -----------------------------------------------------------------------------
// - Captures exact original bytes before patching and restores them on Disable()
//   or destruction.
// - Uses aligned atomic <=8B exchanges (std::atomic_ref) when the target range
//   lies within a single aligned 1/2/4/8-byte word, followed by a platform
//   instruction-cache flush.
// - 4-platform memory protection:
//     * Windows:         VirtualProtect + exact previous protection restore.
//     * Linux / Android: Parses exact original perms from /proc/self/maps before
//                        mprotect(RWX/RW) and restores exact original perms.
//     * iOS Jailbroken:  Darwin vm_protect + mach_vm_remap CoW bypass.
//     * iOS Jailed:      Detects executable pages (VM_PROT_EXECUTE) and returns
//                        PatchStatus::CodesignForbidden cleanly (data pages ok).
// -----------------------------------------------------------------------------
class Patch {
public:
    Patch() noexcept = default;
    ~Patch() noexcept;

    Patch(const Patch&)            = delete;
    Patch& operator=(const Patch&) = delete;

    Patch(Patch&& other) noexcept
        : address_(std::exchange(other.address_, nullptr))
        , patchId_(std::exchange(other.patchId_, 0u))
        , originalBytes_(std::move(other.originalBytes_))
        , patchedBytes_(std::move(other.patchedBytes_))
        , active_(std::exchange(other.active_, false))
        , lastStatus_(std::exchange(other.lastStatus_, PatchStatus::NotActive)) {}

    Patch& operator=(Patch&& other) noexcept {
        if (this != &other) {
            if (active_) {
                (void)Disable();
            }
            address_       = std::exchange(other.address_, nullptr);
            patchId_       = std::exchange(other.patchId_, 0u);
            originalBytes_ = std::move(other.originalBytes_);
            patchedBytes_  = std::move(other.patchedBytes_);
            active_        = std::exchange(other.active_, false);
            lastStatus_    = std::exchange(other.lastStatus_, PatchStatus::NotActive);
        }
        return *this;
    }

    // Apply or re-apply patched bytes.
    [[nodiscard]] PatchStatus Enable() noexcept;

    // Restore exact original bytes.
    [[nodiscard]] PatchStatus Disable() noexcept;

    // Inspection
    [[nodiscard]] bool                       IsActive() const noexcept { return active_; }
    [[nodiscard]] bool                       Valid() const noexcept { return address_ != nullptr && !originalBytes_.empty(); }
    [[nodiscard]] explicit operator bool() const noexcept { return active_; }
    [[nodiscard]] void*                      Address() const noexcept { return address_; }
    [[nodiscard]] std::span<const uint8_t>   OriginalBytes() const noexcept { return originalBytes_; }
    [[nodiscard]] std::span<const uint8_t>   PatchedBytes() const noexcept { return patchedBytes_; }
    [[nodiscard]] PatchStatus                LastStatus() const noexcept { return lastStatus_; }

    // -------------------------------------------------------------------------
    // Cross-Architecture Patch Factories (x64, x86, ARM64, ARM32)
    // -------------------------------------------------------------------------
    [[nodiscard]] static Patch Create(void* addr, std::span<const uint8_t> bytes, bool autoEnable = true);
    [[nodiscard]] static Patch Nop(void* addr, size_t byteCount, bool autoEnable = true);
    [[nodiscard]] static Patch ReturnVoid(void* addr, bool autoEnable = true);
    [[nodiscard]] static Patch ReturnBool(void* addr, bool val, bool autoEnable = true);
    [[nodiscard]] static Patch ReturnInt(void* addr, int32_t val, bool autoEnable = true);

private:
    void*                address_ = nullptr;
    uint64_t             patchId_ = 0u;
    std::vector<uint8_t> originalBytes_;
    std::vector<uint8_t> patchedBytes_;
    bool                 active_     = false;
    PatchStatus          lastStatus_ = PatchStatus::NotActive;
};

} // namespace Sx::Memory
