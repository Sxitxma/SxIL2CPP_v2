#pragma once

#include "ImageView.hpp"
#include "../Platform/Platform.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

#ifndef SX_ENABLE_BINARY_ANALYSIS
    #define SX_ENABLE_BINARY_ANALYSIS 0
#endif

namespace Sx {
class Method;
} // namespace Sx

namespace Sx::Binary {

class GlobalMetadataView;

enum class XRefKind : uint8_t {
    Call = 0, // x86_64 CALL rel32, ARM64 BL imm26
    Jump,     // x86_64 JMP rel32, ARM64 B imm26
    DataRef,  // x86_64 RIP-relative LEA/MOV, ARM64 ADRP+ADD / ADRP+LDR / ADR / LDR literal
};

struct XRef {
    uintptr_t fromVa     = 0; // Exact instruction VA of call/jump/data-ref site
    uintptr_t fromFuncVa = 0; // Enclosing function start VA (from FunctionIndex if supplied)
    uintptr_t targetVa   = 0; // Resolved code or data target VA
    XRefKind  kind       = XRefKind::Call;

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return fromVa != 0u && targetVa != 0u;
    }

    [[nodiscard]] constexpr bool operator==(const XRef&) const noexcept = default;
};

// -----------------------------------------------------------------------------
// XRefEngine: Zero-Capstone lightweight x86_64 / x86 / ARM64 cross-reference
// builder and O(log N) query engine.
// -----------------------------------------------------------------------------
class XRefEngine {
public:
    XRefEngine() = default;

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS
    [[nodiscard]] static XRefEngine Build(const ImageView&     view,
                                          const FunctionIndex* fnIdx = nullptr);

    [[nodiscard]] std::vector<XRef>      FindCallersOf(uintptr_t targetVa) const;
    [[nodiscard]] std::vector<uintptr_t> FindCalleesOf(FunctionRange range) const;
    [[nodiscard]] std::vector<XRef>      FindDataRefsTo(uintptr_t dataVa) const;
    [[nodiscard]] std::vector<XRef>      FindDataRefsInRange(uintptr_t startVa, uintptr_t endVa) const;
    [[nodiscard]] std::vector<uintptr_t> FindStringAddresses(std::string_view utf8) const;
    [[nodiscard]] std::vector<XRef>      FindXRefsToString(std::string_view          utf8,
                                                           const GlobalMetadataView* meta = nullptr) const;
    [[nodiscard]] std::vector<Sx::Method> FindMethodsReferencingString(
        std::string_view          utf8,
        const GlobalMetadataView* meta = nullptr) const;
#else
    [[nodiscard]] static inline XRefEngine Build(const ImageView&,
                                                 const FunctionIndex* = nullptr) {
        return {};
    }

    [[nodiscard]] inline std::vector<XRef>      FindCallersOf(uintptr_t) const { return {}; }
    [[nodiscard]] inline std::vector<uintptr_t> FindCalleesOf(FunctionRange) const { return {}; }
    [[nodiscard]] inline std::vector<XRef>      FindDataRefsTo(uintptr_t) const { return {}; }
    [[nodiscard]] inline std::vector<XRef>      FindDataRefsInRange(uintptr_t, uintptr_t) const { return {}; }
    [[nodiscard]] inline std::vector<uintptr_t> FindStringAddresses(std::string_view) const { return {}; }
    [[nodiscard]] inline std::vector<XRef>      FindXRefsToString(std::string_view,
                                                                  const GlobalMetadataView* = nullptr) const {
        return {};
    }

    template <typename MethodT = Sx::Method>
    [[nodiscard]] inline std::vector<MethodT> FindMethodsReferencingString(
        std::string_view,
        const GlobalMetadataView* = nullptr) const {
        return {};
    }
#endif

    [[nodiscard]] bool       Valid() const noexcept { return built_; }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }
    [[nodiscard]] BinaryArch Arch() const noexcept { return arch_; }
    [[nodiscard]] size_t     CodeXRefCount() const noexcept { return codeByTarget_.size(); }
    [[nodiscard]] size_t     DataXRefCount() const noexcept { return dataByTarget_.size(); }
    [[nodiscard]] size_t     TotalXRefCount() const noexcept { return codeByTarget_.size() + dataByTarget_.size(); }

private:
    bool                 built_ = false;
    BinaryArch           arch_  = BinaryArch::Unknown;
    ImageView            view_;
    const FunctionIndex* fnIdx_ = nullptr;

    std::vector<XRef> codeByTarget_; // Sorted by (targetVa, fromVa)
    std::vector<XRef> codeBySource_; // Sorted by (fromVa, targetVa)
    std::vector<XRef> dataByTarget_; // Sorted by (targetVa, fromVa)
};

} // namespace Sx::Binary
