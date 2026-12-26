#pragma once

#include "../Platform/DynLib.hpp"
#include "../Platform/Platform.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#ifndef SX_ENABLE_BINARY_ANALYSIS
    #define SX_ENABLE_BINARY_ANALYSIS 0
#endif

struct MethodInfo;

namespace Sx {
class Method;
} // namespace Sx

namespace Sx::Binary {

class XRefEngine;

enum class BinaryArch : uint8_t {
    Unknown = 0,
    X86,
    X64,
    Arm32,
    Arm64,
};

struct SegmentView {
    std::string name;
    uintptr_t   base       = 0;
    size_t      size       = 0;
    bool        readable   = false;
    bool        writable   = false;
    bool        executable = false;

    [[nodiscard]] constexpr uintptr_t End() const noexcept {
        return (size <= (std::numeric_limits<uintptr_t>::max)() - base)
                   ? (base + size)
                   : (std::numeric_limits<uintptr_t>::max)();
    }

    [[nodiscard]] constexpr bool Empty() const noexcept {
        return base == 0u || size == 0u;
    }

    [[nodiscard]] constexpr bool Contains(uintptr_t va) const noexcept {
        return size > 0u && va >= base && (va - base) < size;
    }
};

struct FunctionRange {
    uintptr_t start = 0;
    uintptr_t end   = 0;

    [[nodiscard]] constexpr size_t Size() const noexcept {
        return (end > start) ? static_cast<size_t>(end - start) : 0u;
    }

    [[nodiscard]] constexpr bool Valid() const noexcept {
        return start != 0u && end > start;
    }

    [[nodiscard]] constexpr explicit operator bool() const noexcept {
        return Valid();
    }

    [[nodiscard]] constexpr bool Contains(uintptr_t va) const noexcept {
        return Valid() && va >= start && va < end;
    }

    [[nodiscard]] constexpr bool operator==(const FunctionRange&) const noexcept = default;
};

// -----------------------------------------------------------------------------
// ImageView: XOM-safe segment/section & unwind-function view over a loaded
// PE / ELF / Mach-O binary (validated via SafeMem::ReadNoFault).
// -----------------------------------------------------------------------------
class ImageView {
public:
    ImageView() = default;

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS
    [[nodiscard]] static ImageView FromModule(Platform::ModuleHandle mod);
    [[nodiscard]] static ImageView FromSegments(uintptr_t                  base,
                                                std::vector<SegmentView>   segments,
                                                BinaryArch                 arch      = BinaryArch::Unknown,
                                                std::vector<FunctionRange> functions = {});

    [[nodiscard]] const SegmentView*       FindSegment(std::string_view name) const noexcept;
    [[nodiscard]] const SegmentView*       FindSegmentContaining(uintptr_t va) const noexcept;
    [[nodiscard]] std::vector<SegmentView> ExecutableSegments() const;
    [[nodiscard]] std::vector<SegmentView> ReadableDataSegments() const;
    [[nodiscard]] bool                     Contains(uintptr_t va) const noexcept;
    [[nodiscard]] bool                     ReadBytes(uintptr_t va, void* out, size_t size) const noexcept;
#else
    [[nodiscard]] static inline ImageView FromModule(Platform::ModuleHandle) { return {}; }
    [[nodiscard]] static inline ImageView FromSegments(uintptr_t,
                                                       std::vector<SegmentView>,
                                                       BinaryArch                 = BinaryArch::Unknown,
                                                       std::vector<FunctionRange> = {}) {
        return {};
    }

    [[nodiscard]] inline const SegmentView*       FindSegment(std::string_view) const noexcept { return nullptr; }
    [[nodiscard]] inline const SegmentView*       FindSegmentContaining(uintptr_t) const noexcept { return nullptr; }
    [[nodiscard]] inline std::vector<SegmentView> ExecutableSegments() const { return {}; }
    [[nodiscard]] inline std::vector<SegmentView> ReadableDataSegments() const { return {}; }
    [[nodiscard]] inline bool                     Contains(uintptr_t) const noexcept { return false; }
    [[nodiscard]] inline bool                     ReadBytes(uintptr_t, void*, size_t) const noexcept { return false; }
#endif

    [[nodiscard]] bool Valid() const noexcept { return base_ != 0u && !segments_.empty(); }
    [[nodiscard]] explicit operator bool() const noexcept { return Valid(); }

    [[nodiscard]] uintptr_t                        Base() const noexcept { return base_; }
    [[nodiscard]] size_t                           ImageSize() const noexcept { return imageSize_; }
    [[nodiscard]] BinaryArch                       Arch() const noexcept { return arch_; }
    [[nodiscard]] bool                             IsXomProtected() const noexcept { return xomProtected_; }
    [[nodiscard]] const std::vector<SegmentView>&  Segments() const noexcept { return segments_; }
    [[nodiscard]] const std::vector<FunctionRange>& DiscoveredFunctions() const noexcept { return discoveredFunctions_; }

private:
    uintptr_t                  base_         = 0;
    size_t                     imageSize_    = 0;
    BinaryArch                 arch_         = BinaryArch::Unknown;
    bool                       xomProtected_ = false;
    std::vector<SegmentView>   segments_;
    std::vector<FunctionRange> discoveredFunctions_;
};

// -----------------------------------------------------------------------------
// FunctionIndex: Sorted O(log N) VA -> FunctionRange / Sx::Method index with
// thunk and inline heuristics.
// -----------------------------------------------------------------------------
class FunctionIndex {
public:
    struct MethodEntry {
        uintptr_t         va     = 0;
        const MethodInfo* method = nullptr;
    };

    FunctionIndex() = default;

#if defined(SX_ENABLE_BINARY_ANALYSIS) && SX_ENABLE_BINARY_ANALYSIS
    [[nodiscard]] static FunctionIndex Build(const ImageView& view, bool indexIl2CppMethods = true);
    [[nodiscard]] static FunctionIndex FromRanges(std::vector<FunctionRange> ranges,
                                                  BinaryArch                 arch = BinaryArch::Unknown);

    void IndexLoadedMethods();
    void AddMethodMapping(uintptr_t va, const MethodInfo* method);
    void SetXRefEngine(const XRefEngine* xrefs) noexcept;

    [[nodiscard]] FunctionRange FindContaining(uintptr_t va) const noexcept;
    [[nodiscard]] Sx::Method    FindMethodContaining(uintptr_t va) const noexcept;
    [[nodiscard]] bool          IsLikelyThunk(uintptr_t va) const noexcept;
    [[nodiscard]] bool          IsLikelyInlined(Sx::Method        method,
                                                const XRefEngine* xrefs = nullptr) const noexcept;
#else
    [[nodiscard]] static inline FunctionIndex Build(const ImageView&, bool = true) { return {}; }
    [[nodiscard]] static inline FunctionIndex FromRanges(std::vector<FunctionRange>,
                                                         BinaryArch = BinaryArch::Unknown) {
        return {};
    }

    inline void IndexLoadedMethods() noexcept {}
    inline void AddMethodMapping(uintptr_t, const MethodInfo*) noexcept {}
    inline void SetXRefEngine(const XRefEngine*) noexcept {}

    [[nodiscard]] inline FunctionRange FindContaining(uintptr_t) const noexcept { return {}; }

    template <typename MethodT = Sx::Method>
    [[nodiscard]] inline MethodT FindMethodContaining(uintptr_t) const noexcept {
        return MethodT{};
    }

    [[nodiscard]] inline bool IsLikelyThunk(uintptr_t) const noexcept { return false; }

    template <typename MethodT = Sx::Method>
    [[nodiscard]] inline bool IsLikelyInlined(const MethodT&,
                                              const XRefEngine* = nullptr) const noexcept {
        return false;
    }
#endif

    [[nodiscard]] const std::vector<FunctionRange>& Ranges() const noexcept { return ranges_; }
    [[nodiscard]] size_t                            Count() const noexcept { return ranges_.size(); }
    [[nodiscard]] size_t                            MethodMappingCount() const noexcept { return methods_.size(); }
    [[nodiscard]] bool                              Empty() const noexcept { return ranges_.empty(); }
    [[nodiscard]] BinaryArch                        Arch() const noexcept { return arch_; }

private:
    BinaryArch                 arch_   = BinaryArch::Unknown;
    const XRefEngine*          xrefs_  = nullptr;
    std::vector<FunctionRange> ranges_;
    std::vector<MethodEntry>   methods_;
};

} // namespace Sx::Binary
